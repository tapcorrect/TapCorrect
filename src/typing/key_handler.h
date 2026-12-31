#pragma once

#include <string>
#include <string_view>

#include "typing_session.h"

// A text field as an input method sees it on Linux and the Mac (IBus,
// Fcitx, InputMethodKit): the text before the caret can be read, and text
// right before the caret replaced. The front end implements it for the
// field in focus.
class TextField
{
public:
    virtual ~TextField() = default;
    // Whether TapCorrect works here now: on, and a field for prose (not a
    // password, a URL, a number).
    virtual bool Active() = 0;
    // The text right before the caret, at most `chars` UTF-16 units of it;
    // reachesStart: it starts at the start of the field. False if the field
    // can't tell (no caret, a selection, not supported).
    virtual bool TextBeforeCaret(size_t chars, std::wstring &text, bool &reachesStart) = 0;
    // Replaces the `count` UTF-16 units right before the caret with text;
    // the caret ends up after it. hidden: that many more characters right
    // after the caret go too, characters written there that the field
    // doesn't report (LibreOffice leaves the blanks at the end of a
    // paragraph out of the text it reports, the caret before them); only
    // when nothing is reported after the caret.
    virtual bool ReplaceBeforeCaret(size_t count, const std::wstring &text, size_t hidden = 0) = 0;
    // Whether the app deletes a character on Backspace even when the key was
    // eaten (Chromium on the Mac passes it on to the page). Giving back a
    // word then writes one character more and leaves the key to the app.
    virtual bool BackspaceReachesApp() { return false; }
    // The bar with these words (TypingSession::Bar), or none.
    virtual void ShowBar(const TypingSession::Bar &bar) = 0;
    virtual void HideBar() = 0;
};

// What a key is, as the front end maps it from its own key codes.
struct KeyEvent
{
    enum class Kind
    {
        Text,       // types ch (a letter, a digit, a mark), passed to the app
        Space,
        Backspace,
        Enter,
        Keep,       // the keep key (Esc): the bar goes, the word stays
        TakeRight,  // the right-word key (Ctrl tapped alone)
        Undo,       // the app's undo shortcut
        Paste,      // a paste shortcut
        Move,       // moves the caret (arrows, Home, Page Up)
        Shortcut,   // any other key with Ctrl or Alt: types nothing
        Modifier,   // Shift, Ctrl, Alt or Caps Lock on its own
    };
    Kind kind = Kind::Shortcut;
    // Text: the character typed (one UTF-16 unit; 0 for a dead key, which
    // types nothing yet).
    wchar_t ch = 0;
};

// The key handling of an input method that sees each key before the app
// and the text before the caret (TextField). Every key the app types
// itself is passed on (OnKey returns false), and the bar shows what the
// text will be once it has; Space, a mark, Backspace, Esc and the
// right-word key are ours when the bar or the last correction says so.
// The same decisions as the Windows text service, which reaches the same
// TypingSession through TSF.
class KeyHandler
{
public:
    KeyHandler(TypingSession &session, TextField &field);

    // A key going down; true if it's eaten (the app doesn't see it).
    bool OnKey(const KeyEvent &key);
    // A click on the bar: 0 the typed word, 1 the middle, 2 the right.
    bool OnBarClick(int index);
    // The caret moved without a key of ours (a click into the text), or
    // the field changed in a way nobody typed: whatever was on the bar goes.
    void OnCaretMoved();
    // Another field or app has the focus now (or none).
    void OnFocusChanged();
    // Whether this key would act on the text before the caret (a
    // correction, giving one back, the right word), so that a front end
    // whose field reports late waits for the report first (PendingText).
    // Letters only refresh the bar and never wait.
    bool DecidesOnText(const KeyEvent &key) const;
    // The field's report caught up after keys were handled on an older
    // one: the bar follows the text as reported now.
    void OnTextCaughtUp();

private:
    // The bar for the text before the caret as it will be once the app has
    // handled the key: `remove` units fewer at the end (Backspace), then
    // `append` (the character it types).
    void Refresh(size_t remove, std::wstring_view append);
    // The bar for this text before the caret (an edit of ours, whose result
    // is known before the field reports it).
    void Show(std::wstring before, bool reachesStart);
    bool Read(TypingSession::WordAtCaret &at);
    bool ApplyKey(TypingSession::KeyAction action, wchar_t trailing, int lettersTyped);
    // Whether `written` stands right before the caret in `before`; hidden:
    // its last character isn't reported (see ReplaceBeforeCaret).
    static bool FindWritten(const std::wstring &before, const std::wstring &written, size_t &hidden);
    bool RevertLastCorrection();
    bool PunctuationAfterCorrection(wchar_t mark);
    void HideBar();

    TypingSession &_session;
    TextField &_field;
    bool _barShown = false;
};
