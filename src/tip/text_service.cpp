#include "text_service.h"
#include "dllmain.h"
#include "edit_session.h"
#include "guids.h"
#include "brake.h"
#include "../common/app_exclusions.h"
#include "../common/background_writer.h"
#include "../common/logging.h"
#include "../common/language_state.h"
#include "../common/highlight_colors.h"
#include "../common/learned_words_file.h"
#include "../common/diagnostics.h"
#include "../common/process_security.h"
#include "../common/product.h"

#include <InputScope.h>
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace
{
    // How many characters of context to pull on each side of the caret.
    // Just a diagnostic window for now; the real predictor decides its own
    // context needs (currently just the prefix itself).
    constexpr LONG kContextWindow = 64;

    // WindowPosHookProc runs on the hooked thread and needs to find its way
    // back to the TextService that installed it; there's no user-data
    // parameter for WH_CALLWNDPROC hooks like there is for SetWindowSubclass.
    std::mutex g_hookMapMutex;
    std::unordered_map<DWORD, TextService *> g_hookedByThread;
    // The same for MouseHookProc, which is installed in either case.
    std::unordered_map<DWORD, TextService *> g_mouseHookedByThread;


    // GUID_PROP_INPUTSCOPE and IID_ITfInputScope from <InputScope.h>,
    // spelled out so no extra import library is needed for them.
    const GUID kGuidPropInputScope = { 0x1713dd5a, 0x68e7, 0x4a5b, { 0x9a, 0xf6, 0x59, 0x2a, 0x59, 0x5c, 0x77, 0x8d } };
    const IID kIidInputScope = { 0xfde1eaee, 0x6924, 0x4cdf, { 0x91, 0xe7, 0xda, 0x38, 0xcf, 0xf5, 0x55, 0x9d } };

    // Input scopes of fields that hold ordinary prose - where suggestions
    // and corrections make sense. Everything else is either sensitive
    // (passwords, PINs) or structured (URLs, e-mail addresses, user names,
    // numbers, dates, phone numbers, file paths, personal names, postal
    // addresses), where a "correction" only does damage - phone keyboards
    // switch off there too.
    bool IsProseScope(InputScope scope)
    {
        switch (scope)
        {
        case IS_DEFAULT:
        case IS_TEXT:
        case IS_CHAT:
        case IS_CHAT_WITHOUT_EMOJI:
        case IS_SEARCH:
        case IS_SEARCH_INCREMENTAL:
        case IS_NATIVE_SCRIPT:
            return true;
        // Not prose: IS_PRIVATE too - Chrome marks a password field with
        // IS_PRIVATE alone, not IS_PASSWORD.
        default:
            return false;
        }
    }

    // Whether the focused field is one to work in at all: only if every
    // input scope the app declares for it is a prose scope (see
    // IsProseScope). A field without any declared scope counts as prose,
    // like a plain text field. Reads only the field's type, never its text -
    // a password field's content is never looked at.
    bool IsProseField(ITfContext *pic, TfEditCookie ec)
    {
        ITfReadOnlyProperty *property = nullptr;
        if (FAILED(pic->GetAppProperty(kGuidPropInputScope, &property)) || property == nullptr)
            return true;

        bool prose = true;
        ITfRange *start = nullptr;
        VARIANT value;
        VariantInit(&value);
        if (SUCCEEDED(pic->GetStart(ec, &start)) && start != nullptr &&
            SUCCEEDED(property->GetValue(ec, start, &value)) && value.vt == VT_UNKNOWN && value.punkVal != nullptr)
        {
            ITfInputScope *inputScope = nullptr;
            if (SUCCEEDED(value.punkVal->QueryInterface(kIidInputScope, reinterpret_cast<void **>(&inputScope))))
            {
                InputScope *scopes = nullptr;
                UINT count = 0;
                if (SUCCEEDED(inputScope->GetInputScopes(&scopes, &count)) && scopes != nullptr)
                {
                    for (UINT i = 0; i < count; ++i)
                        prose = prose && IsProseScope(scopes[i]);
                    CoTaskMemFree(scopes);
                }
                inputScope->Release();
            }
        }
        VariantClear(&value);
        if (start != nullptr)
            start->Release();
        property->Release();
        return prose;
    }

    // The three letter rows of a Windows keyboard layout as it labels them
    // (QWERTZ: "qwertzuiopü+", "asdfghjklöä#", "yxcvbnm,.-"), by physical
    // key position (scan code), for autocorrect's adjacent-key typo costs.
    // MapVirtualKeyEx, unlike ToUnicodeEx, leaves the host thread's keyboard
    // state alone - a pending dead key (an accent) isn't disturbed.
    KeyboardLayout ReadKeyboardLayout(HKL layout)
    {
        auto row = [&](UINT firstScanCode, UINT lastScanCode)
        {
            std::wstring keys;
            for (UINT scanCode = firstScanCode; scanCode <= lastScanCode; ++scanCode)
            {
                UINT vk = MapVirtualKeyExW(scanCode, MAPVK_VSC_TO_VK_EX, layout);
                UINT ch = vk != 0 ? MapVirtualKeyExW(vk, MAPVK_VK_TO_CHAR, layout) : 0;
                // 0: no character on that key; top bit set: a dead key.
                bool usable = ch != 0 && (ch & 0x80000000) == 0;
                keys += usable ? static_cast<wchar_t>(std::towlower(static_cast<wchar_t>(ch & 0xFFFF))) : L' ';
            }
            return keys;
        };
        return KeyboardLayout(row(0x10, 0x1B), row(0x1E, 0x28), row(0x2C, 0x35));
    }

    // Owns a COM reference for as long as an edit session's callback might
    // still run. A write session can complete asynchronously (see
    // RequestWriteSession), after the members it was built from - the
    // focused context, _currentWordRange, _lastCorrection.range - have
    // already been released or reassigned, so its callback has to hold its
    // own references instead of borrowing ours. The reference drops when
    // TSF releases the session, whether or not the callback ever ran.
    template <typename T>
    std::shared_ptr<T> HoldRef(T *object)
    {
        object->AddRef();
        return std::shared_ptr<T>(object, [](T *held) { held->Release(); });
    }

    // The same for a reference we already own (a Clone's).
    template <typename T>
    std::shared_ptr<T> TakeRef(T *object)
    {
        return std::shared_ptr<T>(object, [](T *held) { held->Release(); });
    }

    // The text service is loaded into every GUI thread of every process
    // (see registration.cpp), so these diagnostics say where they came
    // from. Debug builds only, like all Logging::Debug output.
    void LogInProcess([[maybe_unused]] const std::wstring &message)
    {
#ifdef _DEBUG
        wchar_t exePath[MAX_PATH];
        DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring exe(exePath, len);
        size_t slash = exe.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            exe = exe.substr(slash + 1);
        Logging::Debug(L"[" + exe + L" tid " + std::to_wstring(GetCurrentThreadId()) + L"] " + message);
#endif
    }

    // The caret right after range, as typing there would leave it.
    void PlaceCaretAfter(TfEditCookie ec, ITfContext *pic, ITfRange *range)
    {
        ITfRange *caret = nullptr;
        if (FAILED(range->Clone(&caret)) || caret == nullptr)
            return;
        caret->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION sel{};
        sel.range = caret;
        sel.style.ase = TF_AE_END;
        sel.style.fInterimChar = FALSE;
        pic->SetSelection(ec, 1, &sel);
        caret->Release();
    }

    // The range of the text right before the caret, if that text is exactly
    // text; otherwise null (a selection, or something else there). The
    // caller owns it. Ranges held across edits drift in a browser, which
    // replays our own steps after the fact, so
    // what we wrote is found again by its text, at the moment it's needed.
    ITfRange *RangeBeforeCaret(TfEditCookie ec, ITfContext *pic, const std::wstring &text)
    {
        TF_SELECTION sel{};
        ULONG fetched = 0;
        if (text.empty() || FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
            return nullptr;
        BOOL isEmpty = FALSE;
        ITfRange *range = nullptr;
        bool found = false;
        if (SUCCEEDED(sel.range->IsEmpty(ec, &isEmpty)) && isEmpty && SUCCEEDED(sel.range->Clone(&range)) && range != nullptr)
        {
            LONG shifted = 0;
            std::wstring there(text.size(), L'\0');
            ULONG read = 0;
            found = SUCCEEDED(range->Collapse(ec, TF_ANCHOR_START)) &&
                SUCCEEDED(range->ShiftStart(ec, -static_cast<LONG>(text.size()), &shifted, nullptr)) &&
                shifted == -static_cast<LONG>(text.size()) &&
                SUCCEEDED(range->GetText(ec, 0, &there[0], static_cast<ULONG>(text.size()), &read)) &&
                read == text.size() && there == text;
        }
        sel.range->Release();
        if (!found && range != nullptr)
        {
            range->Release();
            range = nullptr;
        }
        return range;
    }

    std::wstring HrToString(HRESULT hr)
    {
        wchar_t buf[16];
        swprintf_s(buf, L"0x%08lX", static_cast<unsigned long>(hr));
        return buf;
    }

    // What a key types with these modifiers held: 1 a character that can be
    // part of a word, -1 any other (space, punctuation, Enter, Backspace),
    // 0 none (arrows, F-keys, Ctrl and Alt shortcuts). Ctrl+Alt is AltGr,
    // which types. Only asks the layout which character the key has - no
    // keyboard state is touched (a pending dead key stays pending).
    int CharacterKind(WPARAM vk, bool ctrl, bool alt)
    {
        if (vk == VK_PACKET)
            return 1; // a character sent as text (on-screen keyboards, tools)
        if (ctrl != alt)
            return 0;
        UINT ch = MapVirtualKeyExW(static_cast<UINT>(vk), MAPVK_VK_TO_CHAR, GetKeyboardLayout(0)) & 0x7FFFFFFF;
        if (ch == 0)
            return 0;
        wchar_t c = static_cast<wchar_t>(ch);
        return (IsCharAlphaNumericW(c) || c == L'\'' || c == L'-') ? 1 : -1;
    }

    // Ctrl or Shift (either side) as the key a tap is made of, 0 for any other.
    UINT TapKeyOf(WPARAM vk)
    {
        if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL)
            return VK_CONTROL;
        if (vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT)
            return VK_SHIFT;
        return 0;
    }

    // Whether vk with the modifiers held now is key (not a tap: those are
    // TapReleased's).
    bool IsKeyNow(const Shortcuts::Key &key, WPARAM vk)
    {
        if (key.IsTap() || key.vk != vk)
            return false;
        UINT held = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) |
            (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0);
        return held == key.modifiers;
    }

    // Shift, Ctrl, Alt, the Windows keys and Caps Lock, pressed on their own.
    bool IsModifierKey(WPARAM vk)
    {
        switch (vk)
        {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN: case VK_CAPITAL:
            return true;
        default:
            return false;
        }
    }
}

TextService::TextService()
    : _refCount(1)
    , _threadMgr(nullptr)
    , _clientId(TF_CLIENTID_NULL)
    , _threadMgrEventSinkCookie(TF_INVALID_COOKIE)
    , _focusedContext(nullptr)
    , _textEditSinkCookie(TF_INVALID_COOKIE)
    , _textLayoutSinkCookie(TF_INVALID_COOKIE)
    , _watchedHwnd(nullptr)
    , _usingSubclass(false)
    , _windowPosHook(nullptr)
    , _hookedThreadId(0)
    , _currentWordRange(nullptr)
{
    DllAddRef();

    _caretOverlay.SetClickHandler([this](int index)
    {
        // With no word behind it any more, a click at least closes the bar.
        if (!AcceptCandidate(index) && _currentWord.empty())
            _caretOverlay.Hide();
    });
}

void TextService::EnsureDictionariesLoaded()
{
    if (_dictionariesLoaded)
        return;
    _dictionariesLoaded = true;
    // Once per app, about 0.1 s: not a slow key.
    Brake::ExcuseCurrent();

    std::wstring dictionaryDir = GetModuleDirectory() + L"dictionaries\\";
    if (!_english.Load(dictionaryDir, L"en_US"))
        Logging::Debug(L"Failed to load some en_US word lists from " + dictionaryDir);
    if (!_german.Load(dictionaryDir, L"de_DE"))
        Logging::Debug(L"Failed to load some de_DE word lists from " + dictionaryDir);
    // German text borrows English words ("nice", "Meeting"): common ones
    // are left alone there - not the other way round (see
    // SuggestionEngine::SetOtherLanguage).
    _german.SetOtherLanguage(&_english.GetPredictor().GetDictionary());
    LoadLearnedWords();
}

void TextService::LoadLearnedWords()
{
    // Version first, then read: a change in between is then read again
    // rather than missed.
    _learnedWordsVersion = LanguageState::LearnedWordsVersion();
    _learnedWords.Parse(LearnedWordsFile::Read());
    _english.SetLearnedWords(_learnedWords);
    _german.SetLearnedWords(_learnedWords);
    // The shortcuts file sits in the same folder, so the same version
    // covers it. Not in an app with more rights than the user's (run as
    // administrator, system integrity): any program running as the user can
    // change that file, and its text would then be written into such an
    // app. There only the shipped shortcuts apply.
    if (ProcessSecurity::MayWriteUserFiles())
        _userShortcuts.Parse(LearnedWordsFile::ReadShortcuts());
    else
        _userShortcuts = UserShortcuts();
    _shortcutsOn = LanguageState::IsShortcutsOn();
    _english.SetShortcuts(_shortcutsOn, _userShortcuts);
    _german.SetShortcuts(_shortcutsOn, _userShortcuts);
}

void TextService::ReloadLearnedWordsIfChanged()
{
    // A shared-memory read; the file only after the tray saw it change
    // (see learned_words_file.h for why not a change notification here).
    if (LanguageState::LearnedWordsVersion() != _learnedWordsVersion)
    {
        LoadLearnedWords();
        return;
    }
    bool shortcutsOn = LanguageState::IsShortcutsOn();
    if (shortcutsOn != _shortcutsOn)
    {
        _shortcutsOn = shortcutsOn;
        _english.SetShortcuts(_shortcutsOn, _userShortcuts);
        _german.SetShortcuts(_shortcutsOn, _userShortcuts);
    }
}

void TextService::Learn(const std::wstring &word, bool fromUse)
{
    if (!LearnedWords::IsLearnable(word))
        return;
    // Kept once more - learned the third time (LearnedWords::kTimesToLearn).
    // Typed often enough without changing it: learned right away. Quietly:
    // the tray's "Learned words" menu lists them.
    int times = fromUse ? std::max(1, LearnedWords::kTimesToLearn - _learnedWords.TimesKept(word)) : 1;
    std::string lines;
    for (int i = 0; i < times; ++i)
    {
        _learnedWords.Add(word);
        lines += LearnedWords::Line(word);
    }
    _english.SetLearnedWords(_learnedWords);
    _german.SetLearnedWords(_learnedWords);
    _justLearned = word;
    // The file on another thread: its lock may wait (BackgroundWriter). The
    // word is learned here at once either way.
    BackgroundWriter::Queue([lines = std::move(lines)]()
    {
        if (!LearnedWordsFile::AppendLine(lines))
            Logging::Debug(L"learned word not saved to the file");
    });
    Logging::Debug(L"Kept [" + Logging::Text(word) + L"] " + std::to_wstring(_learnedWords.TimesKept(word)) + L" times");
    Note(L"learn", (fromUse ? L"typed " : L"kept ") + std::to_wstring(_learnedWords.TimesKept(word)), { word });
}

void TextService::Unlearn(const std::wstring &word)
{
    _learnedWords.TakeBack(word);
    _english.SetLearnedWords(_learnedWords);
    _german.SetLearnedWords(_learnedWords);
    BackgroundWriter::Queue([word]()
    {
        if (!LearnedWordsFile::TakeBack(word))
            Logging::Debug(L"take-back not saved to the file");
    });
    Logging::Debug(L"Unlearned [" + Logging::Text(word) + L"]");
    Note(L"unlearn", L"", { word });
}

void TextService::Note(const wchar_t *event, std::wstring_view how, std::initializer_list<std::wstring_view> words,
    std::wstring_view detail) const
{
    if (!Diagnostics::IsAvailableInThisBuild())
        return;
    std::vector<std::wstring> masked;
    for (std::wstring_view word : words)
        masked.push_back(Diagnostics::Masked(word));
    std::vector<std::wstring_view> fields;
    if (!how.empty())
        fields.push_back(how);
    for (const std::wstring &word : masked)
        fields.push_back(word);
    if (!detail.empty())
        fields.push_back(detail);
    // However many words there are, all of them are recorded.
    Diagnostics::Record(_typingGerman ? L"de" : L"en", event, std::span<const std::wstring_view>(fields));
}

namespace
{
    // What the middle slot is, for the diagnostics file: a completion adds
    // letters, a casing fix changes only the case, a correction the rest.
    const wchar_t *MiddleKind(bool onlyAddsLetters, std::wstring_view typed, std::wstring_view chosen)
    {
        if (onlyAddsLetters)
            return L"complete";
        if (typed.size() != chosen.size())
            return L"correct";
        for (size_t i = 0; i < typed.size(); ++i)
        {
            if (std::towlower(typed[i]) != std::towlower(chosen[i]))
                return L"correct";
        }
        return L"casing";
    }
}

void TextService::DismissCurrentWord()
{
    _dismissedWord = _currentWord;
    _typing = false;
    // Not learned either: a word Backspace restored isn't followed any
    // more, and finishing it doesn't count as typing it (NoticeFinishedWord).
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordCounts = false;
    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _currentWord.clear();
    _middleSuggestion.clear();
    _middleIsAutocorrect = false;
    _rightSuggestion.clear();
    _caretOverlay.Hide();
}

bool TextService::ArrivedUntyped(const std::wstring &word)
{
    // A word Backspace restored (RevertLastCorrection) came back at once -
    // but that's ours, and FollowKeptWord's.
    bool restored = _keptWord.active && word == _keptWord.word;
    int grown = static_cast<int>(word.size()) - static_cast<int>(_typingBaseline.size());
    bool untyped = _typingBaselineKnown && !restored && grown > _wordKeysPending + 1;
    _wordKeysPending = std::max(0, _wordKeysPending - std::max(0, grown));
    _typingBaseline = word;
    _typingBaselineKnown = true;
    return untyped;
}

bool TextService::FollowDismissedWord(const Suggestions &suggestions)
{
    if (_dismissedWord.empty())
        return false;
    if (suggestions.word == _dismissedWord)
        return true;
    // Typed on, finished, or another word: back to normal.
    _dismissedWord.clear();
    return false;
}

void TextService::NoticeFinishedWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions,
    const SuggestionEngine &engine)
{
    std::wstring word = std::move(_lastWordAtCaret);
    bool counts = _lastWordCounts;
    bool typed = _lastWordTyped;
    // A word typed and finished as it is - a space or mark right after it:
    // the language detector's evidence from now on (_typedWords).
    if (typed && !word.empty() && suggestions.word.empty() && textBeforeCaret.size() > word.size() &&
        textBeforeCaret.substr(textBeforeCaret.size() - 1 - word.size(), word.size()) == word)
    {
        _typedWords.Add(word);
    }
    // For the next refresh: Space won't change this word, and no list
    // knows it.
    _lastWordAtCaret = suggestions.word;
    _lastWordCounts = !suggestions.word.empty() && !suggestions.middleIsActive && engine.IsUnknownWord(suggestions.word);

    // Finished: the word from the last refresh, exactly, with one space or
    // punctuation character typed after it.
    if (!counts || word.empty() || !suggestions.word.empty() || textBeforeCaret.size() <= word.size() ||
        std::iswdigit(textBeforeCaret.back()) ||
        textBeforeCaret.substr(textBeforeCaret.size() - 1 - word.size(), word.size()) != word)
    {
        return;
    }
    // Still unknown? FollowKeptWord may have just learned it, in this same
    // refresh - then it isn't learned a second time.
    if (!engine.IsUnknownWord(word))
    {
        _timesTypedUnknown.erase(word);
        return;
    }
    // A safety net for a very long session: these are only ever a few.
    if (_timesTypedUnknown.size() > 1000)
        _timesTypedUnknown.clear();
    if (++_timesTypedUnknown[word] >= SuggestionEngine::kTimesTypedToLearn)
    {
        _timesTypedUnknown.erase(word);
        Learn(word, true);
    }
}

void TextService::FollowKeptWord(std::wstring_view textBeforeCaret, Suggestions &suggestions)
{
    if (!_keptWord.active)
        return;
    const std::wstring &word = _keptWord.word;

    // Still right after it: Space just adds a space (the correction stays
    // on offer, not applied) - the user already said no to it once.
    if (suggestions.word == word)
    {
        suggestions.middleIsActive = false;
        suggestions.learnIfKept = false;
        if (_undone.active && !_undone.placed && _undone.typed == word && textBeforeCaret.ends_with(word))
        {
            std::wstring_view prefix = textBeforeCaret.substr(0, textBeforeCaret.size() - word.size());
            if (prefix.size() > kUndonePrefixChars)
                prefix.remove_prefix(prefix.size() - kUndonePrefixChars);
            _undone.prefix = std::wstring(prefix);
            _undone.placed = true;
        }
        return;
    }

    // Finished: a space or punctuation typed right after the word, which
    // is still exactly as it was restored.
    bool finished = suggestions.word.empty() && textBeforeCaret.size() > word.size() &&
        !std::iswdigit(textBeforeCaret.back()) &&
        textBeforeCaret.substr(textBeforeCaret.size() - 1 - word.size(), word.size()) == word;
    if (finished && _keptWord.learn)
        Learn(word);
    // Either way it's no longer followed: finished, or edited.
    Logging::Debug(std::wstring(L"kept word [") + Logging::Text(word) + (finished ? L"] finished" : L"] edited: word=[") +
        (finished ? L"" : Logging::Text(suggestions.word) + L"]"));
    // Kept exactly as typed: the user meant it. Edited: FollowUndoneWord
    // waits for the word it becomes. (Decided before the reset: word is
    // a reference into _keptWord.)
    bool keptAsTyped = finished && _undone.active && _undone.typed == word;
    _keptWord = {};
    if (keptAsTyped)
    {
        Note(L"undone", L"kept", { _undone.typed, _undone.correction });
        _undone = {};
    }
}

void TextService::FollowUndoneWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions)
{
    // Still at the caret as restored: FollowKeptWord's. Still being typed:
    // not finished yet.
    if (!_undone.active || _keptWord.active || !suggestions.word.empty())
        return;
    // Finished: the word before the space or mark just typed - after any
    // correction that key applied, so what's in the text now.
    std::wstring_view before = textBeforeCaret;
    if (!before.empty())
        before.remove_suffix(1);
    auto isWordChar = [](wchar_t c) { return std::iswalpha(c) || c == 0x0027 || c == 0x2019 || c == L'-'; };
    size_t start = before.size();
    while (start > 0 && isWordChar(before[start - 1]))
        --start;
    // No word there (deleted, not yet retyped; or a state in between): not
    // finished yet.
    if (start == before.size())
        return;
    // At the undone word's place - or somewhere else, which leaves it as
    // it is (a few characters of earlier text, so the window doesn't
    // matter, and an edit further back counts as leaving too).
    bool samePlace = !_undone.placed || before.substr(0, start).ends_with(_undone.prefix);
    if (samePlace)
        Note(L"undone", L"edited", { _undone.typed, _undone.correction, before.substr(start) });
    else
        Note(L"undone", L"left", { _undone.typed, _undone.correction });
    _undone = {};
}

void TextService::DropUndoneWord(const wchar_t *how)
{
    if (!_undone.active)
        return;
    Note(L"undone", how, { _undone.typed, _undone.correction });
    _undone = {};
}

TextService::~TextService()
{
    ClearPendingCorrection();

    if (_threadMgr != nullptr)
    {
        _threadMgr->Release();
        _threadMgr = nullptr;
    }
}

STDMETHODIMP TextService::QueryInterface(REFIID riid, void **ppvObj)
{
    if (ppvObj == nullptr)
        return E_INVALIDARG;

    if (riid == IID_IUnknown || riid == IID_ITfTextInputProcessor || riid == IID_ITfTextInputProcessorEx)
    {
        *ppvObj = static_cast<ITfTextInputProcessorEx *>(this);
    }
    else if (riid == IID_ITfThreadMgrEventSink)
    {
        *ppvObj = static_cast<ITfThreadMgrEventSink *>(this);
    }
    else if (riid == IID_ITfTextEditSink)
    {
        *ppvObj = static_cast<ITfTextEditSink *>(this);
    }
    else if (riid == IID_ITfTextLayoutSink)
    {
        *ppvObj = static_cast<ITfTextLayoutSink *>(this);
    }
    else if (riid == IID_ITfKeyEventSink)
    {
        *ppvObj = static_cast<ITfKeyEventSink *>(this);
    }
    else
    {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) TextService::AddRef()
{
    return InterlockedIncrement(&_refCount);
}

STDMETHODIMP_(ULONG) TextService::Release()
{
    LONG count = InterlockedDecrement(&_refCount);
    if (count == 0)
    {
        DllRelease();
        delete this;
    }
    return count;
}

// Every entry point TSF, COM or Windows calls in this file (the sink
// methods, hooks, the subclass procedure) is a function-try-block: a C++
// exception leaving one (std::bad_alloc, std::out_of_range) would go on
// into the host app and crash it. It's caught there and the call does
// nothing - a key goes to the app as if the text service weren't there.

STDMETHODIMP TextService::Activate(ITfThreadMgr *ptim, TfClientId tid)
try
{
    // Legacy entry point kept only because ITfTextInputProcessor requires it;
    // TSF always calls ActivateEx on processors that implement it.
    return ActivateEx(ptim, tid, 0);
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::Deactivate()
try
{
    _caretOverlay.Hide();
    UnwatchHostWindow();

    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _currentWord.clear();
    _middleSuggestion.clear();
    _middleIsAutocorrect = false;
    _rightSuggestion.clear();
    ClearPendingCorrection();
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordAtCaret.clear();

    if (_threadMgr != nullptr)
    {
        ITfKeystrokeMgr *keystrokeMgr = nullptr;
        if (SUCCEEDED(_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void **>(&keystrokeMgr))))
        {
            keystrokeMgr->UnadviseKeyEventSink(_clientId);
            keystrokeMgr->Release();
        }
    }

    SetFocusedContext(nullptr);
    UnadviseThreadMgrSink();

    if (_threadMgr != nullptr)
    {
        _threadMgr->Release();
        _threadMgr = nullptr;
    }
    _clientId = TF_CLIENTID_NULL;
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::ActivateEx(ITfThreadMgr *ptim, TfClientId tid, DWORD /*dwFlags*/)
try
{
    if (ptim == nullptr)
        return E_INVALIDARG;

    _threadMgr = ptim;
    _threadMgr->AddRef();
    _clientId = tid;

    AdviseThreadMgrSink();

    ITfKeystrokeMgr *keystrokeMgr = nullptr;
    if (SUCCEEDED(_threadMgr->QueryInterface(IID_ITfKeystrokeMgr, reinterpret_cast<void **>(&keystrokeMgr))))
    {
        [[maybe_unused]] HRESULT adviseHr =
            keystrokeMgr->AdviseKeyEventSink(_clientId, static_cast<ITfKeyEventSink *>(this), TRUE);

        // As a speech-category service we only see every Space and
        // Backspace while we're the *foreground* key event sink. That was
        // the case in every app tested, but a keyboard-category TIP the
        // user picks (e.g. a Japanese IME) presumably takes it over - and then we
        // deliberately stay out of its way rather than fight it for Space.
        // Logged so that case is easy to spot.
        CLSID foreground = CLSID_NULL;
        HRESULT foregroundHr = keystrokeMgr->GetForeground(&foreground);
        bool isForeground = SUCCEEDED(foregroundHr) && IsEqualCLSID(foreground, CLSID_PredictiveInputTextService);
        LogInProcess(L"ActivateEx: AdviseKeyEventSink=" + HrToString(adviseHr) +
            (isForeground ? L", foreground key sink" : L", NOT the foreground key sink"));
        keystrokeMgr->Release();
    }

    // Pick up whatever document is already focused; OnSetFocus only fires
    // on subsequent changes, not for the state at the moment we activate.
    ITfDocumentMgr *focus = nullptr;
    if (SUCCEEDED(_threadMgr->GetFocus(&focus)) && focus != nullptr)
    {
        OnSetFocus(focus, nullptr);
        focus->Release();
    }

    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

void TextService::AdviseThreadMgrSink()
{
    if (_threadMgr == nullptr)
        return;

    ITfSource *source = nullptr;
    if (SUCCEEDED(_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void **>(&source))))
    {
        source->AdviseSink(IID_ITfThreadMgrEventSink, static_cast<ITfThreadMgrEventSink *>(this),
            &_threadMgrEventSinkCookie);
        source->Release();
    }
}

void TextService::UnadviseThreadMgrSink()
{
    if (_threadMgr == nullptr || _threadMgrEventSinkCookie == TF_INVALID_COOKIE)
        return;

    ITfSource *source = nullptr;
    if (SUCCEEDED(_threadMgr->QueryInterface(IID_ITfSource, reinterpret_cast<void **>(&source))))
    {
        source->UnadviseSink(_threadMgrEventSinkCookie);
        source->Release();
    }
    _threadMgrEventSinkCookie = TF_INVALID_COOKIE;
}

// Firefox, Thunderbird and the other Gecko programs (see
// _keyDownOnlyWhenTestEats): known by the program's name from the first key
// on, or else by Gecko's window class on the context's window or its
// top-level window (a fork not named here).
static bool IsMozillaContext(ITfContext *context)
{
    static const bool s_geckoExe = []
    {
        const std::wstring exe = AppExclusions::CurrentExe();
        for (const wchar_t *gecko : { L"firefox.exe", L"librewolf.exe", L"waterfox.exe",
                 L"floorp.exe", L"zen.exe", L"thunderbird.exe" })
        {
            if (exe == gecko)
                return true;
        }
        return false;
    }();
    if (s_geckoExe)
        return true;
    bool mozilla = false;
    ITfContextView *view = nullptr;
    if (context != nullptr && SUCCEEDED(context->GetActiveView(&view)) && view != nullptr)
    {
        HWND hwnd = nullptr;
        if (SUCCEEDED(view->GetWnd(&hwnd)) && hwnd != nullptr)
        {
            wchar_t className[64] = {};
            mozilla = GetClassNameW(hwnd, className, 64) > 0 && wcscmp(className, L"MozillaWindowClass") == 0;
            HWND root = GetAncestor(hwnd, GA_ROOT);
            if (!mozilla && root != nullptr && GetClassNameW(root, className, 64) > 0)
                mozilla = wcscmp(className, L"MozillaWindowClass") == 0;
        }
        view->Release();
    }
    return mozilla;
}

void TextService::SetFocusedContext(ITfContext *context)
{
    if (_focusedContext != nullptr)
    {
        ITfSource *source = nullptr;
        if (SUCCEEDED(_focusedContext->QueryInterface(IID_ITfSource, reinterpret_cast<void **>(&source))))
        {
            if (_textEditSinkCookie != TF_INVALID_COOKIE)
                source->UnadviseSink(_textEditSinkCookie);
            if (_textLayoutSinkCookie != TF_INVALID_COOKIE)
                source->UnadviseSink(_textLayoutSinkCookie);
            source->Release();
        }
        _textEditSinkCookie = TF_INVALID_COOKIE;
        _textLayoutSinkCookie = TF_INVALID_COOKIE;

        _focusedContext->Release();
        _focusedContext = nullptr;
    }

    _mozillaHost = false;
    if (context != nullptr)
    {
        _focusedContext = context;
        _focusedContext->AddRef();

        _mozillaHost = IsMozillaContext(_focusedContext);

        ITfSource *source = nullptr;
        if (SUCCEEDED(_focusedContext->QueryInterface(IID_ITfSource, reinterpret_cast<void **>(&source))))
        {
            source->AdviseSink(IID_ITfTextEditSink, static_cast<ITfTextEditSink *>(this), &_textEditSinkCookie);
            source->AdviseSink(IID_ITfTextLayoutSink, static_cast<ITfTextLayoutSink *>(this), &_textLayoutSinkCookie);
            source->Release();
        }
    }
}

STDMETHODIMP TextService::OnInitDocumentMgr(ITfDocumentMgr * /*pdim*/)
try
{
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnUninitDocumentMgr(ITfDocumentMgr * /*pdim*/)
try
{
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnSetFocus(ITfDocumentMgr *pdimFocus, ITfDocumentMgr * /*pdimPrevFocus*/)
try
{
    ITfContext *context = nullptr;
    if (pdimFocus != nullptr)
        pdimFocus->GetTop(&context);

    // TSF can fire OnSetFocus more than once in a row for the SAME document
    // - e.g. right after AcceptCandidate commits an edit. Clearing state as
    // if focus genuinely moved would wipe out a word that was just typed,
    // right as the user keeps typing, and Space would silently drop a
    // pending correction. Only treat
    // this as a real focus change when the context is actually different.
    if (context == _focusedContext)
    {
        if (context != nullptr)
            context->Release();
        return S_OK;
    }

    // Whatever word/range we were tracking belongs to the document losing
    // focus; never carry it into whatever's next.
    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _currentWord.clear();
    _middleSuggestion.clear();
    _middleIsAutocorrect = false;
    _rightSuggestion.clear();
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordAtCaret.clear();
    _justLearned.clear();
    _dismissedWord.clear();
    _pasting = false;
    _typing = false;
    _typingBaselineKnown = false;
    _wordKeysPending = 0;
    _lettersInARow = 0;

    SetFocusedContext(context);

    Logging::Debug(context != nullptr
        ? L"OnSetFocus: acquired a text context"
        : L"OnSetFocus: focus cleared (no editable context)");

    // Always: the word it showed was in the document losing focus. Browsers
    // move focus to an empty document of their own, not to none at all, so
    // without this the bar would stay up on the next page of a web app.
    _caretOverlay.Hide();

    if (context != nullptr)
        context->Release();

    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnPushContext(ITfContext * /*pic*/)
try
{
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnPopContext(ITfContext * /*pic*/)
try
{
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnEndEdit(ITfContext *pic, TfEditCookie ecReadOnly, ITfEditRecord *pEditRecord)
try
{
    Brake::Timer timer(L"text change");
    // Stepped aside in this app (Brake): nothing shown, nothing read.
    if (Brake::Engaged())
    {
        _caretOverlay.Hide();
        return S_OK;
    }
    // Debug builds log the text around the caret - never a password's.
    if (pic != nullptr && IsProseField(pic, ecReadOnly))
        LogCurrentTextContext(pic, ecReadOnly);

    bool changedText = EditChangedText(pEditRecord);

    if (changedText)
    {
        _typing = !_clickedSinceKey;
        RefreshSuggestions(pic, ecReadOnly);
    }
    else
    {
        // Pure selection/cursor movement (arrow keys, mouse click) with no
        // text change. Suggestions should only appear while actively
        // typing a word, not just because the caret happens to land next
        // to existing text - otherwise clicking back into "hello|" makes
        // Space silently eat itself trying to "accept" a word that's
        // already there instead of just inserting a space.
        if (_currentWordRange != nullptr)
        {
            _currentWordRange->Release();
            _currentWordRange = nullptr;
        }
        _currentWord.clear();
        _middleSuggestion.clear();
        _rightSuggestion.clear();
        _caretOverlay.Hide();
        // Moved away from a restored word: not followed any more (and not
        // learned - only finishing it in place counts). Unless the caret is
        // still right after that very word: a browser reports selection
        // changes of its own after our stepwise edits (Edge),
        // and a word just restored would be dropped on those, unlearned.
        // While the browser replays our steps, it also selects each
        // character it deletes: a selection that isn't a caret is part of
        // that replay too.
        std::wstring atCaret;
        bool collapsed = false;
        bool echo = false;
        if (pic != nullptr)
        {
            TF_SELECTION sel{};
            ULONG fetched = 0;
            if (SUCCEEDED(pic->GetSelection(ecReadOnly, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) && fetched == 1)
            {
                BOOL isEmpty = FALSE;
                WordAtCaret at;
                collapsed = SUCCEEDED(sel.range->IsEmpty(ecReadOnly, &isEmpty)) && isEmpty;
                if (collapsed && ReadWordAtCaret(ecReadOnly, sel.range, at))
                {
                    atCaret = at.suggestions.word;
                    echo = IsOwnEditEcho(at.before);
                }
                if (at.wordRange != nullptr)
                    at.wordRange->Release();
                sel.range->Release();
            }
        }
        if (!collapsed && OwnEditWindowOpen())
            echo = true;
        Logging::Debug(L"selection only: word=[" + Logging::Text(atCaret) + L"] collapsed=" + (collapsed ? L"1" : L"0") +
            L" echo=" + (echo ? L"1" : L"0"));
        // An echo of our own steps (see _ownEditStates): nothing happened.
        if (echo)
            return S_OK;
        if (!(_keptWord.active && !atCaret.empty() && atCaret == _keptWord.word))
            _keptWord = {};
        if (atCaret.empty() || atCaret != _lastWordAtCaret)
        {
            _lastWordAtCaret.clear();
            // Whatever word the caret is at now wasn't typed just now.
            _typingBaselineKnown = false;
        }
    }

    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

bool TextService::EditChangedText(ITfEditRecord *pEditRecord)
{
    if (pEditRecord == nullptr)
        return false;

    // TF_GTP_INCL_TEXT must be set in dwFlags to include text changes in
    // the enumeration at all - without it, GetTextAndPropertyUpdates only
    // ever returns property updates, and since cProperties=0 means "no
    // properties of interest", the enumeration is always empty.
    IEnumTfRanges *ranges = nullptr;
    if (FAILED(pEditRecord->GetTextAndPropertyUpdates(TF_GTP_INCL_TEXT, nullptr, 0, &ranges)) || ranges == nullptr)
        return false;

    ITfRange *range = nullptr;
    ULONG fetched = 0;
    bool changed = (ranges->Next(1, &range, &fetched) == S_OK && fetched == 1);

    if (range != nullptr)
        range->Release();
    ranges->Release();
    return changed;
}

STDMETHODIMP TextService::OnLayoutChange(ITfContext *pic, TfLayoutCode /*lcode*/, ITfContextView * /*pView*/)
try
{
    if (pic == _focusedContext)
        RequestOverlayRefresh();
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

void TextService::RequestOverlayRefresh()
{
    // No edit cookie is available here - called from contexts outside any
    // edit session (OnLayoutChange, WM_WINDOWPOSCHANGED) - so grab a
    // short-lived read-only one just to re-read the caret's screen position.
    if (_focusedContext == nullptr)
        return;
    // A click into existing text is a layout change too, and must not open
    // the bar: suggestions are for typing. It can't simply be "only move a
    // bar that's up": Chromium knows the caret's position only by this
    // refresh, so that's what first shows the bar while typing.
    if (!_typing && !_caretOverlay.IsVisible())
        return;

    ITfContext *pic = _focusedContext;
    CallbackEditSession *session = new (std::nothrow) CallbackEditSession(
        [this, pic](TfEditCookie ec) { RefreshSuggestions(pic, ec); });
    if (session == nullptr)
        return;

    HRESULT sessionHr = S_OK;
    pic->RequestEditSession(_clientId, session, TF_ES_SYNC | TF_ES_READ, &sessionHr);
    session->Release();
}

void TextService::RefreshSuggestions(ITfContext *pic, TfEditCookie ec)
{
    // Our edit for Space or a mark, whose key comes next: the word is done.
    if (_keyFollows)
    {
        Logging::Debug(L"refresh: key follows");
        _ownEditSync = false;
        _caretOverlay.Hide();
        if (_currentWordRange != nullptr)
        {
            _currentWordRange->Release();
            _currentWordRange = nullptr;
        }
        _currentWord.clear();
        _middleSuggestion.clear();
        _middleIsAutocorrect = false;
        _rightSuggestion.clear();
        _lastWordAtCaret.clear();
        _lastWordCounts = false;
        _typingBaselineKnown = false;
        return;
    }

    // Password fields and other non-prose fields (see IsProseField): checked
    // before any text is read, and treated exactly like the feature being
    // off - nothing shown, no key intercepted.
    bool proseField = pic == nullptr || IsProseField(pic, ec);
    if (proseField != _inProseField)
    {
        _inProseField = proseField;
        LogInProcess(proseField ? L"field: prose, suggesting" : L"field: password or structured (input scope), staying out");
    }
    if (!LanguageState::IsActive() || !proseField)
    {
        // Tray app not running, or running with the feature turned off:
        // act as if this TIP weren't installed at all. No registry
        // fallback here on purpose (unlike LanguageState::Read()) - see
        // language_state.h.
        _caretOverlay.Hide();
        if (_currentWordRange != nullptr)
        {
            _currentWordRange->Release();
            _currentWordRange = nullptr;
        }
        _currentWord.clear();
        _middleSuggestion.clear();
        _middleIsAutocorrect = false;
        _rightSuggestion.clear();
        ClearPendingCorrection();
        _keptWord = {};
        DropUndoneWord(L"left");
        _lastWordAtCaret.clear();
        _typingBaselineKnown = false;
        return;
    }

    EnsureDictionariesLoaded();
    ReloadLearnedWordsIfChanged();

    if (pic == nullptr)
    {
        _caretOverlay.Hide();
        return;
    }

    ITfContextView *view = nullptr;
    if (FAILED(pic->GetActiveView(&view)) || view == nullptr)
    {
        _caretOverlay.Hide();
        return;
    }

    HWND hostHwnd = nullptr;
    if (SUCCEEDED(view->GetWnd(&hostHwnd)) && hostHwnd != nullptr)
    {
        // GetWnd() typically returns the inner edit control, not the
        // top-level window. Moving a top-level window doesn't change its
        // children's position relative to it, so only the top-level window
        // itself actually receives WM_WINDOWPOSCHANGED on a screen move.
        HWND rootHwnd = GetAncestor(hostHwnd, GA_ROOT);
        WatchHostWindow(rootHwnd != nullptr ? rootHwnd : hostHwnd);
    }

    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
    {
        view->Release();
        _caretOverlay.Hide();
        return;
    }

    RECT rect{};
    BOOL clipped = FALSE;
    bool havePosition = SUCCEEDED(view->GetTextExt(ec, sel.range, &rect, &clipped)) && !clipped;
    // The app reports the caret in its own coordinates - scaled for an app
    // that only knows one DPI (the one at its start), on a PC whose monitors
    // differ. The bar is placed in physical ones (CandidateWindow), so
    // convert: for an app aware of each monitor's DPI this changes nothing.
    // Without it the bar lands on the wrong monitor.
    if (havePosition && hostHwnd != nullptr)
    {
        POINT topLeft{ rect.left, rect.top };
        POINT bottomRight{ rect.right, rect.bottom };
        if (LogicalToPhysicalPointForPerMonitorDPI(hostHwnd, &topLeft) &&
            LogicalToPhysicalPointForPerMonitorDPI(hostHwnd, &bottomRight))
        {
            rect = { topLeft.x, topLeft.y, bottomRight.x, bottomRight.y };
        }
    }

    // Only offer suggestions for a plain caret, not an actual selection -
    // replacing selected text isn't what Space or a click should do here.
    BOOL isEmptySelection = FALSE;
    bool collapsed = SUCCEEDED(sel.range->IsEmpty(ec, &isEmptySelection)) && isEmptySelection;

    Suggestions suggestions;
    ITfRange *wordRange = nullptr;

    WordAtCaret at;
    if (collapsed && ReadWordAtCaret(ec, sel.range, at))
    {
        // An echo of our own stepwise edit (see _ownEditStates): the host
        // reporting a state we left behind a moment ago. Nothing happened.
        if (!_ownEditStates.empty())
        {
            bool echo = IsOwnEditEcho(at.before);
            Logging::Debug(std::wstring(L"own edit: before=[") + Logging::Text(at.before) + L"] echo=" + (echo ? L"1" : L"0") +
                L" sync=" + (_ownEditSync ? L"1" : L"0") + L" states=" + std::to_wstring(_ownEditStates.size()));
            if (echo && !_ownEditSync)
            {
                if (at.wordRange != nullptr)
                    at.wordRange->Release();
                sel.range->Release();
                view->Release();
                return;
            }
            _ownEditSync = false;
            if (!echo)
                _ownEditStates.clear();
        }
        if (at.german != _typingGerman)
        {
            _typingGerman = at.german;
            Logging::Debug(at.german ? L"language: German" : L"language: English");
            // Which word tipped it, and whether detection or the tray's
            // choice did.
            if (!at.suggestions.word.empty())
                Note(L"lang", LanguageState::IsAutoDetectOn() ? L"detected" : L"chosen", { at.suggestions.word });
        }
        suggestions = at.suggestions;
        // Not typed - pasted, or more letters at once than keys typed: left
        // alone like a word Esc dismissed (suggestions apply only while
        // single letters are typed).
        bool untyped = ArrivedUntyped(suggestions.word);
        if ((_pasting || untyped) && !suggestions.word.empty())
            _dismissedWord = suggestions.word;
        bool dismissed = FollowDismissedWord(suggestions);
        if (dismissed)
        {
            _keptWord = {};
            DropUndoneWord(L"left");
        }
        FollowKeptWord(at.before, suggestions);
        FollowUndoneWord(at.before, suggestions);
        NoticeFinishedWord(at.before, suggestions, at.german ? _german : _english);
        // Nor does finishing a pasted or dismissed word count as typing it.
        if (dismissed || _pasting)
            _lastWordCounts = false;
        _lastWordTyped = !dismissed && !_pasting;
        // No popup, nothing for Space or punctuation to do.
        if (dismissed)
            suggestions = Suggestions{};
        wordRange = at.wordRange; // released below unless kept
        at.wordRange = nullptr;
    }
    else
    {
        // A selection, or unreadable: typing starts over from the next word.
        _typingBaselineKnown = false;
    }

    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }

    if (!suggestions.word.empty() && havePosition)
    {
        _currentWord = suggestions.word;
        _currentWordRange = wordRange; // ownership transferred here
        wordRange = nullptr;
        _middleSuggestion = suggestions.middle;
        _middleIsAutocorrect = suggestions.middleIsActive;
        _rightSuggestion = suggestions.right;
        _learnIfKept = suggestions.learnIfKept;
        _middleOnlyAddsLetters = suggestions.middleOnlyAddsLetters;
        _middleWhy = suggestions.why;

        // Suggestion state (_middleSuggestion/_middleIsAutocorrect/etc.) is
        // always computed and kept live regardless of this setting -
        // Space and Backspace still work exactly as if the bar were
        // visible. Only the actual drawing is conditional: some users want
        // the correction/completion behavior without a bar popping up
        // over their cursor on every keystroke.
        if (LanguageState::IsPopupVisible() && !_clickedSinceKey)
        {
            LanguageState::Highlight highlight = LanguageState::ReadHighlight();
            HighlightColors::Colors colors = HighlightColors::Resolve(highlight.color, highlight.strong);
            _caretOverlay.SetActiveColors(colors.fill, colors.text);
            _caretOverlay.SetCandidates(L"\"" + _currentWord + L"\"", _middleSuggestion, _rightSuggestion, _middleIsAutocorrect);
            _caretOverlay.ShowAt(rect);
        }
        else
        {
            _caretOverlay.Hide();
        }
    }
    else
    {
        _currentWord.clear();
        _middleSuggestion.clear();
        _middleIsAutocorrect = false;
        _rightSuggestion.clear();
        _caretOverlay.Hide();
    }

    if (wordRange != nullptr)
        wordRange->Release();

    sel.range->Release();
    view->Release();
}

bool TextService::ReadWordAtCaret(TfEditCookie ec, ITfRange *caret, WordAtCaret &out)
{
    ITfRange *beforeRange = nullptr;
    if (FAILED(caret->Clone(&beforeRange)) || beforeRange == nullptr)
        return false;
    beforeRange->Collapse(ec, TF_ANCHOR_START);
    LONG shifted = 0;
    beforeRange->ShiftStart(ec, -kContextWindow, &shifted, nullptr);
    // Moved less than asked: the buffer reaches the document start.
    out.reachesDocumentStart = shifted > -kContextWindow;

    wchar_t beforeBuf[kContextWindow + 1] = {};
    ULONG beforeLen = 0;
    beforeRange->GetText(ec, 0, beforeBuf, kContextWindow, &beforeLen);
    out.before.assign(beforeBuf, beforeLen);

    // Typos are judged against the keyboard actually in use (it can change
    // while the app runs, e.g. via Win+Space); cheap to check, only re-read
    // when it did.
    HKL keyboardLayout = GetKeyboardLayout(0);
    if (keyboardLayout != _keyboardLayout)
    {
        _keyboardLayout = keyboardLayout;
        KeyboardLayout keys = ReadKeyboardLayout(keyboardLayout);
        _english.SetKeyboardLayout(keys);
        _german.SetKeyboardLayout(keys);
    }

    // The language: detected from the text before the caret, the tray's
    // choice as the starting point (language_detector.h).
    LanguageDetector::Language tray = LanguageState::Read() == LanguageState::Language::German
        ? LanguageDetector::Language::German : LanguageDetector::Language::English;
    // Only what was typed counts (_typedWords): right after Ctrl+V the
    // pasted text is all there is before the caret, and it would decide
    // the language ("und" became "understand" after pasted English). The word at the
    // caret counts unless it was pasted or dismissed.
    bool wordAtCaretTyped = !_pasting && (_dismissedWord.empty() || !out.before.ends_with(_dismissedWord));
    // With detection off in the tray, always the selected language.
    out.german = LanguageState::IsAutoDetectOn()
        ? _detector.Detect(out.before, tray, &_typedWords, wordAtCaretTyped) == LanguageDetector::Language::German
        : tray == LanguageDetector::Language::German;
    out.suggestions = (out.german ? _german : _english).Suggest(out.before, out.reachesDocumentStart);

    if (out.suggestions.word.empty())
    {
        beforeRange->Release();
        return true;
    }
    // beforeRange spans [caret - kContextWindow, caret); narrow its start to
    // exactly the word boundary - in the same edit session the text was
    // read in, so the two can't disagree.
    beforeRange->ShiftStart(ec, static_cast<LONG>(out.suggestions.wordStart), &shifted, nullptr);
    out.wordRange = beforeRange;
    return true;
}

// Text replaced in steps: see the declaration.
struct TextService::StepwiseReplace
{
    std::shared_ptr<ITfContext> pic;
    // The text being replaced; after the last step it spans the new text.
    std::shared_ptr<ITfRange> range;
    std::wstring text;
    // The app types a key after the last step (Space, a mark): the word is
    // finished then, not before - see _keyFollows.
    bool keyFollows = false;
    // Runs first, in the first step's session, before the plan is made from
    // the range's text: to widen the range, or to settle text and
    // keyFollows once chained is known.
    std::function<void(TfEditCookie ec, StepwiseReplace &steps)> before;
    // Runs in the last step's session; ok is false if an edit failed.
    std::function<void(TfEditCookie ec, StepwiseReplace &steps, bool ok)> done;

    // A step was queued by the host: the next one is requested from inside
    // it (RunSteps), and the app's key, if any, has been eaten.
    bool chained = false;
    bool finished = false;
    bool succeeded = false;

    // Before the plan, before() may still provide the range.
    bool HasSteps() const { return !finished && (range != nullptr || !_planned); }
    // Done and right, or still to come in queued sessions.
    bool Succeeded(bool queued) const { return finished ? succeeded : queued; }

    // One step: the plan on the first, then one character deleted, or the
    // new text inserted, and done on the last.
    void Step(TfEditCookie ec)
    {
        if (!_planned)
            Plan(ec);
        if (!_failed && _toDelete > 0)
        {
            DeleteLast(ec);
            --_toDelete;
        }
        else if (!_failed && !_toInsert.empty())
        {
            Insert(ec);
            _toInsert.clear();
        }
        if (_failed || (_toDelete == 0 && _toInsert.empty()))
        {
            finished = true;
            succeeded = !_failed;
            // No range: before() didn't find the text it was to replace
            // (the app hadn't reported its last key yet, say - a browser
            // does that a moment later). Then nothing was edited, and
            // reading from it would crash the app (seen with a "." typed
            // 20 ms after Space in Slate).
            wchar_t buf[kMaxLength + 1];
            ULONG read = 0;
            if (range == nullptr)
                Logging::Debug(L"steps done: no range (the text to replace wasn't found), ok=0");
            else if (SUCCEEDED(range->GetText(ec, 0, buf, kMaxLength + 1, &read)))
                Logging::Debug(std::wstring(L"steps done: range=[") + Logging::Text(std::wstring_view(buf, std::min<ULONG>(read, kMaxLength))) +
                    L"] ok=" + (_failed ? L"0" : L"1"));
            if (done)
                done(ec, *this, !_failed);
        }
    }

private:
    // What's there now against what it becomes: the common start stays,
    // the rest goes one character at a time, the new rest comes in one.
    void Plan(TfEditCookie ec)
    {
        _planned = true;
        if (before)
            before(ec, *this);
        if (range == nullptr)
        {
            _failed = true;
            return;
        }
        wchar_t buf[kMaxLength + 1];
        ULONG read = 0;
        if (FAILED(range->GetText(ec, 0, buf, kMaxLength + 1, &read)) || read > kMaxLength)
        {
            _failed = true;
            return;
        }
        std::wstring current(buf, read);
        size_t common = 0;
        while (common < current.size() && common < text.size() && current[common] == text[common])
            ++common;
        _toDelete = current.size() - common;
        _toInsert = text.substr(common);
        Logging::Debug(L"steps: [" + Logging::Text(current) + L"] -> [" + Logging::Text(text) + L"]: delete " + std::to_wstring(_toDelete) +
            L", insert [" + Logging::Text(_toInsert) + L"]");
    }

    void DeleteLast(TfEditCookie ec)
    {
        ITfRange *tail = nullptr;
        if (FAILED(range->Clone(&tail)) || tail == nullptr)
        {
            _failed = true;
            return;
        }
        LONG shifted = 0;
        if (FAILED(tail->Collapse(ec, TF_ANCHOR_END)) || FAILED(tail->ShiftStart(ec, -1, &shifted, nullptr)) ||
            shifted != -1 || FAILED(tail->SetText(ec, 0, L"", 0)))
        {
            _failed = true;
        }
        tail->Release();
    }

    void Insert(TfEditCookie ec)
    {
        ITfRange *at = nullptr;
        if (FAILED(range->Clone(&at)) || at == nullptr)
        {
            _failed = true;
            return;
        }
        if (FAILED(at->Collapse(ec, TF_ANCHOR_END)) ||
            FAILED(at->SetText(ec, 0, _toInsert.c_str(), static_cast<LONG>(_toInsert.size()))) ||
            FAILED(range->ShiftEndToRange(ec, at, TF_ANCHOR_END)))
        {
            _failed = true;
        }
        at->Release();
    }

    // Words, not paragraphs: a longer range isn't replaced at all.
    static constexpr ULONG kMaxLength = 1024;
    bool _planned = false;
    bool _failed = false;
    size_t _toDelete = 0;
    std::wstring _toInsert;
};

bool TextService::RunSteps(const std::shared_ptr<StepwiseReplace> &steps)
{
    auto self = HoldRef(this);
    while (steps->HasSteps())
    {
        CallbackEditSession *session = new (std::nothrow) CallbackEditSession(
            [self, steps](TfEditCookie ec)
            {
                steps->Step(ec);
                self->NoteOwnEdit(ec, *steps);
                // The refresh this session ends with (OnEndEdit) mustn't
                // take a half-replaced word for one being typed; after the
                // last step it may look, unless the app's key is still to
                // come.
                self->_keyFollows = steps->HasSteps() || steps->keyFollows;
                if (steps->chained && steps->HasSteps())
                    self->RunSteps(steps);
            });
        if (session == nullptr)
            return false;
        if (steps->chained)
        {
            // Called from inside the step before: queued behind it.
            HRESULT sessionHr = E_FAIL;
            steps->pic->RequestEditSession(_clientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &sessionHr);
            session->Release();
            return true;
        }
        bool queued = false;
        RequestWriteSession(steps->pic.get(), session, L"step", &queued);
        session->Release();
        if (queued)
        {
            steps->chained = true;
            return true;
        }
    }
    return false;
}

bool TextService::OwnEditWindowOpen() const
{
    return !_ownEditStates.empty() && GetTickCount64() - _ownEditTick < kOwnEditEchoMs;
}

bool TextService::IsOwnEditEcho(const std::wstring &before) const
{
    return OwnEditWindowOpen() &&
        std::find(_ownEditStates.begin(), _ownEditStates.end(), before) != _ownEditStates.end();
}

void TextService::NoteOwnEdit(TfEditCookie ec, const StepwiseReplace &steps)
{
    ITfRange *caret = nullptr;
    if (steps.range == nullptr || FAILED(steps.range->Clone(&caret)) || caret == nullptr)
        return;
    // From the range's end, not the selection: that's where the host's
    // caret is in the state it reports back.
    caret->Collapse(ec, TF_ANCHOR_END);
    WordAtCaret at;
    if (ReadWordAtCaret(ec, caret, at))
        _ownEditStates.push_back(at.before);
    if (at.wordRange != nullptr)
        at.wordRange->Release();
    caret->Release();
    _ownEditTick = GetTickCount64();
    _ownEditSync = !steps.HasSteps();
}

bool TextService::ApplyKeyAtCaret(KeyAction action, wchar_t trailing, int lettersTyped)
{
    if (_focusedContext == nullptr)
        return false;

    auto self = HoldRef(this);
    auto pic = HoldRef(_focusedContext);
    auto queued = std::make_shared<bool>(false);
    // A host that calls OnKeyDown only for keys its test ate (Firefox) also
    // drops the key when the text changed while handling it: there the key
    // is eaten and its character written with the word, as for a queued
    // edit.
    bool hostDropsKey = _keyDownOnlyWhenTestEats;
    auto ateKey = std::make_shared<bool>(false);
    auto steps = std::make_shared<StepwiseReplace>();
    steps->pic = pic;

    CallbackEditSession *session = new (std::nothrow) CallbackEditSession(
        [self, pic, action, trailing, queued, steps, lettersTyped, hostDropsKey, ateKey](TfEditCookie ec)
        {
            TF_SELECTION sel{};
            ULONG fetched = 0;
            if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
                return;

            WordAtCaret at;
            BOOL isEmpty = FALSE;
            bool collapsed = SUCCEEDED(sel.range->IsEmpty(ec, &isEmpty)) && isEmpty;
            if (collapsed)
                self->ReadWordAtCaret(ec, sel.range, at);

            Suggestions &s = at.suggestions;
            // A word Backspace just restored stays as typed (FollowKeptWord),
            // and so does one Esc or a paste dismissed.
            bool leftAlone = !s.word.empty() &&
                ((self->_keptWord.active && s.word == self->_keptWord.word) || s.word == self->_dismissedWord);
            if (leftAlone)
            {
                Logging::Debug(L"key: left alone [" + Logging::Text(s.word) + L"]");
                s.middleIsActive = false;
                s.learnIfKept = false;
            }
            // Fewer letters at the caret than were just typed in a row: the
            // app's text is behind (MarkText reported "h" when "haus" + Space
            // had been typed). An edit planned on that text lands in the wrong
            // place once the app catches up ("H aus", "Geburts,t") - so the
            // word is left as it is.
            bool behind = lettersTyped > 0 && !s.word.empty() && s.word.size() < static_cast<size_t>(lettersTyped);
            if (behind)
            {
                Logging::Debug(L"key: text behind the keys (word [" + Logging::Text(s.word) + L"], " +
                    std::to_wstring(lettersTyped) + L" letters typed) - left alone");
                // How often this happens in daily use, and in which apps.
                self->Note(L"behind", std::to_wstring(lettersTyped - static_cast<int>(s.word.size())), { s.word });
            }
            const std::wstring &chosen = action == KeyAction::TakeRight ? s.right : s.middle;
            bool apply = !behind && at.wordRange != nullptr && !chosen.empty() && chosen != s.word &&
                (action == KeyAction::TakeRight || (action == KeyAction::Space ? s.middleIsActive :
                 SuggestionEngine::AppliesOnPunctuation(s, trailing)));
            // Space or a mark in a session that ran at once: the app types
            // the key's character after our edit, whatever became of it.
            bool keyPasses = action != KeyAction::TakeRight && !*queued;
            // Space with a gray middle: the word stays, and why it wasn't
            // blue - what to look at when a wanted word wasn't taken.
            if (!apply && action == KeyAction::Space && !behind && !s.middle.empty() && s.middle != s.word)
            {
                std::wstring why = leftAlone ? L"left alone" : s.why;
                if (!leftAlone && s.whyNeeded > 0)
                    why += L" " + std::to_wstring(s.whyFrequency) + L"<" + std::to_wstring(s.whyNeeded);
                self->Note(L"passive", why, { s.word, s.middle, s.right });
            }
            if (!apply)
            {
                // A tap of Ctrl types nothing of its own, and a key the app
                // types needs nothing from us. A queued edit's key is eaten:
                // its character goes in at the caret (or over a selection,
                // as typing would).
                if (action != KeyAction::TakeRight && !keyPasses &&
                    SUCCEEDED(sel.range->SetText(ec, 0, &trailing, 1)))
                {
                    PlaceCaretAfter(ec, pic.get(), sel.range);
                }
                if (at.wordRange != nullptr)
                    at.wordRange->Release();
                sel.range->Release();
                return;
            }

            // The word becomes the suggestion, with the key's character
            // unless the app types it - in steps (StepwiseReplace), the
            // first of them here.
            if (hostDropsKey && keyPasses)
            {
                keyPasses = false;
                *ateKey = true;
            }
            std::wstring word = s.word;
            std::wstring text = chosen;
            if (!keyPasses)
                text += trailing;
            bool learnIfKept = action != KeyAction::TakeRight && s.learnIfKept;
            // For the diagnostics file.
            const wchar_t *event = action == KeyAction::TakeRight ? L"right" : MiddleKind(s.middleOnlyAddsLetters, word, chosen);
            const wchar_t *why = action == KeyAction::TakeRight ? L"" : s.why;
            std::wstring how = action == KeyAction::TakeRight ? L"ctrl" : action == KeyAction::Space ? L"space" : L"mark " + std::wstring(1, trailing);
            steps->range = HoldRef(at.wordRange);
            steps->text = text;
            steps->keyFollows = keyPasses;
            steps->done = [self, word, chosen, trailing, keyPasses, learnIfKept, event, why, how](TfEditCookie ec, StepwiseReplace &st, bool ok)
            {
                if (!ok)
                {
                    // A queued edit's key is eaten: its character still goes
                    // in, at the caret. (A key that passes, the app types.)
                    if (!keyPasses)
                    {
                        TF_SELECTION caret{};
                        ULONG got = 0;
                        if (SUCCEEDED(st.pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &caret, &got)) && got == 1)
                        {
                            caret.range->SetText(ec, 0, &trailing, 1);
                            caret.range->Release();
                        }
                    }
                    return;
                }
                PlaceCaretAfter(ec, st.pic.get(), st.range.get());
                // The undo record (an immediate Backspace reverts it).
                self->_lastCorrection.active = true;
                self->_lastCorrection.original = word;
                self->_lastCorrection.replacement = chosen + trailing;
                self->_lastCorrection.typedKey = keyPasses ? trailing : 0;
                self->_lastCorrection.learnIfKept = learnIfKept;
                self->_lastCorrection.event = event;
                Logging::Debug(L"Autocorrect: [" + Logging::Text(word) + L"] -> [" + Logging::Text(chosen + trailing) + L"]");
                self->Note(event, how, { word, chosen }, why);
                self->_typedWords.Add(chosen);
            };
            steps->Step(ec);
            self->NoteOwnEdit(ec, *steps);
            self->_keyFollows = steps->HasSteps() || steps->keyFollows;
            if (*queued && steps->HasSteps())
            {
                steps->chained = true;
                self->RunSteps(steps);
            }

            at.wordRange->Release();
            sel.range->Release();
        });

    if (session == nullptr)
        return false;
    _keyFollows = action != KeyAction::TakeRight;
    HRESULT hr = RequestWriteSession(pic.get(), session, L"key", queued.get());
    session->Release();
    if (SUCCEEDED(hr) && !*queued && steps->range != nullptr)
        RunSteps(steps);
    _keyFollows = false;
    // No manual cleanup here - see AcceptCandidate.
    return SUCCEEDED(hr) && (*queued || *ateKey);
}

bool TextService::PunctuationAfterCorrection(wchar_t mark, bool &eatKey)
{
    const std::wstring &replacement = _lastCorrection.replacement;
    if (!_lastCorrection.active || _focusedContext == nullptr || replacement.empty() || replacement.back() != L' ')
        return false;
    // "the " becomes "the,": the space Space added goes, the mark takes its
    // place. Still one correction - Backspace right after gives back the
    // typed word, as it would have before the mark.
    auto self = HoldRef(this);
    std::wstring written = replacement;
    std::wstring text = replacement.substr(0, replacement.size() - 1) + mark;
    wchar_t typedSpace = _lastCorrection.typedKey;
    auto steps = std::make_shared<StepwiseReplace>();
    steps->pic = HoldRef(_focusedContext);
    // What we wrote and the space the app typed, found by their text. If
    // the app types the mark as well (the key passes: not queued), only
    // that space goes.
    steps->before = [written, text, typedSpace](TfEditCookie ec, StepwiseReplace &st)
    {
        ITfRange *range = RangeBeforeCaret(ec, st.pic.get(), written);
        if (range == nullptr)
            return;
        st.range = TakeRef(range);
        st.keyFollows = typedSpace != 0 && !st.chained;
        st.text = st.keyFollows ? text.substr(0, text.size() - 1) : text;
    };
    steps->done = [self, text, mark](TfEditCookie ec, StepwiseReplace &st, bool ok)
    {
        if (!ok)
        {
            // A queued session's key was eaten: the mark still goes in, at
            // the caret. (Synchronously, a failure means the key passes.)
            if (st.chained && !st.keyFollows)
            {
                TF_SELECTION caret{};
                ULONG got = 0;
                if (SUCCEEDED(st.pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &caret, &got)) && got == 1)
                {
                    caret.range->SetText(ec, 0, &mark, 1);
                    caret.range->Release();
                }
            }
            return;
        }
        PlaceCaretAfter(ec, st.pic.get(), st.range.get());
        self->_lastCorrection.replacement = text;
        self->_lastCorrection.typedKey = st.keyFollows ? mark : 0;
    };
    _keyFollows = true;
    bool queued = RunSteps(steps);
    _keyFollows = false;
    bool ok = steps->Succeeded(queued);
    eatKey = ok && (typedSpace == 0 || queued);
    return ok;
}

wchar_t TextService::CorrectingPunctuationFor(WPARAM vk)
{
    // Which character a key makes depends on the layout ("?" is Shift+ß on
    // QWERTZ, Shift+/ on US). VkKeyScanEx answers the other way round -
    // which key and modifiers make a character - without touching the
    // thread's keyboard state (ToUnicodeEx would, and could swallow a
    // pending dead key).
    HKL layout = GetKeyboardLayout(0);
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool alt = GetKeyState(VK_MENU) < 0;
    // Which marks correct is decided in one place, the engine.
    for (wchar_t mark : { L',', L'!', L'?', L';', L':', L'.', L')', L'"', wchar_t(0x201C), wchar_t(0x201D),
        wchar_t(0x00AB), wchar_t(0x00BB) })
    {
        if (!SuggestionEngine::IsCorrectingPunctuation(mark))
            continue;
        SHORT key = VkKeyScanExW(mark, layout);
        if (key == -1 || LOBYTE(key) != vk)
            continue;
        BYTE modifiers = HIBYTE(key); // 1 Shift, 2 Ctrl, 4 Alt (AltGr is Ctrl+Alt)
        if (((modifiers & 1) != 0) == shift && ((modifiers & 2) != 0) == ctrl && ((modifiers & 4) != 0) == alt)
            return mark;
    }
    return 0;
}

bool TextService::PunctuationApplies(WPARAM vk) const
{
    Suggestions current;
    current.middleIsActive = _middleIsAutocorrect;
    current.middleOnlyAddsLetters = _middleOnlyAddsLetters;
    return !_currentWord.empty() && SuggestionEngine::AppliesOnPunctuation(current, CorrectingPunctuationFor(vk));
}

bool TextService::AcceptCandidate(int index, wchar_t trailing)
{
    if (index < 0 || index > 2)
        return false;
    if (_focusedContext == nullptr || _currentWordRange == nullptr || _currentWord.empty())
        return false;

    std::wstring replacement;
    switch (index)
    {
    case 0: replacement = _currentWord; break;        // keep what I typed, as-is
    case 1: replacement = _middleSuggestion; break;    // Space: completion or autocorrect
    case 2: replacement = _rightSuggestion; break;     // a click (Ctrl tapped: ApplyKeyAtCaret)
    }
    if (replacement.empty())
        return false; // no completion in that slot to accept

    // Accepting an autocorrect-sourced middle suggestion needs an undo
    // record (immediate Backspace reverts it); accepting a real completion
    // or the literal typed word doesn't get that treatment.
    bool isCorrection = (index == 1 && _middleIsAutocorrect);
    std::wstring original = _currentWord;
    bool learnIfKept = _middleIsAutocorrect && _learnIfKept;
    // A click on the typed word, "keep what I typed", teaches it (the second
    // time: see Learn) when Space would have changed it, as undoing the
    // correction does, or when no list knows it. Not a word Backspace
    // restored - finishing that teaches it already.
    const SuggestionEngine &engine = _typingGerman ? _german : _english;
    bool restored = _keptWord.active && _keptWord.word == original;
    bool learnNow = index == 0 && !restored && (learnIfKept || engine.IsUnknownWord(original));
    // For the diagnostics file: a click on the typed word keeps it against
    // whatever the middle offered.
    const wchar_t *event = index == 0 ? L"keep" : index == 2 ? L"right" :
        MiddleKind(_middleOnlyAddsLetters, original, _middleSuggestion);
    std::wstring offered = index == 0 ? _middleSuggestion : replacement;
    std::wstring how = index == 0 && _middleIsAutocorrect ? L"click active" : L"click";
    const wchar_t *why = index == 2 ? L"" : _middleWhy;
    // The undo record covers the trailing character too: Backspace right
    // after "the," gives back "teh", as after "the " - it undoes what the
    // last key did.
    replacement += trailing;

    // The steps own their own references (see HoldRef): if the host defers
    // a session, the nested OnEndEdit of an *earlier* edit may already have
    // released and nulled the member _currentWordRange by the time it runs.
    auto self = HoldRef(this);
    auto stored = HoldRef(_currentWordRange);
    auto steps = std::make_shared<StepwiseReplace>();
    steps->pic = HoldRef(_focusedContext);
    steps->text = replacement;
    // The word by its text right before the caret, as a key would find it
    // (the range from the last refresh may have drifted); that range if
    // the text isn't there.
    steps->before = [original, stored](TfEditCookie ec, StepwiseReplace &st)
    {
        ITfRange *range = RangeBeforeCaret(ec, st.pic.get(), original);
        st.range = range != nullptr ? TakeRef(range) : stored;
    };
    steps->done = [self, replacement, original, isCorrection, learnIfKept, event, why, offered, how](TfEditCookie ec, StepwiseReplace &st, bool ok)
    {
        if (!ok)
            return;
        PlaceCaretAfter(ec, st.pic.get(), st.range.get());
        if (isCorrection)
        {
            self->_lastCorrection.active = true;
            self->_lastCorrection.original = original;
            self->_lastCorrection.replacement = replacement;
            self->_lastCorrection.typedKey = 0;
            self->_lastCorrection.learnIfKept = learnIfKept;
            self->_lastCorrection.event = event;
        }
        self->Note(event, how, { original, offered }, why);
        self->_typedWords.Add(replacement);
    };

    Logging::Debug((isCorrection ? L"Autocorrect: [" : L"AcceptCandidate: [") + Logging::Text(original) +
        L"] -> [" + Logging::Text(replacement) + L"]");

    bool queued = RunSteps(steps);
    bool ok = steps->Succeeded(queued);
    if (ok && learnNow)
        Learn(original);

    // No manual cleanup here: when a session runs synchronously, the edits
    // above commit before RequestEditSession returns, which fires our own
    // OnEndEdit re-entrantly (still inside this call). That nested call
    // already re-derives _currentWord/_currentWordRange/the overlay for the
    // caret's new position via RefreshSuggestions. Repeating that cleanup
    // here would crash: _currentWordRange is already null, released by the
    // nested call. When it runs asynchronously, the same OnEndEdit simply
    // happens a moment later instead.
    return ok;
}

bool TextService::RevertLastCorrection()
{
    if (!_lastCorrection.active || _focusedContext == nullptr)
        return false;

    std::wstring original = _lastCorrection.original;
    std::wstring written = _lastCorrection.replacement;
    // What is taken back, for the diagnostics file.
    const wchar_t *kind = _lastCorrection.event;
    auto steps = std::make_shared<StepwiseReplace>();
    steps->pic = HoldRef(_focusedContext);
    steps->text = original;
    // What we wrote, found by its text right before the caret: with the
    // key's character typed after it, or without it, if the app hasn't
    // reported that key yet.
    steps->before = [written](TfEditCookie ec, StepwiseReplace &st)
    {
        ITfRange *range = RangeBeforeCaret(ec, st.pic.get(), written);
        if (range == nullptr && written.size() > 1)
            range = RangeBeforeCaret(ec, st.pic.get(), written.substr(0, written.size() - 1));
        if (range != nullptr)
            st.range = TakeRef(range);
    };
    steps->done = [](TfEditCookie ec, StepwiseReplace &st, bool ok)
    {
        if (ok)
            PlaceCaretAfter(ec, st.pic.get(), st.range.get());
    };

    Logging::Debug(L"Autocorrect reverted -> [" + Logging::Text(original) + L"]");

    // Set before the steps run: when they run synchronously, the refresh
    // they trigger already needs to know (see FollowKeptWord, which also
    // places _undone then).
    _keptWord.active = true;
    _keptWord.word = original;
    _keptWord.learn = _lastCorrection.learnIfKept;
    // Without the space or mark after the word.
    std::wstring_view result(written);
    if (!result.empty() && !std::iswalpha(result.back()))
        result.remove_suffix(1);
    _undone = {};
    _undone.active = true;
    _undone.typed = original;
    _undone.correction = std::wstring(result);

    bool queued = RunSteps(steps);
    bool ok = steps->Succeeded(queued);
    if (!ok)
    {
        _keptWord = {};
        _undone = {};
    }
    else
        Note(L"undo", kind, { original, result });

    // Ownership cleanup (_lastCorrection.active) is the caller's job
    // (OnKeyDown calls ClearPendingCorrection() right after this) - this
    // method's only job is performing the revert itself.
    return ok;
}

HRESULT TextService::RequestWriteSession(ITfContext *pic, ITfEditSession *session, [[maybe_unused]] const wchar_t *what, bool *queued)
{
    // Synchronous first, so the edit lands before the keystroke handler
    // returns. Some hosts refuse a synchronous write
    // lock while they're dispatching a key event - TSF reports that as
    // TF_E_SYNCHRONOUS in the session result, not as a failed call, and the
    // session simply never runs. OpenLess hit this with Word; Chrome does
    // not - it grants the synchronous lock. Defensive fallback: re-request as TF_ES_ASYNCDONTCARE, which lets the host run
    // it as soon as it releases its lock, right after the current
    // keystroke. Together with OnKeyDown only eating a key whose edit was
    // accepted, a refused edit can no longer swallow a keystroke.
    HRESULT sessionHr = E_FAIL;
    HRESULT hr = pic->RequestEditSession(_clientId, session, TF_ES_SYNC | TF_ES_READWRITE, &sessionHr);
    [[maybe_unused]] HRESULT syncHr = sessionHr;
    if (SUCCEEDED(hr) && FAILED(sessionHr))
    {
        if (queued != nullptr)
            *queued = true;
        hr = pic->RequestEditSession(_clientId, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &sessionHr);
    }

    HRESULT result = FAILED(hr) ? hr : sessionHr;
    if (syncHr != S_OK)
    {
        LogInProcess(std::wstring(L"write session (") + what + L"): sync=" + HrToString(syncHr) +
            L" final=" + HrToString(result));
    }
    return result;
}

void TextService::ClearPendingCorrection()
{
    _lastCorrection.active = false;
    _lastCorrection.original.clear();
    _lastCorrection.replacement.clear();
    _lastCorrection.typedKey = 0;
    _lastCorrection.learnIfKept = false;
}

STDMETHODIMP TextService::OnSetFocus(BOOL fForeground)
try
{
    // See ActivateEx: losing foreground means another (keyboard) text
    // service now owns the keys, and we stay out of its way.
    LogInProcess(fForeground ? L"became the foreground key sink" : L"lost the foreground key sink");
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP TextService::OnTestKeyDown(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;

    Brake::Timer timer(L"key test");
    if (pic != _focusedContext || Brake::Engaged() || !KeysAreOurs())
        return S_OK;

    // A host that calls OnKeyDown only for keys eaten here (see
    // _keyDownOnlyWhenTestEats). A second test of the same message (a
    // peek before the message is removed) isn't a new key. Only Mozilla
    // windows: anywhere else a claimed key would lose its character. (Asked
    // again until it's one: a view may have no window yet on focus.)
    if (!_mozillaHost)
        _mozillaHost = IsMozillaContext(pic);
    if (_mozillaHost && !_keyDownOnlyWhenTestEats)
    {
        bool sameMessage = wParam == _testedVk && lParam == _testedLParam;
        if (_testAwaitingKeyDown && !sameMessage && ++_testsWithoutKeyDown >= 2)
        {
            _keyDownOnlyWhenTestEats = true;
            LogInProcess(L"OnKeyDown comes only for keys OnTestKeyDown eats: claiming every key");
        }
        _testAwaitingKeyDown = true;
        _testedVk = wParam;
        _testedLParam = lParam;
    }
    if (_keyDownOnlyWhenTestEats && _mozillaHost)
    {
        // OnKeyDown decides; a key it doesn't eat goes to the app.
        *pfEaten = TRUE;
        return S_OK;
    }

    if (wParam == VK_BACK)
    {
        *pfEaten = _lastCorrection.active ? TRUE : FALSE;
        return S_OK;
    }

    // The keep key (Esc) closes the popup, the right-word key takes the
    // right word - only while the bar shows; otherwise they're the app's.
    // (A key tapped on its own, Ctrl or Shift, is never eaten: see
    // TapReleased.)
    LanguageState::BarKeys keys = LanguageState::ReadBarKeys();
    if (IsKeyNow(keys.keep, wParam))
    {
        *pfEaten = _caretOverlay.IsVisible() ? TRUE : FALSE;
        return S_OK;
    }
    if (IsKeyNow(keys.takeRight, wParam))
    {
        *pfEaten = _caretOverlay.IsVisible() && !_rightSuggestion.empty() ? TRUE : FALSE;
        return S_OK;
    }

    // Space and marks stay the app's keys, whatever they correct: see
    // ApplyKeyAtCaret.
    return S_OK;
}
catch (...)
{
    if (pfEaten != nullptr)
        *pfEaten = FALSE; // the key goes to the app as if we weren't there
    return S_OK;
}

bool TextService::SpaceBeforePunctuation(WPARAM vk) const
{
    return _lastCorrection.active && !_lastCorrection.replacement.empty() &&
        _lastCorrection.replacement.back() == L' ' &&
        SuggestionEngine::ReplacesSpaceAfterCorrection(CorrectingPunctuationFor(vk));
}

STDMETHODIMP TextService::OnKeyDown(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;

    Brake::Timer timer(L"key");
    // The key its test announced arrived (_keyDownOnlyWhenTestEats).
    _testAwaitingKeyDown = false;
    _testsWithoutKeyDown = 0;
    // Stepped aside in this app (Brake): every key is the app's alone.
    if (pic != _focusedContext || Brake::Engaged())
    {
        if (Brake::Engaged())
            _caretOverlay.Hide();
        return S_OK;
    }
    if (!KeysAreOurs())
    {
        _tap = {};
        return S_OK;
    }

    NoteKeyForTap(wParam);

    // Shift, Ctrl and the like on their own aren't a key here: "the " +
    // Shift+"?" is still right after the correction, Ctrl+Z still right
    // after the learned word.
    if (IsModifierKey(wParam))
        return S_OK;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool alt = GetKeyState(VK_MENU) < 0;

    // Ctrl+Z right after a key taught a word: the app undoes its edit, and
    // the word is taken back too.
    if (wParam == 'Z' && ctrl && !shift && !alt && !_justLearned.empty())
        Unlearn(_justLearned);
    _justLearned.clear();
    // Ctrl+V (Ctrl+Shift+V: as plain text) or Shift+Insert: what comes in
    // wasn't typed (see RefreshSuggestions).
    _pasting = (wParam == 'V' && ctrl && !alt) || (wParam == VK_INSERT && shift && !ctrl && !alt);
    // Keys that type part of a word, for ArrivedUntyped; a space, a mark,
    // Enter or Backspace end the word they'd show up in.
    int kind = CharacterKind(wParam, ctrl, alt);
    // And whether a layout refresh may open the bar: a key that types says so,
    // one that doesn't (arrows, Home, shortcuts) ends it, like a click.
    _typing = kind != 0;
    if (kind != 0)
        _clickedSinceKey = false;
    if (kind > 0)
        ++_wordKeysPending;
    else if (kind < 0)
        _wordKeysPending = 0;
    // Letters in a row, as typed before this key (for Space and the marks).
    // Only what a word at the caret is made of (FindWordStart: letters and
    // digits); anything else starts again from 0, and so does a key whose
    // character isn't certain (Shift on a digit, AltGr) - too few only
    // means no check. A dead key types nothing yet (^ then e is one
    // letter): it changes nothing.
    int lettersBefore = _lettersInARow;
    UINT mapped = wParam == VK_PACKET ? 0 : MapVirtualKeyExW(static_cast<UINT>(wParam), MAPVK_VK_TO_CHAR, GetKeyboardLayout(0));
    bool deadKey = (mapped & 0x80000000) != 0;
    wchar_t typedChar = static_cast<wchar_t>(mapped & 0xFFFF);
    bool letter = !ctrl && !alt && IsCharAlphaNumericW(typedChar) && !(shift && std::iswdigit(typedChar));
    // A character sent as text (VK_PACKET: remote tools like RustDesk,
    // on-screen keyboards) has no key to look at, but its scan code byte is
    // the character's low byte - exact for everything up to U+00FF, letters
    // with umlauts included. (A rarer character may alias to a letter: then
    // it counts one too many, and the worst is a correction left out.)
    if (wParam == VK_PACKET)
    {
        wchar_t lowByte = static_cast<wchar_t>((lParam >> 16) & 0xFF);
        letter = !ctrl && !alt && IsCharAlphaNumericW(lowByte);
    }
    if (letter)
        ++_lettersInARow;
    else if (!deadKey)
        _lettersInARow = 0;

    // The keep key (Esc): the popup goes, and the word stays as typed.
    LanguageState::BarKeys keys = LanguageState::ReadBarKeys();
    if (IsKeyNow(keys.keep, wParam) && (!_currentWord.empty() || _caretOverlay.IsVisible()))
    {
        if (KeepTypedWord())
        {
            _pendingEatenVk = wParam;
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    // The right-word key, when it isn't a tap (Tab, F2, Ctrl+Enter): the
    // right word, while the bar shows one.
    if (IsKeyNow(keys.takeRight, wParam) && _caretOverlay.IsVisible() && !_rightSuggestion.empty())
    {
        if (ApplyKeyAtCaret(KeyAction::TakeRight, L' ', lettersBefore))
        {
            _pendingEatenVk = wParam;
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    // Only eat a key whose edit actually ran (or is queued to run right
    // after this keystroke) - if the host refuses the edit, the key passes
    // through as normal typing instead of silently vanishing.
    if (wParam == VK_BACK && _lastCorrection.active)
    {
        bool reverted = RevertLastCorrection();
        ClearPendingCorrection();
        if (reverted)
        {
            _pendingEatenVk = wParam;
            *pfEaten = TRUE;
        }
        return S_OK;
    }

    // Punctuation right after a correction Space applied takes the place
    // of that space ("the " + "," -> "the,"), as on a phone - so nobody has
    // to press Backspace first, which would undo the correction.
    if (SpaceBeforePunctuation(wParam))
    {
        bool eatKey = false;
        if (PunctuationAfterCorrection(CorrectingPunctuationFor(wParam), eatKey))
        {
            if (eatKey)
            {
                _pendingEatenVk = wParam;
                *pfEaten = TRUE;
            }
            return S_OK;
        }
    }

    // Any other key locks in the last autocorrection - only an immediate
    // Backspace can undo it.
    ClearPendingCorrection();

    // Enter is the app's - a line break, or sending the form - and the
    // popup goes, whatever comes next (the next page may report no text
    // change at all). It doesn't correct: an edit right in front of it lost
    // the word in a ProseMirror editor.
    if (wParam == VK_RETURN)
    {
        _caretOverlay.Hide();
        return S_OK;
    }

    // What these keys do is decided again inside the edit session, from the
    // text as it is then (ApplyKeyAtCaret) - the state from the last
    // refresh only says whether there's anything to do.
    bool eatKey = false;
    if (wParam == VK_SPACE && !_currentWord.empty() && _middleIsAutocorrect)
        // live autocorrect/capitalization only - plain completions are click-only
        eatKey = ApplyKeyAtCaret(KeyAction::Space, L' ', lettersBefore);
    else if (PunctuationApplies(wParam))
        // ". , ! ? ; :" and the like right after a word apply the correction
        // as Space does, and go in after it ("teh," -> "the,").
        eatKey = ApplyKeyAtCaret(KeyAction::Punctuation, CorrectingPunctuationFor(wParam), lettersBefore);
    if (eatKey)
    {
        _pendingEatenVk = wParam;
        *pfEaten = TRUE;
    }
    // Otherwise the key passes through, and the app types its character.
    return S_OK;
}
catch (...)
{
    if (pfEaten != nullptr)
        *pfEaten = FALSE; // the key goes to the app as if we weren't there
    return S_OK;
}

void TextService::NoteKeyForTap(WPARAM vk)
{
    UINT tapKey = TapKeyOf(vk);
    if (tapKey == 0 || (_tap.down && _tap.vk != tapKey))
    {
        _tap = {}; // Ctrl+C, the Alt of AltGr, Ctrl then Shift: no tap
        return;
    }
    // Only the first: a held key repeats.
    if (!_tap.down)
    {
        _tap.down = true;
        _tap.vk = tapKey;
        _tap.since = GetTickCount64();
    }
}

void TextService::TapReleased(ITfContext *pic, WPARAM vk)
{
    UINT tapKey = TapKeyOf(vk);
    if (pic != _focusedContext || tapKey == 0 || !_tap.down || _tap.vk != tapKey || Brake::Engaged())
        return;
    // No other modifier held: Ctrl alone, Shift alone.
    bool othersUp = (tapKey == VK_CONTROL || GetKeyState(VK_CONTROL) >= 0) &&
        (tapKey == VK_SHIFT || GetKeyState(VK_SHIFT) >= 0) && GetKeyState(VK_MENU) >= 0;
    bool tapped = GetTickCount64() - _tap.since <= kTapMaxMs && othersUp;
    _tap = {};
    if (!tapped || !KeysAreOurs())
        return;
    // The key stays the app's either way: a modifier it never sees released
    // would stick.
    LanguageState::BarKeys keys = LanguageState::ReadBarKeys();
    Shortcuts::Key tap{ tapKey, 0 };
    if (keys.takeRight == tap && _caretOverlay.IsVisible() && !_rightSuggestion.empty())
        ApplyKeyAtCaret(KeyAction::TakeRight, L' ', _lettersInARow);
    else if (keys.keep == tap && (!_currentWord.empty() || _caretOverlay.IsVisible()))
        KeepTypedWord();
}

bool TextService::KeysAreOurs() const
{
    return _inProseField && LanguageState::IsActive();
}

bool TextService::KeepTypedWord()
{
    bool shown = _caretOverlay.IsVisible();
    if (!_currentWord.empty())
        Note(L"esc", _middleIsAutocorrect ? L"active" : L"passive", { _currentWord, _middleSuggestion });
    DismissCurrentWord();
    return shown;
}

STDMETHODIMP TextService::OnTestKeyUp(ITfContext *pic, WPARAM wParam, LPARAM /*lParam*/, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = (wParam != 0 && wParam == _pendingEatenVk) ? TRUE : FALSE;
    // Here too: a key nobody eats may not reach OnKeyUp. Only the first call
    // finds the tap.
    TapReleased(pic, wParam);
    return S_OK;
}
catch (...)
{
    if (pfEaten != nullptr)
        *pfEaten = FALSE; // the key goes to the app as if we weren't there
    return S_OK;
}

STDMETHODIMP TextService::OnKeyUp(ITfContext *pic, WPARAM wParam, LPARAM /*lParam*/, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;
    TapReleased(pic, wParam);
    if (wParam != 0 && wParam == _pendingEatenVk)
    {
        *pfEaten = TRUE;
        _pendingEatenVk = 0;
    }
    return S_OK;
}
catch (...)
{
    if (pfEaten != nullptr)
        *pfEaten = FALSE; // the key goes to the app as if we weren't there
    return S_OK;
}

STDMETHODIMP TextService::OnPreservedKey(ITfContext * /*pic*/, REFGUID /*rguid*/, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;
    return S_OK;
}
catch (...)
{
    if (pfEaten != nullptr)
        *pfEaten = FALSE; // the key goes to the app as if we weren't there
    return S_OK;
}

void TextService::WatchHostWindow(HWND hwnd)
{
    if (hwnd == nullptr || hwnd == _watchedHwnd)
        return;

    UnwatchHostWindow();
    _haveLastKnownHostRect = false;

    DWORD hwndThreadId = GetWindowThreadProcessId(hwnd, nullptr);
    WatchMouse(hwndThreadId);
    if (hwndThreadId == GetCurrentThreadId())
    {
        if (SetWindowSubclass(hwnd, HostWindowSubclassProc, reinterpret_cast<UINT_PTR>(this),
            reinterpret_cast<DWORD_PTR>(this)))
        {
            _watchedHwnd = hwnd;
            _usingSubclass = true;
        }
        return;
    }

    // The window belongs to a different thread than the one TSF called us
    // on, even though it's the same process (observed with modern Notepad).
    // SetWindowSubclass silently fails cross-thread since it's really just
    // rewriting the window procedure pointer, which only the owning thread
    // may do. A WH_CALLWNDPROC hook targeted at that specific thread is the
    // legal cross-thread (same-process) alternative.
    {
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_hookedByThread[hwndThreadId] = this;
    }
    HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROC, WindowPosHookProc, g_hInst, hwndThreadId);
    if (hook != nullptr)
    {
        _windowPosHook = hook;
        _watchedHwnd = hwnd;
        _usingSubclass = false;
        _hookedThreadId = hwndThreadId;
    }
    else
    {
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_hookedByThread.erase(hwndThreadId);
    }
}

void TextService::WatchMouse(DWORD threadId)
{
    {
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_mouseHookedByThread[threadId] = this;
    }
    _mouseHook = SetWindowsHookExW(WH_MOUSE, MouseHookProc, g_hInst, threadId);
    _mouseHookThreadId = threadId;
    if (_mouseHook == nullptr)
    {
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_mouseHookedByThread.erase(threadId);
    }
}

LRESULT CALLBACK TextService::MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam)
try
{
    if (nCode == HC_ACTION)
    {
        switch (wParam)
        {
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN:
        case WM_NCLBUTTONDOWN: case WM_NCRBUTTONDOWN: case WM_NCMBUTTONDOWN:
        {
            const MOUSEHOOKSTRUCT *mouse = reinterpret_cast<const MOUSEHOOKSTRUCT *>(lParam);
            std::lock_guard<std::mutex> lock(g_hookMapMutex);
            auto it = g_mouseHookedByThread.find(GetCurrentThreadId());
            if (it != g_mouseHookedByThread.end() && !it->second->_caretOverlay.IsThisWindow(mouse->hwnd))
            {
                it->second->_typing = false;
                it->second->_clickedSinceKey = true;
                it->second->_lettersInARow = 0;
                it->second->_caretOverlay.HideFromAnyThread();
            }
            break;
        }
        default:
            break;
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
catch (...)
{
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void TextService::UnwatchHostWindow()
{
    // First: the window can be gone already, with the hook still there.
    if (_mouseHook != nullptr)
    {
        UnhookWindowsHookEx(_mouseHook);
        _mouseHook = nullptr;
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_mouseHookedByThread.erase(_mouseHookThreadId);
    }

    if (_watchedHwnd == nullptr)
        return;

    if (_usingSubclass)
    {
        RemoveWindowSubclass(_watchedHwnd, HostWindowSubclassProc, reinterpret_cast<UINT_PTR>(this));
    }
    else if (_windowPosHook != nullptr)
    {
        UnhookWindowsHookEx(_windowPosHook);
        std::lock_guard<std::mutex> lock(g_hookMapMutex);
        g_hookedByThread.erase(_hookedThreadId);
        _windowPosHook = nullptr;
    }
    _watchedHwnd = nullptr;
}

bool TextService::IsRealMoveOrResize(HWND hwnd)
{
    // WM_WINDOWPOSCHANGED fires for far more than an actual move/resize -
    // z-order and activation changes trigger it too, and Windows doesn't
    // reliably mark those with SWP_NOMOVE/SWP_NOSIZE (it still fired on
    // every keystroke with that filter in place). Our own candidate
    // popup is WS_EX_TOPMOST, so every time it shows/repositions itself,
    // Windows recalculating the topmost stack can bounce a spurious
    // WM_WINDOWPOSCHANGED back onto the host window even though the host
    // never actually moved - triggering RequestOverlayRefresh, which shows
    // the popup again, which can trigger another one. This real feedback
    // loop fired on nearly every keystroke and occasionally raced with
    // Space's autocorrect-accept path, silently dropping the keystroke.
    // Comparing actual coordinates against the last
    // known rect is what actually filters the spurious ones out.
    RECT current{};
    if (!GetWindowRect(hwnd, &current))
        return false;

    bool changed = !_haveLastKnownHostRect ||
        current.left != _lastKnownHostRect.left ||
        current.top != _lastKnownHostRect.top ||
        current.right != _lastKnownHostRect.right ||
        current.bottom != _lastKnownHostRect.bottom;

    _lastKnownHostRect = current;
    _haveLastKnownHostRect = true;
    return changed;
}

LRESULT CALLBACK TextService::HostWindowSubclassProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
try
{
    TextService *self = reinterpret_cast<TextService *>(dwRefData);

    if (msg == WM_WINDOWPOSCHANGED && self != nullptr)
    {
        if (self->IsRealMoveOrResize(hwnd))
            self->RequestOverlayRefresh();
    }
    else if (msg == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE && self != nullptr)
    {
        self->_caretOverlay.HideFromAnyThread();
    }
    else if (msg == WM_NCDESTROY)
    {
        RemoveWindowSubclass(hwnd, HostWindowSubclassProc, uIdSubclass);
        if (self != nullptr && self->_watchedHwnd == hwnd)
            self->_watchedHwnd = nullptr;
    }

    return DefSubclassProc(hwnd, msg, wParam, lParam);
}
catch (...)
{
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK TextService::WindowPosHookProc(int nCode, WPARAM wParam, LPARAM lParam)
try
{
    if (nCode == HC_ACTION)
    {
        const CWPSTRUCT *cwp = reinterpret_cast<const CWPSTRUCT *>(lParam);
        bool deactivated = cwp->message == WM_ACTIVATE && LOWORD(cwp->wParam) == WA_INACTIVE;
        if (cwp->message == WM_WINDOWPOSCHANGED || deactivated)
        {
            TextService *self = nullptr;
            {
                std::lock_guard<std::mutex> lock(g_hookMapMutex);
                auto it = g_hookedByThread.find(GetCurrentThreadId());
                if (it != g_hookedByThread.end())
                    self = it->second;
            }
            if (self != nullptr && cwp->hwnd == self->_watchedHwnd)
            {
                if (deactivated)
                    self->_caretOverlay.HideFromAnyThread();
                else if (self->IsRealMoveOrResize(cwp->hwnd))
                    self->RequestOverlayRefresh();
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}
catch (...)
{
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void TextService::LogCurrentTextContext(ITfContext *pic, TfEditCookie ec)
{
    if (pic == nullptr)
        return;

    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
        return;

    ITfRange *beforeRange = nullptr;
    ITfRange *afterRange = nullptr;
    sel.range->Clone(&beforeRange);
    sel.range->Clone(&afterRange);

    if (beforeRange != nullptr && afterRange != nullptr)
    {
        beforeRange->Collapse(ec, TF_ANCHOR_START);
        afterRange->Collapse(ec, TF_ANCHOR_END);

        LONG shifted = 0;
        beforeRange->ShiftStart(ec, -kContextWindow, &shifted, nullptr);
        afterRange->ShiftEnd(ec, kContextWindow, &shifted, nullptr);

        wchar_t beforeBuf[kContextWindow + 1] = {};
        wchar_t afterBuf[kContextWindow + 1] = {};
        ULONG beforeLen = 0;
        ULONG afterLen = 0;
        beforeRange->GetText(ec, 0, beforeBuf, kContextWindow, &beforeLen);
        afterRange->GetText(ec, 0, afterBuf, kContextWindow, &afterLen);
        beforeBuf[beforeLen] = L'\0';
        afterBuf[afterLen] = L'\0';

        ULONG wordStart = static_cast<ULONG>(FindWordStart(std::wstring_view(beforeBuf, beforeLen)));
        std::wstring currentWord(beforeBuf + wordStart, beforeLen - wordStart);

        Logging::Debug(L"context: before=[" + Logging::Text(beforeBuf) + L"] after=[" +
            Logging::Text(afterBuf) + L"] word=[" + Logging::Text(currentWord) + L"]");
    }

    if (beforeRange != nullptr)
        beforeRange->Release();
    if (afterRange != nullptr)
        afterRange->Release();
    sel.range->Release();
}
