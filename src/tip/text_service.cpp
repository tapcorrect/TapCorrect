#include "text_service.h"
#include "typed_keys.h"
#include "late_changes.h"
#include "dllmain.h"
#include "edit_session.h"
#include "guids.h"
#include "char_classes.h"
#include "brake.h"
#include "../common/app_exclusions.h"
#include "../common/background_writer.h"
#include "../common/logging.h"
#include "../common/language_state.h"
#include "../common/highlight_colors.h"
#include "../common/module_version.h"
#include "../common/learned_words_file.h"
#include "../common/diagnostics.h"
#include "../common/process_security.h"
#include "../common/product.h"

#include <InputScope.h>
#include <utility>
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

    // LanguageState::ExclusionsVersion when the emergency brake engaged.
    std::atomic<long> g_versionAtPause{ 0 };

    // The tray says it on screen: otherwise the bar is just gone. Posted, so
    // nothing here waits for the tray.
    void TellTrayOfPause(int minutes)
    {
        g_versionAtPause = LanguageState::ExclusionsVersion();
        static const UINT message = RegisterWindowMessageW(Product::kPauseMessage);
        HWND tray = FindWindowW(Product::kTrayWindowClass, nullptr);
        if (message != 0 && tray != nullptr)
            PostMessageW(tray, message, static_cast<WPARAM>(minutes), 0);
    }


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
                wchar_t key = usable ? static_cast<wchar_t>(std::towlower(static_cast<wchar_t>(ch & 0xFFFF))) : L' ';
                // For a key named after a Latin letter it says that letter,
                // whatever the key writes: Cyrillic, or the Turkish i
                // without a dot. ToUnicodeEx knows; 4 keeps it off the
                // keyboard state too.
                constexpr UINT kLeaveKeyboardState = 4;
                const BYTE noKeys[256] = {};
                wchar_t written[8] = {};
                if (usable && ToUnicodeEx(vk, scanCode, noKeys, written, 8, kLeaveKeyboardState, layout) == 1 &&
                    written[0] >= 0x0100 && CharClasses::IsLetter(written[0]))
                {
                    key = written[0];
                }
                keys += key;
            }
            return keys;
        };
        KeyboardLayout keyboard(row(0x10, 0x1B), row(0x1E, 0x28), row(0x2C, 0x35));
        // The low word is the input language, the high word the keyboard.
        auto isSwiss = [](WORD language)
        {
            return language == MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN_SWISS) ||
                language == MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN_LIECHTENSTEIN);
        };
        ULONG_PTR handle = reinterpret_cast<ULONG_PTR>(layout);
        keyboard.SetWritesSharpS(!isSwiss(LOWORD(handle)) && !isSwiss(HIWORD(handle)));
        return keyboard;
    }

    // Owns a COM reference for as long as an edit session's callback might
    // still run. A write session can complete asynchronously (see
    // RequestWriteSession), after the members it was built from - the
    // focused context, _currentWordRange - have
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

    // The same text, a no-break space (0x00A0) counting as a space: that's
    // what a web page's editor makes of one at the end of a line. The
    // invisible characters an editor puts into an empty line don't count.
    bool SameText(const std::wstring &a, const std::wstring &b)
    {
        auto visible = [](const std::wstring &text)
        {
            std::wstring out;
            for (wchar_t c : text)
            {
                if (c != 0xFEFF && c != 0x200B)
                    out += c == 0x00A0 ? L' ' : c;
            }
            return out;
        };
        return visible(a) == visible(b);
    }

    // The range of the text right before the caret, if that text is exactly
    // text (SameText); otherwise null (a selection, or something else there). The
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
                read == text.size() && SameText(there, text);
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

// What the typing logic asks of Windows: the tray's shared memory, the
// files in the data folder, the diagnostics file.
struct TextService::Host : TypingHost
{
    explicit Host(TextService &service) : _service(service) {}

    LanguageChoice ReadLanguageChoice() override
    {
        LanguageChoice choice;
        choice.chosen = LanguageState::Read();
        choice.languages = LanguageState::ReadLanguages();
        choice.autoDetect = LanguageState::IsAutoDetectOn();
        choice.sentenceStarts = LanguageState::IsSentenceStartsOn();
        choice.hinglish = LanguageState::IsHinglishOn();
        choice.spelling = LanguageState::ReadSpelling();
        return choice;
    }
    long LearnedWordsVersion() override { return LanguageState::LearnedWordsVersion(); }
    bool ShortcutsOn() override { return LanguageState::IsShortcutsOn(); }

    std::wstring DictionaryFolder() override { return GetModuleDirectory() + L"dictionaries\\"; }
    std::string ReadLearnedWords() override { return LearnedWordsFile::Read(); }
    std::string ReadShortcuts() override
    {
        // Not in an app with more rights than the user's (run as
        // administrator, system integrity): any program running as the
        // user can change that file, and its text would then be written
        // into such an app. There only the shipped shortcuts apply.
        return ProcessSecurity::MayWriteUserFiles() ? LearnedWordsFile::ReadShortcuts() : std::string();
    }
    // The files on another thread: their lock may wait (BackgroundWriter).
    void SaveLearnedLines(std::string lines) override
    {
        BackgroundWriter::Queue([lines = std::move(lines)]()
        {
            if (!LearnedWordsFile::AppendLine(lines))
                Logging::Debug(L"learned word not saved to the file");
        });
    }
    void SaveTakeBack(std::wstring word) override
    {
        BackgroundWriter::Queue([word = std::move(word)]()
        {
            if (!LearnedWordsFile::TakeBack(word))
                Logging::Debug(L"take-back not saved to the file");
        });
    }

    // Every word is masked unless it's a plain word (Diagnostics::Masked) -
    // never a password; detail is written as it is (a rule's name, never
    // typed text).
    void Record(const wchar_t *language, const wchar_t *event, std::wstring_view how,
        std::span<const std::wstring_view> words, std::wstring_view detail) override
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
        Diagnostics::Record(language, event, std::span<const std::wstring_view>(fields));
    }
    void Debug([[maybe_unused]] const std::wstring &message) override { Logging::Debug(message); }
    std::wstring Text(std::wstring_view text) override { return Logging::Text(text); }
    // Once per app, about 0.1 s: not a slow key.
    void LoadingWordLists() override { Brake::ExcuseCurrent(); }

    TextService &_service;
};

TextService::TextService(const ModuleContract::Host *host)
    : _loader(host)
    , _refCount(1)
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
    , _host(std::make_unique<Host>(*this))
    , _session(*_host)
{
    _caretOverlay.SetClickHandler([this](int index)
    {
        // With no word behind it any more, a click at least closes the bar.
        if (!AcceptCandidate(index) && !_session.CurrentBar().Shown())
            _caretOverlay.Hide();
    });
}

void TextService::DismissCurrentWord()
{
    _session.DismissCurrentWord();
    _typing = false;
    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _caretOverlay.Hide();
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
        delete this;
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
    _session.Inactive();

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
    Brake::OnPause(TellTrayOfPause);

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

bool TextService::IsQuiet() const
{
    // The end of what was typed, also where no bar shows for it.
    bool inWord = !_typedTail.empty() && !_clickedSinceKey && CharClasses::IsLetterOrDigit(_typedTail.back());
    return !inWord && !Brake::InCall() && !CallbackEditSession::AnyOnThisThread() && !_caretOverlay.IsVisible() &&
        !_session.CurrentBar().Shown() && !_session.LastCorrection().active && _lateKeys.empty() && !OwnEditWindowOpen() &&
        !_keyFollows && _pendingEatenVk == 0 && !_tap.down;
}

void TextService::NoticeOtherVersion()
{
    static const long own = ModuleVersion::Number(ModuleVersion::Own());
    long installed = LanguageState::TextServiceNumber();
    if (installed != 0 && installed != own && _loader != nullptr && _threadMgr != nullptr)
        _loader->otherVersion(_loader->context, installed);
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

// Whether this window, or the top-level window it sits in, is one of Gecko's
// own (MozillaWindowClass, MozillaDialogClass and the like).
static bool IsMozillaWindow(HWND hwnd)
{
    for (HWND window : { hwnd, GetAncestor(hwnd, GA_ROOT) })
    {
        wchar_t className[64] = {};
        if (window != nullptr && GetClassNameW(window, className, 64) > 0 && wcsncmp(className, L"Mozilla", 7) == 0)
            return true;
    }
    return false;
}

// A field of Firefox, Thunderbird or another Gecko program (see
// _keyDownOnlyWhenTestEats). Known by its window, never by the program: a
// file dialog runs in the program too, and its fields are ordinary Windows
// controls that would lose every claimed key. A view that has no window yet
// has the one with the thread's focus.
static bool IsMozillaContext(ITfContext *context)
{
    HWND hwnd = nullptr;
    ITfContextView *view = nullptr;
    if (context != nullptr && SUCCEEDED(context->GetActiveView(&view)) && view != nullptr)
    {
        if (FAILED(view->GetWnd(&hwnd)))
            hwnd = nullptr;
        view->Release();
    }
    if (hwnd == nullptr)
        hwnd = GetFocus();
    return hwnd != nullptr && IsMozillaWindow(hwnd);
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

void TextService::ForgetTyping()
{
    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _session.FocusChanged();
    _typedTail.clear();
    _unreported.Forget();
    _pace = AppLag::Pace();
    _seenBefore.clear();
    _lateKeys.clear();
    _typedTailBeforeKey.clear();
    _typing = false;
}

bool TextService::SteppedAside()
{
    if (Brake::Engaged())
    {
        // Restarting the tray or switching it on again is what a user tries
        // when the bar is gone: it ends the pause.
        long version = LanguageState::ExclusionsVersion();
        if (version != 0 && version != g_versionAtPause)
            Brake::Release();
        _steppedAside = true;
    }
    if (Brake::Engaged())
    {
        _caretOverlay.Hide();
        return true;
    }
    if (_steppedAside)
    {
        // Keys and text went by unseen meanwhile: a Backspace now must not
        // take back a correction from before.
        _steppedAside = false;
        ForgetTyping();
        ClearPendingCorrection();
        _tap = {};
        _ownEditStates.clear();
        _testAwaitingKeyDown = false;
        _testsWithoutKeyDown = 0;
        LogInProcess(L"brake: back after the pause");
    }
    return false;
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
    ForgetTyping();

    SetFocusedContext(context);
    if (context != nullptr)
        NoticeOtherVersion();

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
    NoticeOtherVersion();
    // Stepped aside in this app (Brake): nothing shown, nothing read.
    if (SteppedAside())
        return S_OK;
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
        // A browser reports selection changes of its own after our
        // stepwise edits (Edge), and a word just restored would be dropped
        // on those, unlearned (TypingSession::SelectionOnly). While the
        // browser replays our steps, it also selects each character it
        // deletes: a selection that isn't a caret is part of that replay
        // too.
        std::wstring atCaret;
        bool collapsed = false;
        bool echo = false;
        bool stillThere = false;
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
                    // Browsers report the caret behind each typed letter
                    // once more, on its own: it is where the bar was made
                    // for, so the bar stays.
                    stillThere = _typing && !_clickedSinceKey && !atCaret.empty() && at.before == _seenBefore;
                }
                if (at.wordRange != nullptr)
                    at.wordRange->Release();
                sel.range->Release();
            }
        }
        if (!stillThere)
        {
            if (_currentWordRange != nullptr)
            {
                _currentWordRange->Release();
                _currentWordRange = nullptr;
            }
            _session.ClearBar();
            _caretOverlay.Hide();
        }
        if (!collapsed && OwnEditWindowOpen())
            echo = true;
        Logging::Debug(L"selection only: word=[" + Logging::Text(atCaret) + L"] collapsed=" + (collapsed ? L"1" : L"0") +
            L" echo=" + (echo ? L"1" : L"0"));
        // An echo of our own steps (see _ownEditStates): nothing happened.
        if (echo)
            return S_OK;
        _session.SelectionOnly(atCaret);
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
    if (_focusedContext == nullptr || SteppedAside())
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
        _session.KeyFollows();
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
        _session.Inactive();
        return;
    }

    // Word lists on first real use, not when the text service starts: as
    // a speech-category service it's activated in every GUI thread of
    // every process, whether or not anyone types there.
    _session.EnsureDictionariesLoaded();
    _session.ReloadLearnedWordsIfChanged();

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
        if (at.before != _seenBefore)
            NoteTextReported(at.before);
        _seenBefore = at.before;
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
            {
                NoteOwnKeysShown(at.before);
                _ownEditStates.clear();
            }
        }
        if (ApplyLateKeys(at))
        {
            if (at.wordRange != nullptr)
                at.wordRange->Release();
            sel.range->Release();
            view->Release();
            return;
        }
        // The page is still reporting a word that was typed before the Space
        // or mark behind it: several letters at once here are typed, not
        // pasted, whatever the count of keys since that Space says.
        if (!_lateKeys.empty() && !at.suggestions.word.empty())
            _session.KeyFollows();
        suggestions = _session.Refresh(at);
        wordRange = at.wordRange; // released below unless kept
        at.wordRange = nullptr;
    }
    else
    {
        // A selection, or unreadable: typing starts over from the next word.
        _session.SelectionUnreadable();
    }

    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }

    if (!suggestions.word.empty() && havePosition)
    {
        _session.ShowBar(suggestions);
        const TypingSession::Bar &bar = _session.CurrentBar();
        _currentWordRange = wordRange; // ownership transferred here
        wordRange = nullptr;

        // The bar's state (TypingSession::Bar) is
        // always computed and kept live regardless of this setting -
        // Space and Backspace still work exactly as if the bar were
        // visible. Only the actual drawing is conditional: some users want
        // the correction/completion behavior without a bar popping up
        // over their cursor on every keystroke.
        if (LanguageState::IsPopupVisible() && !_clickedSinceKey)
        {
            const LanguageState::BarStyle style = LanguageState::ReadBarStyle();
            _caretOverlay.SetAppearance(HighlightColors::Resolve(style.colors), style.compact, style.opacity, style.highlightMargin);
            _caretOverlay.SetCandidates(L"\"" + bar.word + L"\"", bar.middle, bar.right, bar.middleActive, bar.RightToLeft());
            _caretOverlay.ShowAt(rect);
        }
        else
        {
            _caretOverlay.Hide();
        }
    }
    else
    {
        _session.ClearBar();
        // Browsers can't say where the caret is until they have laid out
        // the letter just typed; the layout change a moment later moves the
        // bar (RequestOverlayRefresh).
        if (!suggestions.word.empty() && _typing)
            _caretOverlay.HideSoon();
        else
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
    bool reachesStart = shifted > -kContextWindow;

    wchar_t beforeBuf[kContextWindow + 1] = {};
    ULONG beforeLen = 0;
    beforeRange->GetText(ec, 0, beforeBuf, kContextWindow, &beforeLen);

    // Typos are judged against the keyboard actually in use (it can change
    // while the app runs, e.g. via Win+Space); cheap to check, only re-read
    // when it did.
    HKL keyboardLayout = GetKeyboardLayout(0);
    if (keyboardLayout != _keyboardLayout)
    {
        _keyboardLayout = keyboardLayout;
        _session.SetKeyboardLayout(ReadKeyboardLayout(keyboardLayout));
    }

    static_cast<TypingSession::WordAtCaret &>(out) = _session.Read(std::wstring(beforeBuf, beforeLen), reachesStart);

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
    // Set in Mozilla windows: the text isn't edited but typed, by this
    // service (TypeInstead), all in the first step.
    TextService *typist = nullptr;
    // What we wrote a moment ago and replace now: with typist, it may still
    // be on its way to the app, and then no range can be found for it.
    std::wstring written;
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
    // The caret after the new text; typed keys take it there themselves.
    void PlaceCaret(TfEditCookie ec) const
    {
        if (typist == nullptr)
            PlaceCaretAfter(ec, pic.get(), range.get());
    }
    // Done and right, or still to come in queued sessions.
    bool Succeeded(bool queued) const { return finished ? succeeded : queued; }

    // One step: the plan on the first, then one character deleted, or the
    // new text inserted, and done on the last.
    void Step(TfEditCookie ec)
    {
        if (!_planned)
            Plan(ec);
        if (!_failed && typist != nullptr)
        {
            _failed = !typist->TypeInstead(ec, *this, _toDelete, _toInsert);
            _toDelete = 0;
            _toInsert.clear();
        }
        else if (!_failed && _toDelete > 0)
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
        std::wstring current;
        if (typist != nullptr && !written.empty() && typist->OwnKeysOnTheirWay(ec, pic.get()))
        {
            current = written;
            range = nullptr;
        }
        else
        {
            wchar_t buf[kMaxLength + 1];
            ULONG read = 0;
            if (range == nullptr || FAILED(range->GetText(ec, 0, buf, kMaxLength + 1, &read)) || read > kMaxLength)
            {
                _failed = true;
                return;
            }
            current.assign(buf, read);
        }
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
    if (!OwnEditWindowOpen())
        return false;
    auto same = [this, &before](const std::wstring &state) { return IsOwnEditState(before, state); };
    if (_ownEditTyped && !_keySinceOwnEdit)
        return !same(_ownEditFinal);
    return std::any_of(_ownEditStates.begin(), _ownEditStates.end(), same);
}

bool TextService::IsOwnEditState(const std::wstring &before, const std::wstring &state) const
{
    if (_ownEditStatesAreEnds && before.size() == kContextWindow && state.size() < before.size())
        return SameText(before.substr(before.size() - state.size()), state);
    return SameText(before, state);
}

void TextService::NoteOwnKeysShown(const std::wstring &before)
{
    size_t keys = _ownEditKeys;
    _ownEditKeys = 0;
    if (!_ownEditTyped || keys == 0)
        return;
    // Only when the text is what they leave: a key typed meanwhile, or a
    // report long after them, says nothing about how long they took.
    if (IsOwnEditState(before, _ownEditFinal))
        _pace.OwnKeys(keys, GetTickCount64() - _ownEditTick);
}

void TextService::NoteTypedCharacter(WPARAM vk, LPARAM lParam, bool types)
{
    // A click may have moved the caret: what was typed before is elsewhere.
    if (_clickedSinceKey)
    {
        _typedTail.clear();
        _lateKeys.clear();
        _unreported.Forget();
        _pace.Forget();
    }
    _typedTailBeforeKey = _typedTail;
    _keySinceOwnEdit = true;
    if (vk == VK_BACK && types && GetKeyState(VK_CONTROL) >= 0)
    {
        if (!_typedTail.empty())
            _typedTail.pop_back();
        _lateKeys.clear();
        _pace.Forget();
        return;
    }
    BYTE state[256];
    wchar_t typed[8] = {};
    constexpr UINT kLeaveKeyboardState = 4; // a dead key stays pending for the app
    int count = types && vk != VK_PACKET && vk != VK_RETURN && GetKeyboardState(state)
        ? ToUnicodeEx(static_cast<UINT>(vk), static_cast<UINT>((lParam >> 16) & 0xFF), state, typed, 8, kLeaveKeyboardState, GetKeyboardLayout(0))
        : 0;
    // One key of an Arabic keyboard writes two letters, lam and alef.
    const bool twoLetters = count == 2 && CharClasses::IsLetter(typed[0]) && CharClasses::IsLetter(typed[1]);
    if ((count != 1 && !twoLetters) || typed[0] < 0x20)
    {
        // Not certain what it puts in, or a key that moves the caret.
        _typedTail.clear();
        _lateKeys.clear();
        _unreported.Forget();
        _pace.Forget();
        return;
    }
    constexpr size_t kTypedTailMax = 32;
    _typedTail.append(typed, static_cast<size_t>(count));
    _unreported.KeyTyped(GetTickCount64());
    _pace.KeyTyped(GetTickCount64());
    for (LateKey &late : _lateKeys)
        late.typedAfter += count;
    if (_typedTail.size() > kTypedTailMax)
        _typedTail.erase(0, _typedTail.size() - kTypedTailMax);
}

void TextService::NoteKeyWait()
{
    if (!Diagnostics::IsAvailableInThisBuild())
        return;
    // The key's own time against now: how long it sat in the app's queue.
    DWORD waited = GetTickCount() - static_cast<DWORD>(GetMessageTime());
    if (!_keyWaitLines.Worth(GetTickCount64(), waited))
        return;
    std::wstring took = std::to_wstring(waited) + L" ms";
    Diagnostics::Record(L"-", L"keywait", { std::wstring_view(took) });
}

void TextService::NoteTextReported(const std::wstring &before)
{
    int keys = 0;
    ULONGLONG now = GetTickCount64();
    // The pace only where it is asked for, and not from the states our own
    // keys leave on their way (NoteOwnKeysShown has those). Two typed
    // characters in common are enough here: a wrong guess is one time among
    // five.
    if (_mozillaHost && _ownEditStates.empty())
        _pace.Reported(now, TypedKeysMissing(before, _typedTail, 2));
    uint64_t waited = _unreported.Reported(now, keys);
    if (!Diagnostics::IsAvailableInThisBuild() || !_textWaitLines.Worth(now, waited))
        return;
    std::wstring took = std::to_wstring(waited) + L" ms";
    std::wstring typed = std::to_wstring(keys);
    Diagnostics::Record(L"-", L"textwait", { std::wstring_view(took), std::wstring_view(typed) });
}

bool TextService::CanTypeInstead()
{
    return GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_MENU) >= 0;
}

bool TextService::OwnKeysOnTheirWay(TfEditCookie ec, ITfContext *pic)
{
    if (!OwnEditWindowOpen())
        return false;
    TF_SELECTION sel{};
    ULONG fetched = 0;
    if (FAILED(pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
        return false;
    WordAtCaret at;
    bool echo = ReadWordAtCaret(ec, sel.range, at) && IsOwnEditEcho(at.before);
    if (at.wordRange != nullptr)
        at.wordRange->Release();
    sel.range->Release();
    return echo;
}

bool TextService::TypeInstead(TfEditCookie ec, const StepwiseReplace &steps, size_t backspaces, const std::wstring &text)
{
    HWND hwnd = GetFocus();
    if (hwnd == nullptr || !IsMozillaWindow(hwnd))
        return false;

    // The text the keys start from: what's before the caret now, or what
    // our last ones leave once they have arrived.
    std::wstring state = _ownEditFinal;
    bool wholeWindow = _ownEditStatesAreEnds;
    if (steps.range != nullptr)
    {
        TF_SELECTION sel{};
        ULONG fetched = 0;
        if (FAILED(steps.pic->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &sel, &fetched)) || fetched != 1)
            return false;
        // Keys go to the caret: the text has to end there.
        BOOL isEmpty = FALSE;
        LONG order = 1;
        WordAtCaret at;
        bool atCaret = SUCCEEDED(sel.range->IsEmpty(ec, &isEmpty)) && isEmpty &&
            SUCCEEDED(steps.range->CompareEnd(ec, sel.range, TF_ANCHOR_END, &order)) && order == 0 &&
            ReadWordAtCaret(ec, sel.range, at);
        if (at.wordRange != nullptr)
            at.wordRange->Release();
        sel.range->Release();
        if (!atCaret)
            return false;
        state = at.before;
        wholeWindow = at.before.size() == kContextWindow;
    }
    return PostTyping(std::move(state), wholeWindow, backspaces, text);
}

bool TextService::PostTyping(std::wstring state, bool wholeWindow, size_t backspaces, const std::wstring &text)
{
    HWND hwnd = GetFocus();
    if (hwnd == nullptr || !IsMozillaWindow(hwnd) || state.size() < backspaces)
        return false;

    // The app reports every key back a moment later: all states on the way
    // are echoes, the last one is news (RefreshSuggestions).
    std::vector<std::wstring> states;
    for (size_t i = 0; i < backspaces; ++i)
    {
        states.push_back(state);
        state.pop_back();
    }
    for (wchar_t c : text)
    {
        states.push_back(state);
        state += c;
        if (state.size() > static_cast<size_t>(kContextWindow))
            state.erase(0, 1);
    }

    const LPARAM down = 1 | (static_cast<LPARAM>(MapVirtualKeyW(VK_BACK, MAPVK_VK_TO_VSC)) << 16) | kOwnKeyMark;
    const LPARAM up = down | (static_cast<LPARAM>(3) << 30);
    bool posted = true;
    for (size_t i = 0; i < backspaces && posted; ++i)
        posted = PostMessageW(hwnd, WM_KEYDOWN, VK_BACK, down) && PostMessageW(hwnd, WM_KEYUP, VK_BACK, up);
    for (size_t i = 0; i < text.size() && posted; ++i)
        posted = PostMessageW(hwnd, WM_CHAR, text[i], 1) != FALSE;
    Logging::Debug(L"typed instead: " + std::to_wstring(backspaces) + L" Backspaces, [" + Logging::Text(text) + L"] posted=" + (posted ? L"1" : L"0"));
    if (!posted)
        return false;

    // Their pace is taken once they have all arrived; not with keys of an
    // earlier call still on their way.
    _ownEditKeys = _ownEditStates.empty() ? backspaces + text.size() : 0;
    _pace.Forget();
    _ownEditStates = std::move(states);
    _ownEditStatesAreEnds = wholeWindow;
    _ownEditFinal = state;
    _ownEditTyped = true;
    _keySinceOwnEdit = false;
    // What's typed in a row now: the key that caused this is part of text.
    if (_typedTailBeforeKey.size() >= backspaces)
        _typedTail = _typedTailBeforeKey.substr(0, _typedTailBeforeKey.size() - backspaces) + text;
    else
        _typedTail = text;
    _typedTailBeforeKey = _typedTail;
    _ownEditTick = GetTickCount64();
    _ownEditSync = false;
    _session.ClearBar();
    _caretOverlay.Hide();
    return true;
}

void TextService::NoteTypedWordReplaced(const std::wstring &word, const std::wstring &chosen, bool keyTyped, wchar_t trailing)
{
    // Not certain where the word stands in them: nothing known, no check.
    size_t after = keyTyped ? 1 : 0;
    if (_typedTail.size() < word.size() + after ||
        !TextHasTypedKeys(_typedTail.substr(0, _typedTail.size() - after), word))
    {
        _typedTail.clear();
        return;
    }
    _typedTail.replace(_typedTail.size() - after - word.size(), word.size(), chosen);
    if (!keyTyped)
        _typedTail += trailing;
}

void TextService::NoteLateKey(KeyAction action, wchar_t trailing, int lettersTyped)
{
    if (!_mozillaHost || TextHasTypedKeys(_seenBefore, _typedTailBeforeKey))
        return;
    Logging::Debug(L"key: the page's text is behind what was typed - decided later");
    _lateKeys.push_back({ action, trailing, lettersTyped, 0, GetTickCount64() });
}

bool TextService::ApplyLateKeys(const WordAtCaret &at)
{
    if (_lateKeys.empty() || !TextHasTypedKeys(at.before, _typedTail))
        return false;
    std::vector<LateKey> keys = std::move(_lateKeys);
    _lateKeys.clear();
    // A page can hang for seconds while it loads and then show everything at
    // once. A word ended longer ago than this is no longer what is being
    // typed; the words after it still are.
    constexpr ULONGLONG kLateKeyMaxMs = 5000;
    if (!CanTypeInstead())
        return false;
    ULONGLONG now = GetTickCount64();

    // Planned in the order typed, each word on the text with the words
    // before it already changed.
    std::wstring text = at.before;
    std::vector<LateChanges::Change> changes;
    std::vector<std::pair<TypingSession::KeyPlan, const LateKey *>> planned;
    for (const LateKey &key : keys)
    {
        if (now - key.since > kLateKeyMaxMs)
            continue;
        // Up to the word: without the key's character and what follows it.
        // Only a word typed whole since the tail began.
        if (text.size() < key.typedAfter + 1 || _typedTail.size() < key.typedAfter + 1)
            continue;
        size_t wordEnd = text.size() - key.typedAfter - 1;
        size_t typedBefore = _typedTail.size() - key.typedAfter - 1;
        TypingSession::WordAtCaret word = _session.Read(text.substr(0, wordEnd), at.reachesStart);
        if (word.suggestions.word.empty() || word.suggestions.word.size() > typedBefore)
            continue;
        TypingSession::KeyPlan plan = _session.PlanKey(key.action, key.trailing, key.lettersTyped, word);
        if (!plan.apply)
            continue;
        // A mark right after it takes the place of the space
        // (PunctuationAfterCorrection).
        bool takesSpace = key.trailing == L' ' && key.typedAfter > 0 &&
            std::as_const(_session).EngineFor(_session.TypingLanguage()).TakesSpaceAfterCorrection(text[wordEnd + 1]);
        changes.push_back({ key.typedAfter, plan.word.size(), plan.chosen, takesSpace });
        LateChanges::Apply(text, changes.back());
        planned.emplace_back(plan, &key);
    }
    // Typed again from the first changed word on, with as many keys as the
    // page shows in bearable time. Where they run out, the earliest words
    // stay as typed.
    size_t keysAllowed = LateChanges::KeysFor(_pace.Ms());
    LateChanges::Typing typing = LateChanges::Plan(at.before, changes, keysAllowed);
    Logging::Debug(L"late keys: " + std::to_wstring(keys.size()) + L" waited, " + std::to_wstring(changes.size()) +
        L" words to change, " + std::to_wstring(changes.size() - typing.first) + L" changed (" +
        std::to_wstring(keysAllowed) + L" keys allowed, pace " + std::to_wstring(static_cast<int>(_pace.Ms())) + L" ms)");
    // For the diagnostics file: words decided late after a wait that was
    // felt, or left as typed although they had a correction.
    if (Diagnostics::IsAvailableInThisBuild() && !changes.empty() &&
        (now - keys.front().since >= AppLag::kFeltMs || typing.first > 0))
    {
        std::wstring changed = std::to_wstring(changes.size() - typing.first);
        std::wstring toChange = std::to_wstring(changes.size());
        std::wstring took = std::to_wstring(now - keys.front().since) + L" ms";
        std::wstring allowed = std::to_wstring(keysAllowed);
        Diagnostics::Record(L"-", L"late", { std::wstring_view(changed), std::wstring_view(toChange), std::wstring_view(took), std::wstring_view(allowed) });
    }
    if (typing.first == changes.size())
        return false;
    _typedTailBeforeKey = _typedTail;
    if (!PostTyping(at.before, at.before.size() == kContextWindow, typing.backspaces, typing.text))
        return false;
    for (size_t i = typing.first; i < planned.size(); ++i)
        _session.KeyApplied(planned[i].first, planned[i].second->trailing, false);
    // Typed on since: Backspace is the app's again.
    if (planned.back().second->typedAfter > 0)
        _session.ClearPendingCorrection();
    return true;
}

void TextService::NoteOwnEdit(TfEditCookie ec, const StepwiseReplace &steps)
{
    if (steps.typist != nullptr)
        return; // TypeInstead noted them
    _ownEditStatesAreEnds = false;
    _ownEditTyped = false;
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
    // In a Mozilla window the word is typed (TypeInstead), and the key's
    // character has to come after it: there the key is eaten and its
    // character typed with the word, as it's written with it for a queued
    // edit. Not with Ctrl or Alt held (AltGr), which would turn our
    // Backspaces into others.
    if (_mozillaHost && action != KeyAction::TakeRight && !CanTypeInstead())
        return false;
    bool hostDropsKey = _mozillaHost;
    auto ateKey = std::make_shared<bool>(false);
    auto steps = std::make_shared<StepwiseReplace>();
    steps->typist = _mozillaHost ? this : nullptr;
    steps->pic = pic;

    CallbackEditSession *session = new (std::nothrow) CallbackEditSession(
        [self, pic, action, trailing, queued, steps, lettersTyped, hostDropsKey, ateKey, typed = _typedTailBeforeKey](TfEditCookie ec)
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
            self->_seenBefore = at.before;

            // What the key does: decided from the text as it is now. A
            // busy page can report a text several words old, and the word
            // at its end may read like the one just typed: only what was
            // typed before it tells them apart. (A Mozilla window needs the
            // text to have every typed key, below.)
            bool textIsEarlier = !hostDropsKey && TextIsBehindTypedKeys(at.before, typed);
            TypingSession::KeyPlan plan = self->_session.PlanKey(action, trailing, lettersTyped, at, textIsEarlier);
            bool apply = plan.apply && at.wordRange != nullptr && !(hostDropsKey && self->IsOwnEditEcho(at.before));
            if (apply && hostDropsKey && !TextHasTypedKeys(at.before, typed))
            {
                // The page is behind the keys: the word stays as typed. (Or
                // the page changed the text itself: forgotten once enough
                // was typed since, see kTypedTailMax.)
                Logging::Debug(L"key: the page's text is behind what was typed - left alone");
                apply = false;
            }
            // Space or a mark in a session that ran at once: the app types
            // the key's character after our edit, whatever became of it.
            bool keyPasses = action != KeyAction::TakeRight && !*queued;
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
            std::wstring text = plan.chosen;
            if (!keyPasses)
                text += trailing;
            steps->range = HoldRef(at.wordRange);
            steps->text = text;
            steps->keyFollows = keyPasses;
            steps->done = [self, plan, trailing, keyPasses](TfEditCookie ec, StepwiseReplace &st, bool ok)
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
                st.PlaceCaret(ec);
                // The undo record (an immediate Backspace reverts it), and
                // what the word became.
                self->_session.KeyApplied(plan, trailing, keyPasses);
                self->_caretOverlay.SayAloud(plan.word, plan.chosen);
            };
            steps->Step(ec);
            self->NoteOwnEdit(ec, *steps);
            if (!hostDropsKey)
                self->NoteTypedWordReplaced(plan.word, plan.chosen, action != KeyAction::TakeRight, trailing);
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
    const TypingSession::Correction &correction = _session.LastCorrection();
    const std::wstring &replacement = correction.replacement;
    if (!correction.active || _focusedContext == nullptr || replacement.empty() || replacement.back() != L' ')
        return false;
    if (_mozillaHost && !CanTypeInstead())
        return false;
    // "the " becomes "the,": the space Space added goes, the mark takes its
    // place. Still one correction - Backspace right after gives back the
    // typed word, as it would have before the mark.
    auto self = HoldRef(this);
    std::wstring written = replacement;
    std::wstring text = replacement.substr(0, replacement.size() - 1) + mark;
    wchar_t typedSpace = correction.typedKey;
    auto steps = std::make_shared<StepwiseReplace>();
    steps->typist = _mozillaHost ? this : nullptr;
    steps->pic = HoldRef(_focusedContext);
    steps->written = written;
    steps->text = text;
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
        st.PlaceCaret(ec);
        self->_session.PunctuationAfterCorrectionDone(text, st.keyFollows ? mark : 0);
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
        wchar_t(0x00AB), wchar_t(0x00BB), wchar_t(0x060C), wchar_t(0x061B), wchar_t(0x061F) })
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
    return _session.PunctuationApplies(CorrectingPunctuationFor(vk));
}

bool TextService::AcceptCandidate(int index, wchar_t trailing)
{
    if (_focusedContext == nullptr || _currentWordRange == nullptr)
        return false;
    TypingSession::AcceptPlan plan = _session.PlanAccept(index, trailing);
    if (!plan.ok)
        return false;
    std::wstring original = plan.original;

    // The steps own their own references (see HoldRef): if the host defers
    // a session, the nested OnEndEdit of an *earlier* edit may already have
    // released and nulled the member _currentWordRange by the time it runs.
    auto self = HoldRef(this);
    auto stored = HoldRef(_currentWordRange);
    auto steps = std::make_shared<StepwiseReplace>();
    steps->typist = _mozillaHost ? this : nullptr;
    steps->pic = HoldRef(_focusedContext);
    steps->text = plan.replacement;
    // The word by its text right before the caret, as a key would find it
    // (the range from the last refresh may have drifted); that range if
    // the text isn't there.
    steps->before = [original, stored](TfEditCookie ec, StepwiseReplace &st)
    {
        ITfRange *range = RangeBeforeCaret(ec, st.pic.get(), original);
        st.range = range != nullptr ? TakeRef(range) : stored;
    };
    steps->done = [self, plan](TfEditCookie ec, StepwiseReplace &st, bool ok)
    {
        if (!ok)
            return;
        st.PlaceCaret(ec);
        self->_session.Accepted(plan);
        self->_caretOverlay.SayAloud(plan.original, plan.replacement);
    };

    bool queued = RunSteps(steps);
    bool ok = steps->Succeeded(queued);
    _session.AcceptFinished(plan, ok);

    // No manual cleanup here: when a session runs synchronously, the edits
    // above commit before RequestEditSession returns, which fires our own
    // OnEndEdit re-entrantly (still inside this call). That nested call
    // already re-derives the bar, _currentWordRange and the overlay for the
    // caret's new position via RefreshSuggestions. Repeating that cleanup
    // here would crash: _currentWordRange is already null, released by the
    // nested call. When it runs asynchronously, the same OnEndEdit simply
    // happens a moment later instead.
    return ok;
}

bool TextService::RevertLastCorrection()
{
    const TypingSession::Correction &correction = _session.LastCorrection();
    if (!correction.active || _focusedContext == nullptr)
        return false;

    std::wstring original = correction.original;
    std::wstring written = correction.replacement;
    auto steps = std::make_shared<StepwiseReplace>();
    steps->typist = _mozillaHost ? this : nullptr;
    steps->pic = HoldRef(_focusedContext);
    steps->text = original;
    steps->written = written;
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
    steps->done = [self = HoldRef(this), written, original](TfEditCookie ec, StepwiseReplace &st, bool ok)
    {
        if (!ok)
            return;
        st.PlaceCaret(ec);
        self->_caretOverlay.SayAloud(written, original);
    };

    // Before the steps run: when they run synchronously, the refresh they
    // trigger already needs to know (see TypingSession::BeginRevert).
    _session.BeginRevert();
    bool queued = RunSteps(steps);
    bool ok = steps->Succeeded(queued);
    _session.EndRevert(ok);

    // Clearing the correction is the caller's job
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
    _session.ClearPendingCorrection();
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
    if ((lParam & kOwnKeyMark) != 0)
        return S_OK; // our own Backspace (TypeInstead)

    Brake::Timer timer(L"key test");
    if (pic != _focusedContext || SteppedAside() || !KeysAreOurs())
        return S_OK;

    // A host that calls OnKeyDown only for keys eaten here (see
    // _keyDownOnlyWhenTestEats). A second test of the same message (a
    // peek before the message is removed) isn't a new key. Only Mozilla
    // windows: anywhere else a claimed key would lose its character. (Asked
    // for every key: a view may have no window yet on focus.)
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
        *pfEaten = _session.LastCorrection().active ? TRUE : FALSE;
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
        *pfEaten = _caretOverlay.IsVisible() && !_session.CurrentBar().right.empty() ? TRUE : FALSE;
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
    return _session.SpaceBeforePunctuation(CorrectingPunctuationFor(vk));
}

STDMETHODIMP TextService::OnKeyDown(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;
    if ((lParam & kOwnKeyMark) != 0)
        return S_OK; // our own Backspace (TypeInstead)

    Brake::Timer timer(L"key");
    // The key its test announced arrived (_keyDownOnlyWhenTestEats).
    _testAwaitingKeyDown = false;
    _testsWithoutKeyDown = 0;
    // Stepped aside in this app (Brake): every key is the app's alone.
    if (pic != _focusedContext || SteppedAside())
        return S_OK;
    if (!KeysAreOurs())
    {
        _tap = {};
        return S_OK;
    }

    NoteKeyForTap(wParam);
    NoteKeyWait();

    // Shift, Ctrl and the like on their own aren't a key here: "the " +
    // Shift+"?" is still right after the correction, Ctrl+Z still right
    // after the learned word.
    if (IsModifierKey(wParam))
        return S_OK;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool alt = GetKeyState(VK_MENU) < 0;

    // What the key is, for the typing logic: Ctrl+Z right after a key
    // taught a word takes it back; Ctrl+V (Ctrl+Shift+V: as plain text) or
    // Shift+Insert puts in text that wasn't typed; keys that type part of a
    // word, and letters in a row (TypingSession::NoteKey).
    TypingSession::Key key;
    key.undo = wParam == 'Z' && ctrl && !shift && !alt;
    key.paste = (wParam == 'V' && ctrl && !alt) || (wParam == VK_INSERT && shift && !ctrl && !alt);
    key.kind = CharacterKind(wParam, ctrl, alt);
    NoteTypedCharacter(wParam, lParam, key.kind != 0);
    // And whether a layout refresh may open the bar: a key that types says so,
    // one that doesn't (arrows, Home, shortcuts) ends it, like a click.
    _typing = key.kind != 0;
    if (key.kind != 0)
        _clickedSinceKey = false;
    // Only what a word at the caret is made of (FindWordStart: letters and
    // digits) is a letter here; a key whose character isn't certain (Shift
    // on a digit, AltGr) isn't - too few only means no check.
    UINT mapped = wParam == VK_PACKET ? 0 : MapVirtualKeyExW(static_cast<UINT>(wParam), MAPVK_VK_TO_CHAR, GetKeyboardLayout(0));
    key.deadKey = (mapped & 0x80000000) != 0;
    wchar_t typedChar = static_cast<wchar_t>(mapped & 0xFFFF);
    key.letter = !ctrl && !alt && IsCharAlphaNumericW(typedChar) && !(shift && std::iswdigit(typedChar));
    // A character sent as text (VK_PACKET: remote tools like RustDesk,
    // on-screen keyboards) has no key to look at, but its scan code byte is
    // the character's low byte - exact for everything up to U+00FF, letters
    // with umlauts included. (A rarer character may alias to a letter: then
    // it counts one too many, and the worst is a correction left out.)
    if (wParam == VK_PACKET)
    {
        wchar_t lowByte = static_cast<wchar_t>((lParam >> 16) & 0xFF);
        key.letter = !ctrl && !alt && IsCharAlphaNumericW(lowByte);
    }
    int lettersBefore = _session.NoteKey(key);
    const TypingSession::Bar &bar = _session.CurrentBar();

    // The keep key (Esc): the popup goes, and the word stays as typed.
    LanguageState::BarKeys keys = LanguageState::ReadBarKeys();
    if (IsKeyNow(keys.keep, wParam) && (bar.Shown() || _caretOverlay.IsVisible()))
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
    if (IsKeyNow(keys.takeRight, wParam) && _caretOverlay.IsVisible() && !bar.right.empty())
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
    if (wParam == VK_BACK && _session.LastCorrection().active)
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
    // Tab the same: it leaves the word as typed, and where it goes from a
    // page's last field (the browser's own toolbar) the browser may not
    // report a focus change until the next key.
    if (wParam == VK_RETURN || wParam == VK_TAB)
    {
        _caretOverlay.Hide();
        return S_OK;
    }

    // What these keys do is decided again inside the edit session, from the
    // text as it is then (ApplyKeyAtCaret) - the state from the last
    // refresh only says whether there's anything to do.
    bool eatKey = false;
    if (wParam == VK_SPACE && bar.Shown() && bar.middleActive)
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
    else if (wParam == VK_SPACE)
        NoteLateKey(KeyAction::Space, L' ', lettersBefore);
    else if (wchar_t mark = CorrectingPunctuationFor(wParam))
        NoteLateKey(KeyAction::Punctuation, mark, lettersBefore);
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
    const TypingSession::Bar &bar = _session.CurrentBar();
    _typedTailBeforeKey = _typedTail;
    if (keys.takeRight == tap && _caretOverlay.IsVisible() && !bar.right.empty())
        ApplyKeyAtCaret(KeyAction::TakeRight, L' ', _session.LettersInARow());
    else if (keys.keep == tap && (bar.Shown() || _caretOverlay.IsVisible()))
        KeepTypedWord();
}

bool TextService::KeysAreOurs() const
{
    return _inProseField && LanguageState::IsActive();
}

bool TextService::KeepTypedWord()
{
    bool shown = _caretOverlay.IsVisible();
    _session.KeepTypedWord();
    _typing = false;
    if (_currentWordRange != nullptr)
    {
        _currentWordRange->Release();
        _currentWordRange = nullptr;
    }
    _caretOverlay.Hide();
    return shown;
}

STDMETHODIMP TextService::OnTestKeyUp(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;
    if ((lParam & kOwnKeyMark) != 0)
        return S_OK; // our own Backspace (TypeInstead)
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

STDMETHODIMP TextService::OnKeyUp(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten)
try
{
    if (pfEaten == nullptr)
        return E_INVALIDARG;
    *pfEaten = FALSE;
    if ((lParam & kOwnKeyMark) != 0)
        return S_OK; // our own Backspace (TypeInstead)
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
                it->second->_session.ClickedAway();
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
            // Held: its own thread may be letting go of it (another version
            // takes over).
            std::shared_ptr<TextService> self;
            {
                std::lock_guard<std::mutex> lock(g_hookMapMutex);
                auto it = g_hookedByThread.find(GetCurrentThreadId());
                if (it != g_hookedByThread.end())
                    self = HoldRef(it->second);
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
