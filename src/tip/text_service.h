#pragma once

#include <msctf.h>
#include <commctrl.h>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../ui/candidate_window.h"
#include "../prediction/language_detector.h"
#include "../prediction/suggestion_engine.h"

// Tracks the focused document's text context and caret
// position, shows a three-candidate bar anchored to it fed by a real
// prefix-completion engine, and inserts on acceptance.
//
// Candidate layout: left is always the literal word as typed, quoted
// (a click - "keep what I typed"); middle is whatever Space will
// insert - the best dictionary completion if one exists, or (proactively,
// visible *before* Space is pressed, like a phone keyboard) an autocorrect
// suggestion if the word looks like a confident typo and no completion
// applies; right is the second-best completion, when there is one
// (a click, or Ctrl tapped alone). An autocorrection accepted via Space is reversible by
// pressing Backspace immediately afterward - any other keystroke locks it
// in.
//
// Implements ITfThreadMgrEventSink to follow focus as it moves between
// documents/applications, ITfTextEditSink to observe text and selection
// changes in whichever context is currently focused, ITfTextLayoutSink for
// layout-only changes (scrolling), and ITfKeyEventSink to intercept Space
// and Backspace before they reach the host application when relevant.
class TextService
    : public ITfTextInputProcessorEx
    , public ITfThreadMgrEventSink
    , public ITfTextEditSink
    , public ITfTextLayoutSink
    , public ITfKeyEventSink
{
public:
    TextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr *ptim, TfClientId tid) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx
    STDMETHODIMP ActivateEx(ITfThreadMgr *ptim, TfClientId tid, DWORD dwFlags) override;

    // ITfThreadMgrEventSink
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr *pdim) override;
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr *pdim) override;
    STDMETHODIMP OnSetFocus(ITfDocumentMgr *pdimFocus, ITfDocumentMgr *pdimPrevFocus) override;
    STDMETHODIMP OnPushContext(ITfContext *pic) override;
    STDMETHODIMP OnPopContext(ITfContext *pic) override;

    // ITfTextEditSink
    STDMETHODIMP OnEndEdit(ITfContext *pic, TfEditCookie ecReadOnly, ITfEditRecord *pEditRecord) override;

    // ITfTextLayoutSink - fires on scrolling, resizing, and other layout
    // changes that don't go through an edit session, so it's the only way
    // to keep the overlay positioned correctly when the caret didn't move
    // but its on-screen location did.
    STDMETHODIMP OnLayoutChange(ITfContext *pic, TfLayoutCode lcode, ITfContextView *pView) override;

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL fForeground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten) override;
    STDMETHODIMP OnKeyDown(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten) override;
    STDMETHODIMP OnKeyUp(ITfContext *pic, WPARAM wParam, LPARAM lParam, BOOL *pfEaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext *pic, REFGUID rguid, BOOL *pfEaten) override;

private:
    ~TextService();

    void AdviseThreadMgrSink();
    void UnadviseThreadMgrSink();

    // Loads all dictionaries on first real use rather than in the
    // constructor. TSF creates one TextService per activated thread, and
    // as a speech-category service it's activated in every GUI thread of
    // every process (Explorer included) whether or not the user ever types
    // there - loading ~25k words up front each time would make every one of those
    // activations slow and memory-hungry for nothing.
    void EnsureDictionariesLoaded();
    void SetFocusedContext(ITfContext *context);
    void LogCurrentTextContext(ITfContext *pic, TfEditCookie ec);

    // Distinguishes a real text edit from a pure selection/cursor move
    // (arrow keys, mouse click) - both fire OnEndEdit, but only the former
    // should surface suggestions.
    static bool EditChangedText(ITfEditRecord *pEditRecord);

    // Repositions the overlay and, if the caret sits right after a word,
    // populates and shows the candidate bar for it; otherwise hides it.
    // Called from OnEndEdit (has a cookie already) and from
    // RequestOverlayRefresh (grabs its own short-lived one) for triggers
    // that don't carry one - scrolling, window moves.
    void RefreshSuggestions(ITfContext *pic, TfEditCookie ec);
    void RequestOverlayRefresh();

    // Replaces the current word (via the stored range from the last
    // RefreshSuggestions) with candidate `index`, plus a trailing space,
    // and moves the caret past it. index 0 is always the literal typed
    // word itself; 1/2 are the middle/right slots (1 = Space).
    // Accepting index 1 when it's an autocorrect suggestion (not a real
    // completion - see _middleIsAutocorrect) also records the replacement
    // in _lastCorrection so an immediate Backspace can undo it.
    // Both return whether the edit was actually carried out (or queued to
    // run right after the current keystroke) - OnKeyDown only eats the key
    // when it was, so a failed replacement never swallows a keystroke.
    // trailing: what goes after the word - a space, or the punctuation
    // mark whose key applied a correction (see CorrectingPunctuationFor).
    // Used for clicks on the bar; keys go through ApplyKeyAtCaret.
    bool AcceptCandidate(int index, wchar_t trailing = L' ');

    // The word right before the caret and what to suggest for it, read
    // fresh - in the language detected from the text before it, on the
    // keyboard layout in use. caret: the collapsed selection. wordRange
    // (the word's range, for replacing it) is the caller's to release;
    // nullptr when there's no word. False if the text couldn't be read.
    struct WordAtCaret
    {
        std::wstring before;          // up to kContextWindow characters
        bool reachesDocumentStart = false;
        Suggestions suggestions;
        bool german = false;
        ITfRange *wordRange = nullptr;
    };
    bool ReadWordAtCaret(TfEditCookie ec, ITfRange *caret, WordAtCaret &out);

    // What Space, a correcting punctuation mark or a tap of Ctrl does, decided
    // inside the edit session that does it, from the text as it is then -
    // not from the last refresh: keys can arrive before the host reports
    // the text typed just before them (seen in an Electron app: the stale
    // word range was one character off, "gewechsel" -> "g" + "gewechselt"). Space and marks stay the app's keys: only the word
    // is replaced here and the app types trailing itself, so the key survives
    // an edit the app ignores. Returns whether the key must be eaten after
    // all: the host queued the edit, which then adds trailing too.
    enum class KeyAction
    {
        Space,        // apply the middle if it's active
        Punctuation,  // apply the middle if this mark does (AppliesOnPunctuation)
        TakeRight,    // the right-word key: the right word, or nothing at all if there's none
    };
    // lettersTyped: letters typed in a row right before (_lettersInARow).
    bool ApplyKeyAtCaret(KeyAction action, wchar_t trailing, int lettersTyped);
    // Ctrl or Shift tapped on its own, when it's one of the bar's keys
    // (Shortcuts: Ctrl takes the right word by default): every key down goes
    // through the first, the release through the second.
    void NoteKeyForTap(WPARAM vk);
    void TapReleased(ITfContext *pic, WPARAM vk);
    static constexpr ULONGLONG kTapMaxMs = 300;
    // The keep key (Esc): the bar goes, the word stays as typed. True if the
    // bar was showing (the key is eaten then).
    bool KeepTypedWord();
    // Whether any key may be ours at all: TapCorrect running and on, this app
    // not excluded, a prose field. Otherwise every key is the app's alone,
    // as if the text service weren't installed.
    bool KeysAreOurs() const;
    // A punctuation mark typed right after a correction Space applied
    // replaces that space ("the " + "," -> "the,"), as on a phone. False if
    // the edit failed; eatKey: whether the key must be eaten, as above.
    bool PunctuationAfterCorrection(wchar_t mark, bool &eatKey);
    // Whether this key is such a mark right after such a correction.
    bool SpaceBeforePunctuation(WPARAM vk) const;
    // The punctuation mark (SuggestionEngine::IsCorrectingPunctuation) this
    // key produces with the modifiers held right now, on the active
    // keyboard layout - 0 for any other key.
    static wchar_t CorrectingPunctuationFor(WPARAM vk);
    // Whether this key, right now, applies the middle suggestion like
    // Space: a correcting punctuation mark while one is on offer.
    bool PunctuationApplies(WPARAM vk) const;
    bool RevertLastCorrection();
    void ClearPendingCorrection();

    // Learning words (see LearnedWords). Learn adds one to both engines and appends it to the shared
    // file; ReloadLearnedWordsIfChanged picks up what other apps learned or
    // the tray app removed - a shared-memory check per refresh, the file is only
    // read after it changed. FollowKeptWord watches a word the user just got
    // back with Backspace: Space then keeps it rather than correcting it
    // again, and once it's finished (a space or punctuation after it) it's
    // learned, if the correction was one worth learning from.
    void Learn(const std::wstring &word, bool fromUse = false);
    void LoadLearnedWords();
    void ReloadLearnedWordsIfChanged();
    void FollowKeptWord(std::wstring_view textBeforeCaret, Suggestions &suggestions);
    // After FollowKeptWord: an undone word that was edited is finished
    // (a space or mark typed) - the diagnostics file gets what it became.
    void FollowUndoneWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions);
    // The undone word is left behind (caret moved away, focus lost, Esc):
    // recorded as such, with no final word.
    void DropUndoneWord(const wchar_t *how);
    // Learning from use: a word no list knows, finished (a space or
    // punctuation after it) without anything changing it, counted per app;
    // the SuggestionEngine::kTimesTypedToLearn-th time it's learned. Counts
    // stay in memory - unknown words the user types are never written
    // anywhere until they're learned (and then listed in the tray).
    void NoticeFinishedWord(std::wstring_view textBeforeCaret, const Suggestions &suggestions,
        const SuggestionEngine &engine);
    // Ctrl+Z right after a key taught a word takes it back - one keep less,
    // in both engines and in the file (LearnedWords::TakeBackLine); the app
    // undoes its own edit as usual, the key isn't eaten.
    void Unlearn(const std::wstring &word);

    // One line in the local diagnostics file (common/diagnostics.h), with
    // the language of the last refresh; nothing while the switch is off.
    // Events: correct, complete, casing (the middle applied: how, typed,
    // result), right (the right word taken), keep (a click on the typed
    // word), undo (Backspace after a correction), esc, learn, unlearn. how
    // is free text (space, click, mark ,); every word is masked unless it's
    // a plain word (Diagnostics::Masked) - never a password.
    // detail is written as it is, after the words (a rule's name, never
    // typed text).
    void Note(const wchar_t *event, std::wstring_view how, std::initializer_list<std::wstring_view> words,
        std::wstring_view detail = {}) const;

    // Esc on the popup, and text put in by pasting: the word at the caret
    // is left alone - no popup, Space and punctuation just go in,
    // nothing is learned or counted - until it changes (typing on, or
    // finishing it). FollowDismissedWord says whether the word a refresh
    // found is still that word.
    void DismissCurrentWord();
    bool FollowDismissedWord(const Suggestions &suggestions);
    // Whether the word at the caret got more than one letter more than
    // keys were typed for it since the last refresh - so it came some other
    // way: pasted, the app's own autocomplete, undo. One letter of slack:
    // a host can report a key late. Updates what the next call compares
    // with.
    bool ArrivedUntyped(const std::wstring &word);

    // Requests a read/write edit session, synchronously if the host allows
    // it, otherwise as soon as it can (see the implementation for why
    // Chromium-based hosts need the latter). Returns S_OK if it already
    // ran, TF_S_ASYNC if it's queued, or a failure code. queued, if given,
    // is set before a queued session can run.
    HRESULT RequestWriteSession(ITfContext *pic, ITfEditSession *session, const wchar_t *what, bool *queued = nullptr);

    // Text replaced in steps, each in an edit session of its own: one
    // character deleted per step, from the end, then the new text in one.
    // A range replaced at once reaches a browser's editor as "delete this
    // range" + "insert", and Slate (Discord) deletes one character whatever
    // the range says: "haus" -> "hauHaus". Single-character deletions and an
    // insertion at the caret are what every editor gets right.
    struct StepwiseReplace;
    // Runs the remaining steps: synchronously while the host grants that;
    // once a session is queued, each step queues the next from inside its
    // own, so they still run in order. Returns whether a step was queued.
    bool RunSteps(const std::shared_ptr<StepwiseReplace> &steps);

    // TSF's OnLayoutChange fires for content-layout changes (scrolling,
    // reflow) but not for the host window itself moving on screen. We're
    // in-process with that window, so catching WM_WINDOWPOSCHANGED directly
    // is the reliable way to cover that case - but the window can belong to
    // a different thread than the one TSF calls us on even within the same
    // process (observed with modern Notepad), and SetWindowSubclass silently
    // fails cross-thread since it's really just a window-procedure swap.
    // WatchHostWindow picks whichever mechanism is actually legal: same
    // thread uses SetWindowSubclass, different thread falls back to a
    // WH_CALLWNDPROC hook installed on that specific thread (hooks work
    // cross-thread within a process, since the hook procedure just needs to
    // live in a DLL already mapped there, which ours is).
    //
    // The same watch hides the bar when the window loses activation, and a
    // WH_MOUSE hook on that thread hides it on any click outside it: a
    // click on a button may change the page with no edit and no focus change
    // reaching us (a web app replacing a field with another of the same
    // kind), and then nothing else would ever take the bar away. Thread
    // hooks in our own process, no other process is touched.
    void WatchHostWindow(HWND hwnd);
    void UnwatchHostWindow();
    void WatchMouse(DWORD threadId);
    static LRESULT CALLBACK MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam);

    // True if hwnd's rect genuinely differs from the last known one (and
    // updates it) - WM_WINDOWPOSCHANGED also fires for pure z-order/
    // activation changes, which Windows doesn't reliably flag via
    // SWP_NOMOVE/SWP_NOSIZE, so comparing real coordinates is what actually
    // filters those out. See the caller sites for why this matters.
    bool IsRealMoveOrResize(HWND hwnd);
    static LRESULT CALLBACK HostWindowSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
    static LRESULT CALLBACK WindowPosHookProc(int nCode, WPARAM wParam, LPARAM lParam);

    LONG _refCount;

    ITfThreadMgr *_threadMgr;
    TfClientId _clientId;
    DWORD _threadMgrEventSinkCookie;

    // The text context currently in focus, and the cookies for the sinks
    // we've advised on it. All cleared together whenever focus moves away.
    ITfContext *_focusedContext;
    DWORD _textEditSinkCookie;
    DWORD _textLayoutSinkCookie;

    // The word currently being typed (if any) and the exact TSF range it
    // occupies, kept alive across edit sessions - TSF ranges are
    // persistent position-trackers, valid to reuse in a later session's
    // edit cookie, which is what AcceptCandidate does.
    std::wstring _currentWord;
    ITfRange *_currentWordRange;

    // What the middle/right slots currently show, refreshed alongside
    // _currentWord - AcceptCandidate inserts whichever of these was picked,
    // so the UI and the insertion never disagree about what they mean.
    // _middleIsAutocorrect (despite the name - kept to avoid a larger
    // rename) means "is the middle slot active": Space applies it and it's
    // shown highlighted. True for autocorrect/capitalization always, and
    // for a plain completion only when the typed word isn't already a
    // complete word on its own (see RefreshSuggestions) - false otherwise,
    // meaning the suggestion is passive/click-only. RefreshSuggestions
    // decides all of this once per refresh, so nothing downstream needs to
    // re-derive it.
    std::wstring _middleSuggestion;
    bool _middleIsAutocorrect = false;
    std::wstring _rightSuggestion;

    // English and German are two complete, parallel sets of
    // dictionary/autocorrector/names data - never merged, never both
    // active at once. Which one RefreshSuggestions uses each call is
    // detected from the text before the caret (_detector), starting from
    // LanguageState::Read(), the choice in PredictiveInputTray's
    // tray-icon menu - not from the active TSF keyboard layout (deliberate,
    // so a bilingual user doesn't have to switch OS keyboard layout just to
    // switch which language they're typing; with detection, mostly not even
    // the tray). Everything about what to
    // suggest lives in SuggestionEngine (src/prediction), tested by tests/.
    SuggestionEngine _english;
    SuggestionEngine _german;
    // Which of the two the text before the caret is written in - the tray's
    // language is only the starting point (see language_detector.h). Built
    // on the engines' word lists, so declared after them.
    LanguageDetector _detector{ _english.GetPredictor().GetDictionary(), _german.GetPredictor().GetDictionary() };
    // What the detector goes by: the words finished by typing, and the ones
    // a correction, completion or click put in their place. Pasted text and
    // text already in a field never get here.
    TypedWords _typedWords;
    // Whether the word at the caret at the last refresh came by keys (not
    // pasted, not dismissed) - NoticeFinishedWord adds it once it's done.
    bool _lastWordTyped = false;
    // The language the last refresh used.
    bool _typingGerman = false;
    // The Windows keyboard layout both engines' adjacent-key typo costs
    // were last built from (RefreshSuggestions follows changes).
    HKL _keyboardLayout = nullptr;
    // Whether the last refresh was in a prose field (see IsProseField in
    // text_service.cpp) - only to log when that changes.
    bool _inProseField = true;

    bool _dictionariesLoaded = false;

    // The words the user taught, shared by both engines (see Learn), and
    // the version of the file they were read from
    // (LanguageState::LearnedWordsVersion).
    LearnedWords _learnedWords;
    long _learnedWordsVersion = -1;
    // The user's shortcuts file (text_shortcuts.h), read with the learned
    // words, and whether the tray has shortcuts on (checked per refresh, a
    // shared-memory read).
    UserShortcuts _userShortcuts;
    bool _shortcutsOn = false;
    // From the last refresh: whether keeping _currentWord as typed teaches
    // it (Suggestions::learnIfKept).
    bool _learnIfKept = false;
    // From the last refresh: whether the middle is a completion
    // (Suggestions::middleOnlyAddsLetters).
    bool _middleOnlyAddsLetters = false;
    // From the last refresh: Suggestions::why, for the diagnostics file.
    const wchar_t *_middleWhy = L"";
    // For NoticeFinishedWord: the word at the caret at the last refresh,
    // whether finishing it as it is would count, and the counts so far.
    std::wstring _lastWordAtCaret;
    bool _lastWordCounts = false;
    std::unordered_map<std::wstring, int> _timesTypedUnknown;
    // The word an immediate Backspace just restored, until it's finished
    // or edited (see FollowKeptWord).
    struct
    {
        bool active = false;
        std::wstring word;
        bool learn = false;
    } _keptWord;
    // For the diagnostics file: the last undone correction, until what
    // became of the word is known - kept as typed, edited into another
    // word, or left behind (FollowUndoneWord, DropUndoneWord).
    struct
    {
        bool active = false;
        std::wstring typed;
        std::wstring correction;
        // The end of the text before the word's place (the first refresh
        // after the undo): a word finished elsewhere leaves it behind.
        bool placed = false;
        std::wstring prefix;
    } _undone;
    static constexpr size_t kUndonePrefixChars = 24;
    // The word the last key taught (Learn), for Ctrl+Z right after it; any
    // other key clears it.
    std::wstring _justLearned;
    // The word Esc or a paste dismissed (DismissCurrentWord); empty if none.
    std::wstring _dismissedWord;
    // The last key was Ctrl+V or Shift+Insert: the word the text it puts in
    // ends in was pasted, not typed, and is dismissed - until the next key.
    bool _pasting = false;
    // For ArrivedUntyped: the word at the caret at the last refresh,
    // whether that's known (not right after the caret moved), and how many
    // keys that type part of a word were pressed and haven't shown up in
    // it yet.
    std::wstring _typingBaseline;
    bool _typingBaselineKnown = false;
    int _wordKeysPending = 0;
    // Letters typed in a row since the last key that ends a word, moves the
    // caret or does anything else (0: not known). A word at the caret
    // shorter than that when Space comes means the app's text is behind
    // what was typed (MarkText): nothing is replaced then (ApplyKeyAtCaret).
    int _lettersInARow = 0;
    // The last key typed something, and no click, focus change or Esc came
    // after it: only then may a layout refresh open the bar. (Not "text
    // changed": Chromium doesn't report typing that way reliably.) The mouse hook can run on another thread.
    std::atomic<bool> _typing{ false };
    // A mouse button went down outside the bar, and no key has typed since:
    // whatever a host reports now, no bar.
    std::atomic<bool> _clickedSinceKey{ false };

    // The most recent autocorrection, kept only long enough for an
    // *immediate* Backspace to undo it - any other keystroke clears this
    // (see ClearPendingCorrection). No range: what we wrote is found again
    // by its text right before the caret when it's needed (RangeBeforeCaret
    // - a range held across edits drifts in a browser). typedKey is the character the app typed after the word
    // (0 if we wrote it), which goes when the word is replaced back.
    struct
    {
        bool active = false;
        std::wstring original;
        // What's there now, the trailing space or mark included ("the ").
        std::wstring replacement;
        wchar_t typedKey = 0;
        bool learnIfKept = false;
        // What it was, for the diagnostics file's "undo" line (MiddleKind).
        const wchar_t *event = L"";
    } _lastCorrection;

    // During an edit for Space or a mark: the app types that key next, so
    // the word at the caret is finished, whatever a refresh would read.
    bool _keyFollows = false;

    // The text before the caret as each of our own steps left it (see
    // StepwiseReplace). A browser reports those states back one by one,
    // after the fact: a refresh that reads one of them is an echo of our
    // edit, not typing, and changes nothing. The last step's own refresh
    // is the one to act on (_ownEditSync).
    std::vector<std::wstring> _ownEditStates;
    ULONGLONG _ownEditTick = 0;
    bool _ownEditSync = false;
    static constexpr ULONGLONG kOwnEditEchoMs = 2000;
    void NoteOwnEdit(TfEditCookie ec, const StepwiseReplace &steps);
    bool IsOwnEditEcho(const std::wstring &before) const;
    bool OwnEditWindowOpen() const;

    // VK_SPACE/VK_BACK and the like eaten by OnKeyDown, remembered so the
    // matching OnKeyUp/OnTestKeyUp gets eaten too - checking _currentWord
    // or _lastCorrection there wouldn't work since OnKeyDown already
    // mutates both by the time KeyUp arrives.
    WPARAM _pendingEatenVk = 0;

    // Hosts that drive ITfKeystrokeMgr themselves in the documented order
    // (Firefox) call OnKeyDown only for a key OnTestKeyDown ate; the TSF
    // hook other hosts rely on calls it either way. A test whose key never
    // reached OnKeyDown, twice in a row, marks such a host: from then on
    // OnTestKeyDown claims every key and OnKeyDown decides as everywhere
    // else - a key it doesn't eat goes to the app as usual. Only in Mozilla
    // windows (_mozillaHost): elsewhere a claimed key reaches the window as
    // VK_PROCESSKEY and its character is lost - an IMM32 host behind the
    // TSF hook can look the same to the two-test check.
    bool _keyDownOnlyWhenTestEats = false;
    bool _mozillaHost = false;
    bool _testAwaitingKeyDown = false;
    WPARAM _testedVk = 0;
    LPARAM _testedLParam = 0;
    int _testsWithoutKeyDown = 0;

    // Ctrl or Shift (vk) is down and no other key has been pressed since
    // (NoteKeyForTap).
    struct Tap
    {
        bool down = false;
        UINT vk = 0;
        ULONGLONG since = 0;
    };
    Tap _tap;

    // The host window currently watched for WM_WINDOWPOSCHANGED, if any,
    // and which mechanism is watching it.
    HWND _watchedHwnd;
    bool _usingSubclass;
    HHOOK _windowPosHook;
    DWORD _hookedThreadId;
    HHOOK _mouseHook = nullptr;
    DWORD _mouseHookThreadId = 0;

    // The host window's rect the last time it genuinely moved/resized.
    // WM_WINDOWPOSCHANGED also fires for pure z-order/activation changes
    // (see IsRealMoveOrResize's comment in text_service.cpp) - Windows
    // doesn't reliably mark those with SWP_NOMOVE/SWP_NOSIZE, so comparing
    // real coordinates against this is what actually filters them out.
    RECT _lastKnownHostRect{};
    bool _haveLastKnownHostRect = false;

    CandidateWindow _caretOverlay;
};
