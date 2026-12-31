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

#include "../common/module_contract.h"
#include "../ui/candidate_window.h"
#include "../typing/typing_session.h"
#include "../typing/app_lag.h"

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
    // host: the loader (common/module_contract.h), for as long as this lives.
    explicit TextService(const ModuleContract::Host *host);

    // Whether another version may take over right now: no word under way, no
    // edit pending, nothing to undo, no call of ours on this thread's stack.
    bool IsQuiet() const;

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

    // Tells the loader when the tray says another version is installed.
    void NoticeOtherVersion();
    const ModuleContract::Host *_loader;

    void AdviseThreadMgrSink();
    void UnadviseThreadMgrSink();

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
    // completion - see TypingSession::Bar::middleActive) also records the
    // replacement as the last correction, so an immediate Backspace can
    // undo it.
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
    struct WordAtCaret : TypingSession::WordAtCaret
    {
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
    using KeyAction = TypingSession::KeyAction;
    // lettersTyped: letters typed in a row right before (TypingSession::NoteKey).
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
    // Whether the emergency brake holds in this app (Brake). The first call
    // after such a pause forgets what was typed before it.
    bool SteppedAside();
    bool _steppedAside = false;
    // Whatever word, range and keys were followed: not any more.
    void ForgetTyping();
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

    // Esc on the popup, and text put in by pasting: the word at the caret
    // is left alone - no popup, Space and punctuation just go in,
    // nothing is learned or counted - until it changes (typing on, or
    // finishing it).
    void DismissCurrentWord();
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

    // Mozilla windows: the replacement as keys, Backspaces and characters,
    // posted to the window. Gecko hands an edit from a text service to the
    // page as a composition, even a bare deletion, and the editors there each
    // get those wrong in a way of their own: Slate keeps parts of the old
    // word, Lexical loses the new one. Keys they all get right. Posted
    // messages come before keys still waiting in the queue, so nothing typed
    // meanwhile gets in between.
    bool TypeInstead(TfEditCookie ec, const StepwiseReplace &steps, size_t backspaces, const std::wstring &text);
    static bool CanTypeInstead();
    // The characters typed in a row, as far as they are certain: a page
    // that is busy reports its text several keys late, and Backspaces sent
    // for an old word would delete what was typed since. TextHasTypedKeys:
    // the text before the caret already ends in them.
    void NoteTypedCharacter(WPARAM vk, LPARAM lParam, bool types);
    // A word just typed was replaced by chosen: from now on the typed
    // characters read as written. keyTyped: the key's own character is
    // already their last; otherwise trailing was written with the word.
    void NoteTypedWordReplaced(const std::wstring &word, const std::wstring &chosen, bool keyTyped, wchar_t trailing);
    std::wstring _typedTail;
    std::wstring _typedTailBeforeKey;
    // For the diagnostics file, whether the app kept up: a key it took out
    // of its queue long after it was typed (keywait), typed keys it showed
    // late (textwait). No text in either line.
    void NoteKeyWait();
    void NoteTextReported(const std::wstring &before);
    AppLag::Unreported _unreported;
    // The pace of a window whose late words are typed again (ApplyLateKeys):
    // how many keys it can be sent.
    AppLag::Pace _pace;
    // Keys of the last TypeInstead still on their way, for its pace.
    size_t _ownEditKeys = 0;
    void NoteOwnKeysShown(const std::wstring &before);
    bool IsOwnEditState(const std::wstring &before, const std::wstring &state) const;
    AppLag::Sparse _keyWaitLines;
    AppLag::Sparse _textWaitLines;
    // What was before the caret when it was last read.
    std::wstring _seenBefore;
    // Posts the keys that turn state, the text before the caret, into state
    // without its last backspaces characters plus text.
    bool PostTyping(std::wstring state, bool wholeWindow, size_t backspaces, const std::wstring &text);
    // Space or a mark typed while the page's text was behind: decided once
    // the text has every typed key, together with what was typed after it.
    struct LateKey
    {
        TypingSession::KeyAction action;
        wchar_t trailing;
        int lettersTyped;
        size_t typedAfter;
        ULONGLONG since;
    };
    std::vector<LateKey> _lateKeys;
    void NoteLateKey(TypingSession::KeyAction action, wchar_t trailing, int lettersTyped);
    // Returns whether keys were posted: the text is about to change again.
    bool ApplyLateKeys(const WordAtCaret &at);
    // The app hasn't reported all keys of the last TypeInstead yet.
    bool OwnKeysOnTheirWay(TfEditCookie ec, ITfContext *pic);
    // In the lParam of our own Backspaces: a bit Windows leaves unused.
    static constexpr LPARAM kOwnKeyMark = 1 << 26;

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

    // The TSF range of the word the bar shows, kept across edit sessions -
    // a click on the bar finds the word by its text first and falls back
    // to this (AcceptCandidate). What the bar shows is _session's.
    ITfRange *_currentWordRange;

    // The Windows keyboard layout the engines' adjacent-key typo costs
    // were last built from (ReadWordAtCaret follows changes).
    HKL _keyboardLayout = nullptr;
    // Whether the last refresh was in a prose field (see IsProseField in
    // text_service.cpp).
    bool _inProseField = true;

    // Everything decided about typing - which word the bar shows, what
    // each key does with it, learning words, the language - is the same on
    // every system (src/typing); this class reads the text, draws the bar
    // and edits. Host is what TypingSession asks of Windows: the tray's
    // shared memory, the files, the diagnostics file.
    struct Host;
    std::unique_ptr<Host> _host;
    TypingSession _session;

    // The last key typed something, and no click, focus change or Esc came
    // after it: only then may a layout refresh open the bar. (Not "text
    // changed": Chromium doesn't report typing that way reliably.) The mouse hook can run on another thread.
    std::atomic<bool> _typing{ false };
    // A mouse button went down outside the bar, and no key has typed since:
    // whatever a host reports now, no bar.
    std::atomic<bool> _clickedSinceKey{ false };

    // During an edit for Space or a mark: the app types that key next, so
    // the word at the caret is finished, whatever a refresh would read.
    bool _keyFollows = false;

    // The text before the caret as each of our own steps left it (see
    // StepwiseReplace). A browser reports those states back one by one,
    // after the fact: a refresh that reads one of them is an echo of our
    // edit, not typing, and changes nothing. The last step's own refresh
    // is the one to act on (_ownEditSync).
    std::vector<std::wstring> _ownEditStates;
    // From a text longer than the window read before the caret: the states
    // are only its end. And the text once all typed keys have arrived.
    bool _ownEditStatesAreEnds = false;
    std::wstring _ownEditFinal;
    // Typed (TypeInstead), and no key pressed since: every state but the
    // last one is an echo, however the page shows an empty field.
    bool _ownEditTyped = false;
    bool _keySinceOwnEdit = false;
    ULONGLONG _ownEditTick = 0;
    bool _ownEditSync = false;
    static constexpr ULONGLONG kOwnEditEchoMs = 2000;
    void NoteOwnEdit(TfEditCookie ec, const StepwiseReplace &steps);
    bool IsOwnEditEcho(const std::wstring &before) const;
    bool OwnEditWindowOpen() const;

    // VK_SPACE/VK_BACK and the like eaten by OnKeyDown, remembered so the
    // matching OnKeyUp/OnTestKeyUp gets eaten too - checking the bar or
    // the last correction there wouldn't work since OnKeyDown already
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
