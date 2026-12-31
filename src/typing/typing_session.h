#pragma once

#include <array>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

#include "keyboard_layout.h"
#include "language_detector.h"
#include "languages.h"
#include "learned_words.h"
#include "suggestion_engine.h"
#include "text_shortcuts.h"

// What the system around a TypingSession provides: files, settings and
// the diagnostics file. Each front end (a text service, an input method
// engine) implements it once.
class TypingHost
{
public:
    virtual ~TypingHost() = default;

    // The settings that change while typing, each asked where it's needed
    // (several times per key: each read must be cheap). The language
    // chosen, the languages written (Languages::Bit each; chosen always
    // takes part), and whether the language is detected from the text.
    struct LanguageChoice
    {
        Languages::Language chosen = Languages::Language::English;
        unsigned languages = Languages::Bit(Languages::Language::English);
        bool autoDetect = true;
        // Words of Hindi in Latin letters are left as typed.
        bool hinglish = false;
        // A word typed small at the start of a sentence gets a capital.
        bool sentenceStarts = true;
        // The spelling offered in the languages that have two.
        Languages::Spelling spelling = Languages::Spelling::Both;
    };
    virtual LanguageChoice ReadLanguageChoice() = 0;
    // Changes whenever the learned words or the shortcuts file change.
    virtual long LearnedWordsVersion() = 0;
    virtual bool ShortcutsOn() = 0;

    // The word lists' folder, ending in a path separator.
    virtual std::wstring DictionaryFolder() = 0;
    // The learned-words file and the user's shortcuts file as they are now
    // (UTF-8); empty if there is none, or none may be read here.
    virtual std::string ReadLearnedWords() = 0;
    virtual std::string ReadShortcuts() = 0;
    // Lines for the learned-words file (LearnedWords::Line), and a word
    // taken back. Must not wait on the key path.
    virtual void SaveLearnedLines(std::string lines) = 0;
    virtual void SaveTakeBack(std::wstring word) = 0;

    // One line in the local diagnostics file, if there is one: the event,
    // how, the words as typed (the host masks them), a detail.
    virtual void Record(const wchar_t *language, const wchar_t *event, std::wstring_view how,
        std::span<const std::wstring_view> words, std::wstring_view detail)
    {
        (void)language; (void)event; (void)how; (void)words; (void)detail;
    }
    // A debug log line, and typed text inside one (Text may keep only the
    // length).
    virtual void Debug(const std::wstring &message) { (void)message; }
    virtual std::wstring Text(std::wstring_view text) { return L"<" + std::to_wstring(text.size()) + L" chars>"; }
    // Loading word lists is about to take a moment (not a slow key).
    virtual void LoadingWordLists() {}
};

// Everything a front end decides about typing, whatever system it runs on:
// which word the bar shows and what Space, a mark, the right-word key, Esc,
// a click and Backspace do with it; learning words; the language. The
// front end reads the text before the caret, draws the bar, replaces text
// and maps its keys; what to do is asked here, and what was done told
// back. Only the latest text is ever acted on: a key reads the text again
// (Read) at the moment it's handled.
class TypingSession
{
public:
    using Language = Languages::Language;

    explicit TypingSession(TypingHost &host);
    TypingSession(const TypingSession &) = delete;
    TypingSession &operator=(const TypingSession &) = delete;

    // Word lists: loaded on first real use, not at start.
    void EnsureDictionariesLoaded();
    // The learned words and shortcuts, if their files changed.
    void ReloadLearnedWordsIfChanged();
    // The keyboard in use, for the adjacent-key typo costs.
    void SetKeyboardLayout(const KeyboardLayout &layout);

    // The word right before the caret and what to suggest for it, from up
    // to kContextChars characters before the caret. reachesStart: those
    // characters start at the document's start.
    struct WordAtCaret
    {
        std::wstring before;
        bool reachesStart = false;
        Suggestions suggestions;
        Language language = Language::English;
    };
    static constexpr size_t kContextChars = 64;
    WordAtCaret Read(std::wstring before, bool reachesStart);

    // A refresh after the text changed: follows the word at the caret
    // (restored, dismissed, pasted, finished, learned) and returns what the
    // bar shows - nothing when its word is empty.
    Suggestions Refresh(const WordAtCaret &at);

    // What the bar shows, from the last ShowBar.
    struct Bar
    {
        std::wstring word;
        std::wstring middle;
        // Space applies the middle (shown highlighted).
        bool middleActive = false;
        std::wstring right;
        bool learnIfKept = false;
        bool middleOnlyAddsLetters = false;
        const wchar_t *why = L"";
        bool Shown() const { return !word.empty(); }
        // Drawn the other way round then: the typed word on the right.
        bool RightToLeft() const { return Languages::IsRightToLeft(word); }
    };
    const Bar &CurrentBar() const { return _bar; }
    void ShowBar(const Suggestions &suggestions);
    void ClearBar() { _bar = Bar{}; }

    // The text changed under our own edit, with the app's key still to
    // come (the word is finished then).
    void KeyFollows();
    // Off, or not a prose field: as if nothing were installed.
    void Inactive();
    // Focus moved to another field or app.
    void FocusChanged();
    // The caret moved or a selection changed, with no text change;
    // wordAtCaret is the word right before the caret now (empty if none or
    // a selection).
    void SelectionOnly(const std::wstring &wordAtCaret);
    // The text before the caret couldn't be read, or is a selection.
    void SelectionUnreadable() { _typingBaselineKnown = false; }

    // A key going down, before anything else is done with it. kind: 1 a
    // character that's part of a word, -1 another character (space, mark,
    // Enter, Backspace), 0 none (arrows, shortcuts). letter: it types a
    // letter or digit; deadKey: it types nothing yet (an accent). undo: the
    // app's undo shortcut; paste: a paste shortcut. Returns the letters
    // typed in a row before this key.
    struct Key
    {
        int kind = 0;
        bool letter = false;
        bool deadKey = false;
        bool undo = false;
        bool paste = false;
    };
    int NoteKey(const Key &key);
    // Letters typed in a row so far; a click elsewhere starts again.
    int LettersInARow() const { return _lettersInARow; }
    void ClickedAway() { _lettersInARow = 0; }

    // What Space, a correcting mark or the right-word key does, planned on
    // the text read at that moment (Read). apply false: the word stays.
    enum class KeyAction
    {
        Space,
        Punctuation,
        TakeRight,
    };
    struct KeyPlan
    {
        bool apply = false;
        std::wstring word;
        std::wstring chosen;
        bool learnIfKept = false;
        const wchar_t *event = L"";
        const wchar_t *why = L"";
        std::wstring how;
    };
    // textIsEarlier: the text read is an earlier state of what was typed
    // (TextIsBehindTypedKeys), so the word at the caret is not the one the
    // key ends.
    KeyPlan PlanKey(KeyAction action, wchar_t trailing, int lettersTyped, const WordAtCaret &at, bool textIsEarlier = false);
    // The plan was carried out: the word became chosen + trailing; keyTyped:
    // the app typed trailing itself after our edit.
    void KeyApplied(const KeyPlan &plan, wchar_t trailing, bool keyTyped);

    // Whether a mark (SuggestionEngine::IsCorrectingPunctuation, 0 for none)
    // applies the bar's middle now, like Space.
    bool PunctuationApplies(wchar_t mark) const;
    // Whether a mark typed now takes the place of the space a correction
    // just added ("the " + "," -> "the,").
    bool SpaceBeforePunctuation(wchar_t mark) const;

    // A click on a slot of the bar (0 the typed word, 1 the middle, 2 the
    // right), planned on the last refresh.
    struct AcceptPlan
    {
        bool ok = false;
        std::wstring original;
        // With the trailing character.
        std::wstring replacement;
        bool isCorrection = false;
        bool learnIfKept = false;
        bool learnNow = false;
        const wchar_t *event = L"";
        const wchar_t *why = L"";
        std::wstring offered;
        std::wstring how;
    };
    AcceptPlan PlanAccept(int index, wchar_t trailing = L' ');
    // Edited: the word became plan.replacement.
    void Accepted(const AcceptPlan &plan);
    // After the edit, whether it ran or is still queued (ok).
    void AcceptFinished(const AcceptPlan &plan, bool ok);

    // The last correction, which an immediate Backspace takes back.
    struct Correction
    {
        bool active = false;
        std::wstring original;
        // What's there now, the trailing space or mark included ("the ").
        std::wstring replacement;
        // The character the app typed after the word (0 if we wrote it).
        wchar_t typedKey = 0;
        bool learnIfKept = false;
        const wchar_t *event = L"";
    };
    const Correction &LastCorrection() const { return _lastCorrection; }
    void ClearPendingCorrection() { _lastCorrection = Correction{}; }
    // Backspace right after a correction: replace LastCorrection().replacement
    // (or it without its last character, if the app hasn't shown that yet)
    // before the caret with original. Begin before the edit, End after.
    void BeginRevert();
    void EndRevert(bool ok);
    // A mark after a correction's space (SpaceBeforePunctuation): what's
    // there now and what it becomes, and after the edit what was written.
    void PunctuationAfterCorrectionDone(const std::wstring &text, wchar_t typedKey);

    // Esc: the bar goes and the word stays as typed. Returns whether a
    // word was on the bar.
    bool KeepTypedWord();
    // Esc or a paste: the word at the caret is left alone until it changes.
    void DismissCurrentWord();

    // Learning a word (kept once more, or typed often enough), and taking
    // the last one back (the app's undo right after).
    void Learn(const std::wstring &word, bool fromUse = false);
    void Unlearn(const std::wstring &word);

    // The language the last refresh used.
    Language TypingLanguage() const { return _typingLanguage; }
    const SuggestionEngine &EngineFor(Language language) const;

    // A line in the diagnostics file, in the language of the last refresh.
    void Note(const wchar_t *event, std::wstring_view how, std::initializer_list<std::wstring_view> words,
        std::wstring_view detail = {}) const;

private:
    void EnsureLoaded(Language language);
    void LoadEngine(Language language);
    SuggestionEngine &EngineFor(Language language);
    // The lists of the languages written (Bit each), for each other's
    // engines (SuggestionEngine::SetWrittenLanguages), and the chosen one's
    // engine for the detected ones (SetMainLanguage).
    void ShareWrittenLanguages(unsigned languages, Language chosen);
    unsigned _writtenLanguages = 0;
    Language _mainLanguage = Language::English;
    void LoadLearnedWords();
    template <typename F> void ForEachEngine(F f)
    {
        for (SuggestionEngine &engine : _engines)
            f(engine);
    }
    bool ArrivedUntyped(const std::wstring &word);
    bool FollowDismissedWord(const Suggestions &suggestions);
    void FollowKeptWord(std::wstring_view textBeforeCaret, Suggestions &suggestions);
    void FollowUndoneWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions);
    void DropUndoneWord(const wchar_t *how);
    void NoticeFinishedWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions,
        const SuggestionEngine &engine);

    TypingHost &_host;
    // Whether the last Read detected the language.
    bool _autoDetect = true;

    std::array<SuggestionEngine, Languages::kCount> _engines;
    std::array<bool, Languages::kCount> _loaded = {};
    bool _dictionariesLoaded = false;
    KeyboardLayout _keyboardLayout;
    bool _haveKeyboardLayout = false;
    LanguageDetector _detector;
    // The words finished by typing, and the ones our edits put in their
    // place: what the language detector goes by.
    TypedWords _typedWords;
    Language _typingLanguage = Language::English;

    LearnedWords _learnedWords;
    long _learnedWordsVersion = -1;
    UserShortcuts _userShortcuts;
    bool _shortcutsOn = false;
    // LanguageChoice::sentenceStarts as the engines have it.
    void CapitalizeSentenceStarts(bool on);
    bool _sentenceStarts = true;
    // LanguageChoice::hinglish as the engines have it, and its words, read
    // the first time it's on.
    void KeepHinglish(bool on);
    bool _hinglishOn = false;
    SuggestionEngine::KeptWords _hinglishWords;
    // LanguageChoice::spelling as the engines have it, and each language's
    // pairs, read the first time one is preferred.
    void PreferSpelling(Languages::Spelling spelling);
    void SpellAsPreferred(Language language);
    Languages::Spelling _spelling = Languages::Spelling::Both;
    std::array<SuggestionEngine::SpellingPairs, Languages::kCount> _spellingPairs;

    Bar _bar;

    // Whether the word at the caret at the last refresh came by keys.
    bool _lastWordTyped = false;
    // The word at the caret at the last refresh, whether finishing it as it
    // is would count, and the counts so far (NoticeFinishedWord).
    std::wstring _lastWordAtCaret;
    bool _lastWordCounts = false;
    std::unordered_map<std::wstring, int> _timesTypedUnknown;

    // The word an immediate Backspace just restored, until it's finished
    // or edited (FollowKeptWord).
    struct
    {
        bool active = false;
        std::wstring word;
        bool learn = false;
    } _keptWord;
    // For the diagnostics file: the last undone correction, until what
    // became of the word is known.
    struct
    {
        bool active = false;
        std::wstring typed;
        std::wstring correction;
        bool placed = false;
        std::wstring prefix;
    } _undone;
    static constexpr size_t kUndonePrefixChars = 24;
    // What BeginRevert takes back, for EndRevert's line.
    std::wstring _revertTyped;
    std::wstring _revertCorrection;

    // The word the last key taught, for the app's undo right after it.
    std::wstring _justLearned;
    // The word Esc or a paste dismissed; empty if none.
    std::wstring _dismissedWord;
    // The last key was a paste shortcut.
    bool _pasting = false;
    // For ArrivedUntyped: the word at the caret at the last refresh,
    // whether that's known, and the word keys not yet seen in it.
    std::wstring _typingBaseline;
    bool _typingBaselineKnown = false;
    int _wordKeysPending = 0;
    // Letters typed in a row since the last key that ends a word.
    int _lettersInARow = 0;

    Correction _lastCorrection;
};
