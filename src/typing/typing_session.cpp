#include "typing_session.h"

#include <algorithm>
#include <bit>
#include <cwctype>
#include <vector>

#include "char_classes.h"
#include "word_set.h"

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

TypingSession::TypingSession(TypingHost &host)
    : _host(host)
{
}

void TypingSession::EnsureDictionariesLoaded()
{
    if (_dictionariesLoaded)
        return;
    _dictionariesLoaded = true;
    _host.LoadingWordLists();
    for (const Languages::Info &info : Languages::kTable)
    {
        if (info.loadedAtStart && !_loaded[static_cast<int>(info.language)])
            LoadEngine(info.language);
    }
    LoadLearnedWords();
}

void TypingSession::LoadEngine(Language language)
{
    const Languages::Info &info = Languages::InfoOf(language);
    SuggestionEngine &engine = _engines[static_cast<int>(language)];
    std::wstring folder = _host.DictionaryFolder();
    if (!engine.Load(folder, info.code))
        _host.Debug(std::wstring(L"Failed to load some ") + info.code + L" word lists from " + folder);
    // Text that borrows another language's words ("nice", "online"): common
    // ones are left alone there (see SuggestionEngine::SetOtherLanguage).
    if (info.borrowsFrom)
        engine.SetOtherLanguage(&_engines[static_cast<int>(*info.borrowsFrom)].GetPredictor().GetDictionary());
    _loaded[static_cast<int>(language)] = true;
    _detector.SetDictionary(language, &engine.GetPredictor().GetDictionary());
}

void TypingSession::EnsureLoaded(Language language)
{
    if (_loaded[static_cast<int>(language)])
        return;
    _host.LoadingWordLists();
    LoadEngine(language);
    SuggestionEngine &engine = _engines[static_cast<int>(language)];
    engine.SetLearnedWords(_learnedWords);
    engine.SetShortcuts(_shortcutsOn, _userShortcuts);
    engine.SetSentenceStarts(_sentenceStarts);
    if (_hinglishOn)
        engine.SetKeptWords(_hinglishWords);
    SpellAsPreferred(language);
    if (_haveKeyboardLayout)
        engine.SetKeyboardLayout(_keyboardLayout);
}

void TypingSession::ShareWrittenLanguages(unsigned languages, Language chosen)
{
    if (languages == _writtenLanguages && chosen == _mainLanguage)
        return;
    _writtenLanguages = languages;
    _mainLanguage = chosen;
    for (const Languages::Info &info : Languages::kTable)
    {
        std::vector<const Dictionary *> others;
        for (const Languages::Info &other : Languages::kTable)
        {
            if (Languages::IsWrittenBeside(info, other, languages))
                others.push_back(&_engines[static_cast<int>(other.language)].GetPredictor().GetDictionary());
        }
        SuggestionEngine &engine = _engines[static_cast<int>(info.language)];
        engine.SetWrittenLanguages(std::move(others));
        const Languages::Info &main = Languages::InfoOf(chosen);
        bool besideChosen = main.language != info.language && main.script == info.script;
        engine.SetMainLanguage(besideChosen ? &_engines[static_cast<int>(chosen)] : nullptr);
    }
}

SuggestionEngine &TypingSession::EngineFor(Language language)
{
    // A language not loaded (yet) answers in English.
    int index = static_cast<int>(language);
    return _loaded[index] ? _engines[index] : _engines[static_cast<int>(Language::English)];
}

const SuggestionEngine &TypingSession::EngineFor(Language language) const
{
    int index = static_cast<int>(language);
    return _loaded[index] ? _engines[index] : _engines[static_cast<int>(Language::English)];
}

void TypingSession::LoadLearnedWords()
{
    // Version first, then read: a change in between is then read again
    // rather than missed.
    _learnedWordsVersion = _host.LearnedWordsVersion();
    _learnedWords.Parse(_host.ReadLearnedWords());
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetLearnedWords(_learnedWords); });
    // The host leaves out a shortcuts file it may not trust here.
    _userShortcuts = UserShortcuts();
    _userShortcuts.Parse(_host.ReadShortcuts());
    _shortcutsOn = _host.ShortcutsOn();
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetShortcuts(_shortcutsOn, _userShortcuts); });
}

void TypingSession::ReloadLearnedWordsIfChanged()
{
    // The files only after their version changed.
    if (_host.LearnedWordsVersion() != _learnedWordsVersion)
    {
        LoadLearnedWords();
        return;
    }
    bool shortcutsOn = _host.ShortcutsOn();
    if (shortcutsOn != _shortcutsOn)
    {
        _shortcutsOn = shortcutsOn;
        ForEachEngine([&](SuggestionEngine &engine) { engine.SetShortcuts(_shortcutsOn, _userShortcuts); });
    }
}

void TypingSession::CapitalizeSentenceStarts(bool on)
{
    if (on == _sentenceStarts)
        return;
    _sentenceStarts = on;
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetSentenceStarts(on); });
}

void TypingSession::KeepHinglish(bool on)
{
    if (on == _hinglishOn)
        return;
    if (on && _hinglishWords == nullptr)
    {
        _host.LoadingWordLists();
        auto words = std::make_shared<std::unordered_set<std::wstring>>();
        std::wstring file = _host.DictionaryFolder() + L"hi_Latn.txt";
        if (!LoadWordSet(file, *words))
            _host.Debug(L"Failed to load " + file);
        _hinglishWords = std::move(words);
    }
    _hinglishOn = on;
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetKeptWords(on ? _hinglishWords : nullptr); });
}

void TypingSession::PreferSpelling(Languages::Spelling spelling)
{
    if (spelling == _spelling)
        return;
    _spelling = spelling;
    for (const Languages::Info &info : Languages::kTable)
    {
        if (_loaded[static_cast<int>(info.language)])
            SpellAsPreferred(info.language);
    }
}

void TypingSession::SpellAsPreferred(Language language)
{
    const Languages::Info &info = Languages::InfoOf(language);
    if (!info.hasSpellings)
        return;
    SuggestionEngine::SpellingPairs &pairs = _spellingPairs[static_cast<int>(language)];
    if (_spelling != Languages::Spelling::Both && pairs == nullptr)
    {
        auto loaded = std::make_shared<SpellingTwins>();
        std::wstring file = _host.DictionaryFolder() + info.code + L"_spellings.txt";
        if (!LoadSpellingPairs(file, *loaded))
            _host.Debug(L"Failed to load " + file);
        pairs = std::move(loaded);
    }
    _engines[static_cast<int>(language)].SetSpelling(_spelling, pairs);
}

void TypingSession::SetKeyboardLayout(const KeyboardLayout &layout)
{
    _keyboardLayout = layout;
    _haveKeyboardLayout = true;
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetKeyboardLayout(layout); });
}

void TypingSession::Learn(const std::wstring &word, bool fromUse)
{
    if (!LearnedWords::IsLearnable(word))
        return;
    // Kept once more - learned the third time (LearnedWords::kTimesToLearn).
    // Typed often enough without changing it: learned right away. Quietly:
    // the settings list them.
    int times = fromUse ? std::max(1, LearnedWords::kTimesToLearn - _learnedWords.TimesKept(word)) : 1;
    std::string lines;
    for (int i = 0; i < times; ++i)
    {
        _learnedWords.Add(word);
        lines += LearnedWords::Line(word);
    }
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetLearnedWords(_learnedWords); });
    _justLearned = word;
    _host.SaveLearnedLines(std::move(lines));
    _host.Debug(L"Kept [" + _host.Text(word) + L"] " + std::to_wstring(_learnedWords.TimesKept(word)) + L" times");
    Note(L"learn", (fromUse ? L"typed " : L"kept ") + std::to_wstring(_learnedWords.TimesKept(word)), { word });
}

void TypingSession::Unlearn(const std::wstring &word)
{
    _learnedWords.TakeBack(word);
    ForEachEngine([&](SuggestionEngine &engine) { engine.SetLearnedWords(_learnedWords); });
    _host.SaveTakeBack(word);
    _host.Debug(L"Unlearned [" + _host.Text(word) + L"]");
    Note(L"unlearn", L"", { word });
}

void TypingSession::Note(const wchar_t *event, std::wstring_view how, std::initializer_list<std::wstring_view> words,
    std::wstring_view detail) const
{
    std::vector<std::wstring_view> list(words.begin(), words.end());
    _host.Record(Languages::InfoOf(_typingLanguage).shortCode, event, how,
        std::span<const std::wstring_view>(list), detail);
}

TypingSession::WordAtCaret TypingSession::Read(std::wstring before, bool reachesStart)
{
    WordAtCaret out;
    out.before = std::move(before);
    out.reachesStart = reachesStart;
    // The language: detected from the text before the caret, the chosen one
    // as the starting point (language_detector.h).
    TypingHost::LanguageChoice choice = _host.ReadLanguageChoice();
    Language chosen = choice.chosen;
    unsigned languages = choice.languages | Languages::Bit(chosen);
    _autoDetect = choice.autoDetect;
    for (const Languages::Info &info : Languages::kTable)
    {
        if ((languages & Languages::Bit(info.language)) != 0)
            EnsureLoaded(info.language);
    }
    ShareWrittenLanguages(languages, chosen);
    CapitalizeSentenceStarts(choice.sentenceStarts);
    KeepHinglish(choice.hinglish);
    PreferSpelling(choice.spelling);
    // Only what was typed counts (_typedWords): right after a paste the
    // pasted text is all there is before the caret, and it would decide
    // the language ("und" became "understand" after pasted English). The
    // word at the caret counts unless it was pasted or dismissed.
    bool wordAtCaretTyped = !_pasting && (_dismissedWord.empty() || !out.before.ends_with(_dismissedWord));
    out.language = _autoDetect
        ? _detector.Detect(out.before, chosen, &_typedWords, wordAtCaretTyped, languages)
        : chosen;
    // The alphabet says it at once: a word in Cyrillic letters is none of a
    // Latin language's, whatever the words before it were, and one with a
    // Russian letter no Ukrainian one.
    auto isLetter = [](wchar_t c) { return CharClasses::IsLetter(c); };
    std::wstring_view word = std::wstring_view(out.before).substr(FindWordStart(out.before));
    unsigned inScript = LanguageDetector::WithLettersOf(word, Languages::InScriptOf(word, languages, isLetter));
    if (inScript != 0 && (inScript & Languages::Bit(out.language)) == 0)
    {
        Language first = static_cast<Language>(std::countr_zero(inScript));
        out.language = (inScript & Languages::Bit(chosen)) != 0
            ? _detector.Detect(out.before, chosen, &_typedWords, wordAtCaretTyped, inScript)
            : _detector.Likeliest(out.before, first, &_typedWords, wordAtCaretTyped, inScript);
    }
    out.suggestions = EngineFor(out.language).Suggest(out.before, out.reachesStart);
    // A word in an alphabet none of the languages written uses: as if
    // nothing were installed for it (no bar, nothing for Space, never
    // counted toward learning).
    if (!out.suggestions.word.empty() &&
        !Languages::WrittenIn(out.suggestions.word, languages, isLetter))
    {
        out.suggestions = Suggestions{};
    }
    return out;
}

Suggestions TypingSession::Refresh(const WordAtCaret &at)
{
    if (at.language != _typingLanguage)
    {
        _typingLanguage = at.language;
        _host.Debug(std::wstring(L"language: ") + Languages::InfoOf(at.language).englishName);
        // Which word tipped it, and whether detection or the choice did.
        if (!at.suggestions.word.empty())
            Note(L"lang", _autoDetect ? L"detected" : L"chosen", { at.suggestions.word });
    }
    Suggestions suggestions = at.suggestions;
    // Not typed - pasted, or more letters at once than keys typed: left
    // alone like a word Esc dismissed (suggestions apply only while single
    // letters are typed).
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
    NoticeFinishedWord(at.before, suggestions, EngineFor(at.language));
    // Nor does finishing a pasted or dismissed word count as typing it.
    if (dismissed || _pasting)
        _lastWordCounts = false;
    _lastWordTyped = !dismissed && !_pasting;
    // No bar, nothing for Space or punctuation to do.
    if (dismissed)
        suggestions = Suggestions{};
    return suggestions;
}

void TypingSession::ShowBar(const Suggestions &suggestions)
{
    if (suggestions.word.empty())
    {
        _bar = Bar{};
        return;
    }
    _bar.word = suggestions.word;
    _bar.middle = suggestions.middle;
    _bar.middleActive = suggestions.middleIsActive;
    _bar.right = suggestions.right;
    _bar.learnIfKept = suggestions.learnIfKept;
    _bar.middleOnlyAddsLetters = suggestions.middleOnlyAddsLetters;
    _bar.why = suggestions.why;
}

void TypingSession::KeyFollows()
{
    _bar = Bar{};
    _lastWordAtCaret.clear();
    _lastWordCounts = false;
    _typingBaselineKnown = false;
}

void TypingSession::Inactive()
{
    _bar = Bar{};
    ClearPendingCorrection();
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordAtCaret.clear();
    _typingBaselineKnown = false;
}

void TypingSession::FocusChanged()
{
    _bar = Bar{};
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordAtCaret.clear();
    _justLearned.clear();
    _dismissedWord.clear();
    _pasting = false;
    _typingBaselineKnown = false;
    _wordKeysPending = 0;
    _lettersInARow = 0;
}

void TypingSession::SelectionOnly(const std::wstring &wordAtCaret)
{
    // Moved away from a restored word: not followed any more (and not
    // learned - only finishing it in place counts). Unless the caret is
    // still right after that very word (an editor may report selection
    // changes of its own after our edits).
    if (!(_keptWord.active && !wordAtCaret.empty() && wordAtCaret == _keptWord.word))
        _keptWord = {};
    if (wordAtCaret.empty() || wordAtCaret != _lastWordAtCaret)
    {
        _lastWordAtCaret.clear();
        // Whatever word the caret is at now wasn't typed just now.
        _typingBaselineKnown = false;
    }
}

int TypingSession::NoteKey(const Key &key)
{
    // The app's undo right after a key taught a word: the app undoes its
    // edit, and the word is taken back too.
    if (key.undo && !_justLearned.empty())
        Unlearn(_justLearned);
    _justLearned.clear();
    // What comes in after a paste key wasn't typed (Refresh).
    _pasting = key.paste;
    // Keys that type part of a word, for ArrivedUntyped; a space, a mark,
    // Enter or Backspace end the word they'd show up in.
    if (key.kind > 0)
        ++_wordKeysPending;
    else if (key.kind < 0)
        _wordKeysPending = 0;
    // Letters in a row, as typed before this key (for Space and the marks).
    // A dead key types nothing yet (^ then e is one letter).
    int before = _lettersInARow;
    if (key.letter)
        ++_lettersInARow;
    else if (!key.deadKey)
        _lettersInARow = 0;
    return before;
}

bool TypingSession::ArrivedUntyped(const std::wstring &word)
{
    // A word Backspace restored (BeginRevert) came back at once - but
    // that's ours, and FollowKeptWord's.
    bool restored = _keptWord.active && word == _keptWord.word;
    int grown = static_cast<int>(word.size()) - static_cast<int>(_typingBaseline.size());
    bool untyped = _typingBaselineKnown && !restored && grown > _wordKeysPending + 1;
    _wordKeysPending = std::max(0, _wordKeysPending - std::max(0, grown));
    _typingBaseline = word;
    _typingBaselineKnown = true;
    return untyped;
}

bool TypingSession::FollowDismissedWord(const Suggestions &suggestions)
{
    if (_dismissedWord.empty())
        return false;
    if (suggestions.word == _dismissedWord)
        return true;
    // Typed on, finished, or another word: back to normal.
    _dismissedWord.clear();
    return false;
}

void TypingSession::NoticeFinishedWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions,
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
        CharClasses::IsDigit(textBeforeCaret.back()) ||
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

void TypingSession::FollowKeptWord(std::wstring_view textBeforeCaret, Suggestions &suggestions)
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
        !CharClasses::IsDigit(textBeforeCaret.back()) &&
        textBeforeCaret.substr(textBeforeCaret.size() - 1 - word.size(), word.size()) == word;
    if (finished && _keptWord.learn)
        Learn(word);
    // Either way it's no longer followed: finished, or edited.
    _host.Debug(std::wstring(L"kept word [") + _host.Text(word) + (finished ? L"] finished" : L"] edited: word=[") +
        (finished ? L"" : _host.Text(suggestions.word) + L"]"));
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

void TypingSession::FollowUndoneWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions)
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
    auto isWordChar = [](wchar_t c) { return CharClasses::IsLetter(c) || c == 0x0027 || c == 0x2019 || c == L'-'; };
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

void TypingSession::DropUndoneWord(const wchar_t *how)
{
    if (!_undone.active)
        return;
    Note(L"undone", how, { _undone.typed, _undone.correction });
    _undone = {};
}

void TypingSession::DismissCurrentWord()
{
    _dismissedWord = _bar.word;
    // Not learned either: a word Backspace restored isn't followed any
    // more, and finishing it doesn't count as typing it (NoticeFinishedWord).
    _keptWord = {};
    DropUndoneWord(L"left");
    _lastWordCounts = false;
    _bar = Bar{};
}

bool TypingSession::KeepTypedWord()
{
    bool hadWord = _bar.Shown();
    if (hadWord)
        Note(L"esc", _bar.middleActive ? L"active" : L"passive", { _bar.word, _bar.middle });
    DismissCurrentWord();
    return hadWord;
}

TypingSession::KeyPlan TypingSession::PlanKey(KeyAction action, wchar_t trailing, int lettersTyped, const WordAtCaret &at, bool textIsEarlier)
{
    KeyPlan plan;
    Suggestions s = at.suggestions;
    // A word Backspace just restored stays as typed (FollowKeptWord), and so
    // does one Esc or a paste dismissed.
    bool leftAlone = !s.word.empty() && ((_keptWord.active && s.word == _keptWord.word) || s.word == _dismissedWord);
    if (leftAlone)
    {
        _host.Debug(L"key: left alone [" + _host.Text(s.word) + L"]");
        s.middleIsActive = false;
        s.learnIfKept = false;
    }
    // Fewer letters at the caret than were just typed in a row: the app's
    // text is behind the keys. An edit planned on that text lands in the
    // wrong place once the app catches up ("H aus", "Geburts,t") - so the
    // word is left as it is.
    bool behind = lettersTyped > 0 && !s.word.empty() && s.word.size() < static_cast<size_t>(lettersTyped);
    if (behind)
    {
        _host.Debug(L"key: text behind the keys (word [" + _host.Text(s.word) + L"], " + std::to_wstring(lettersTyped) +
            L" letters typed) - left alone");
        // How often this happens in daily use, and in which apps.
        Note(L"behind", std::to_wstring(lettersTyped - static_cast<int>(s.word.size())), { s.word });
    }
    // The same when the whole text is an earlier state of what was typed,
    // however long the word there is: it may be an earlier word, even one
    // that reads like the word just typed.
    else if (textIsEarlier && !s.word.empty())
    {
        behind = true;
        _host.Debug(L"key: the text is an earlier state of what was typed (word [" + _host.Text(s.word) + L"]) - left alone");
        Note(L"behind", L"earlier", { s.word });
    }
    const std::wstring &chosen = action == KeyAction::TakeRight ? s.right : s.middle;
    plan.apply = !behind && !s.word.empty() && !chosen.empty() && chosen != s.word &&
        (action == KeyAction::TakeRight || (action == KeyAction::Space ? s.middleIsActive :
         SuggestionEngine::AppliesOnPunctuation(s, trailing)));
    // Space with a gray middle: the word stays, and why it wasn't blue -
    // what to look at when a wanted word wasn't taken.
    if (!plan.apply && action == KeyAction::Space && !behind && !s.middle.empty() && s.middle != s.word)
    {
        std::wstring why = leftAlone ? L"left alone" : s.why;
        if (!leftAlone && s.whyNeeded > 0)
            why += L" " + std::to_wstring(s.whyFrequency) + L"<" + std::to_wstring(s.whyNeeded);
        Note(L"passive", why, { s.word, s.middle, s.right });
    }
    if (!plan.apply)
        return plan;
    plan.word = s.word;
    plan.chosen = chosen;
    plan.learnIfKept = action != KeyAction::TakeRight && s.learnIfKept;
    plan.event = action == KeyAction::TakeRight ? L"right" : MiddleKind(s.middleOnlyAddsLetters, s.word, chosen);
    plan.why = action == KeyAction::TakeRight ? L"" : s.why;
    plan.how = action == KeyAction::TakeRight ? L"ctrl" : action == KeyAction::Space ? L"space" : L"mark " + std::wstring(1, trailing);
    return plan;
}

void TypingSession::KeyApplied(const KeyPlan &plan, wchar_t trailing, bool keyTyped)
{
    // The undo record (an immediate Backspace reverts it).
    _lastCorrection.active = true;
    _lastCorrection.original = plan.word;
    _lastCorrection.replacement = plan.chosen + trailing;
    _lastCorrection.typedKey = keyTyped ? trailing : 0;
    _lastCorrection.learnIfKept = plan.learnIfKept;
    _lastCorrection.event = plan.event;
    _host.Debug(L"Autocorrect: [" + _host.Text(plan.word) + L"] -> [" + _host.Text(plan.chosen + trailing) + L"]");
    Note(plan.event, plan.how, { plan.word, plan.chosen }, plan.why);
    _typedWords.Add(plan.chosen);
}

bool TypingSession::PunctuationApplies(wchar_t mark) const
{
    Suggestions current;
    current.word = _bar.word;
    current.middleIsActive = _bar.middleActive;
    current.middleOnlyAddsLetters = _bar.middleOnlyAddsLetters;
    return _bar.Shown() && SuggestionEngine::AppliesOnPunctuation(current, mark);
}

bool TypingSession::SpaceBeforePunctuation(wchar_t mark) const
{
    return _lastCorrection.active && !_lastCorrection.replacement.empty() && _lastCorrection.replacement.back() == L' ' &&
        EngineFor(_typingLanguage).TakesSpaceAfterCorrection(mark);
}

void TypingSession::PunctuationAfterCorrectionDone(const std::wstring &text, wchar_t typedKey)
{
    _lastCorrection.replacement = text;
    _lastCorrection.typedKey = typedKey;
}

TypingSession::AcceptPlan TypingSession::PlanAccept(int index, wchar_t trailing)
{
    AcceptPlan plan;
    if (index < 0 || index > 2 || !_bar.Shown())
        return plan;
    std::wstring replacement;
    switch (index)
    {
    case 0: replacement = _bar.word; break;   // keep what I typed, as-is
    case 1: replacement = _bar.middle; break; // Space: completion or correction
    case 2: replacement = _bar.right; break;  // the right word
    }
    if (replacement.empty())
        return plan; // nothing in that slot to accept

    // Accepting the active middle needs an undo record (an immediate
    // Backspace reverts it); a passive completion or the typed word doesn't.
    plan.isCorrection = index == 1 && _bar.middleActive;
    plan.original = _bar.word;
    plan.learnIfKept = _bar.middleActive && _bar.learnIfKept;
    // A click on the typed word, "keep what I typed", teaches it (the third
    // time: see Learn) when Space would have changed it, as undoing the
    // correction does, or when no list knows it. Not a word Backspace
    // restored - finishing that teaches it already.
    const SuggestionEngine &engine = EngineFor(_typingLanguage);
    bool restored = _keptWord.active && _keptWord.word == plan.original;
    plan.learnNow = index == 0 && !restored && (plan.learnIfKept || engine.IsUnknownWord(plan.original));
    // For the diagnostics file: a click on the typed word keeps it against
    // whatever the middle offered.
    plan.event = index == 0 ? L"keep" : index == 2 ? L"right" : MiddleKind(_bar.middleOnlyAddsLetters, plan.original, _bar.middle);
    plan.offered = index == 0 ? _bar.middle : replacement;
    plan.how = index == 0 && _bar.middleActive ? L"click active" : L"click";
    plan.why = index == 2 ? L"" : _bar.why;
    // The undo record covers the trailing character too: Backspace right
    // after "the," gives back "teh", as after "the " - it undoes what the
    // last key did.
    plan.replacement = replacement + trailing;
    plan.ok = true;
    _host.Debug((plan.isCorrection ? L"Autocorrect: [" : L"AcceptCandidate: [") + _host.Text(plan.original) + L"] -> [" +
        _host.Text(plan.replacement) + L"]");
    return plan;
}

void TypingSession::Accepted(const AcceptPlan &plan)
{
    if (plan.isCorrection)
    {
        _lastCorrection.active = true;
        _lastCorrection.original = plan.original;
        _lastCorrection.replacement = plan.replacement;
        _lastCorrection.typedKey = 0;
        _lastCorrection.learnIfKept = plan.learnIfKept;
        _lastCorrection.event = plan.event;
    }
    Note(plan.event, plan.how, { plan.original, plan.offered }, plan.why);
    _typedWords.Add(plan.replacement);
}

void TypingSession::AcceptFinished(const AcceptPlan &plan, bool ok)
{
    if (ok && plan.learnNow)
        Learn(plan.original);
}

void TypingSession::BeginRevert()
{
    _host.Debug(L"Autocorrect reverted -> [" + _host.Text(_lastCorrection.original) + L"]");
    // Set before the edit: when it runs at once, the refresh it triggers
    // already needs to know (see FollowKeptWord, which also places _undone
    // then).
    _keptWord.active = true;
    _keptWord.word = _lastCorrection.original;
    _keptWord.learn = _lastCorrection.learnIfKept;
    // Without the space or mark after the word.
    std::wstring_view result(_lastCorrection.replacement);
    if (!result.empty() && !CharClasses::IsLetter(result.back()))
        result.remove_suffix(1);
    _undone = {};
    _undone.active = true;
    _undone.typed = _lastCorrection.original;
    _undone.correction = std::wstring(result);
    _revertTyped = _undone.typed;
    _revertCorrection = _undone.correction;
}

void TypingSession::EndRevert(bool ok)
{
    if (!ok)
    {
        _keptWord = {};
        _undone = {};
    }
    else
        Note(L"undo", _lastCorrection.event, { _revertTyped, _revertCorrection });
}
