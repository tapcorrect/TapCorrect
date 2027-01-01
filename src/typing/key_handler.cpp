#include "key_handler.h"

#include <algorithm>

#include "char_classes.h"

namespace
{
    // What a key types, for TypingSession::NoteKey: 1 part of a word, -1
    // another character, 0 none.
    int KindOf(const KeyEvent &key)
    {
        switch (key.kind)
        {
        case KeyEvent::Kind::Text:
            return key.ch != 0 && (CharClasses::IsLetterOrDigit(key.ch) || key.ch == L'\'' || key.ch == L'-') ? 1 : -1;
        case KeyEvent::Kind::Space:
        case KeyEvent::Kind::Backspace:
        case KeyEvent::Kind::Enter:
        case KeyEvent::Kind::Keep:
            return -1;
        default:
            return 0;
        }
    }

    // The mark a key types, if it's one that can apply a correction.
    wchar_t CorrectingMark(const KeyEvent &key)
    {
        return key.kind == KeyEvent::Kind::Text && SuggestionEngine::IsCorrectingPunctuation(key.ch) ? key.ch : 0;
    }

    // The last character's UTF-16 units: two for a surrogate pair.
    size_t LastCharUnits(const std::wstring &text)
    {
        if (text.empty())
            return 0;
        wchar_t last = text.back();
        bool low = (last & 0xFC00) == 0xDC00;
        return low && text.size() >= 2 && (text[text.size() - 2] & 0xFC00) == 0xD800 ? 2 : 1;
    }
}

KeyHandler::KeyHandler(TypingSession &session, TextField &field)
    : _session(session)
    , _field(field)
{
}

void KeyHandler::HideBar()
{
    if (_barShown)
        _field.HideBar();
    _barShown = false;
}

bool KeyHandler::Read(TypingSession::WordAtCaret &at)
{
    std::wstring before;
    bool reachesStart = false;
    if (!_field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart))
        return false;
    at = _session.Read(std::move(before), reachesStart);
    return true;
}

void KeyHandler::Refresh(size_t remove, std::wstring_view append)
{
    if (!_field.Active())
    {
        HideBar();
        _session.Inactive();
        return;
    }

    std::wstring before;
    bool reachesStart = false;
    if (!_field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart))
    {
        // A selection, or unreadable: typing starts over from the next word.
        _session.SelectionUnreadable();
        _session.ClearBar();
        HideBar();
        return;
    }
    before.resize(before.size() - std::min(remove, before.size()));
    before += append;
    Show(std::move(before), reachesStart);
}

void KeyHandler::Show(std::wstring before, bool reachesStart)
{
    // The window counts from the caret.
    if (before.size() > TypingSession::kContextChars)
    {
        before.erase(0, before.size() - TypingSession::kContextChars);
        reachesStart = false;
    }
    // Word lists on first real use, not at start.
    _session.EnsureDictionariesLoaded();
    _session.ReloadLearnedWordsIfChanged();
    Suggestions suggestions = _session.Refresh(_session.Read(std::move(before), reachesStart));
    _session.ShowBar(suggestions);
    const TypingSession::Bar &bar = _session.CurrentBar();
    if (bar.Shown())
    {
        _field.ShowBar(bar);
        _barShown = true;
    }
    else
        HideBar();
}

bool KeyHandler::OnKey(const KeyEvent &key)
{
    if (key.kind == KeyEvent::Kind::Modifier)
        return false;
    if (!_field.Active())
    {
        HideBar();
        _session.Inactive();
        return false;
    }

    // The right-word key is a tap (Ctrl alone): it isn't a key that types
    // or moves anything.
    int lettersBefore = _session.LettersInARow();
    if (key.kind != KeyEvent::Kind::TakeRight)
    {
        TypingSession::Key noted;
        noted.kind = KindOf(key);
        noted.letter = key.kind == KeyEvent::Kind::Text && CharClasses::IsLetterOrDigit(key.ch);
        noted.deadKey = key.kind == KeyEvent::Kind::Text && key.ch == 0;
        noted.undo = key.kind == KeyEvent::Kind::Undo;
        noted.paste = key.kind == KeyEvent::Kind::Paste;
        lettersBefore = _session.NoteKey(noted);
    }
    const TypingSession::Bar &bar = _session.CurrentBar();

    // The keep key (Esc): the bar goes, and the word stays as typed.
    if (key.kind == KeyEvent::Kind::Keep && (bar.Shown() || _barShown))
    {
        bool shown = _barShown;
        _session.KeepTypedWord();
        HideBar();
        return shown;
    }
    // The right word, while the bar shows one.
    if (key.kind == KeyEvent::Kind::TakeRight)
        return _barShown && !bar.right.empty() && ApplyKey(TypingSession::KeyAction::TakeRight, L' ', lettersBefore);

    // Backspace right after a correction gives back the word as typed.
    if (key.kind == KeyEvent::Kind::Backspace && _session.LastCorrection().active)
    {
        bool reverted = RevertLastCorrection();
        _session.ClearPendingCorrection();
        if (reverted)
            return !_field.BackspaceReachesApp();
    }

    // A mark right after a correction Space applied takes the place of that
    // space ("the " + "," -> "the,"), as on a phone.
    wchar_t mark = CorrectingMark(key);
    if (mark != 0 && _session.SpaceBeforePunctuation(mark) && PunctuationAfterCorrection(mark))
        return true;

    // Any other key locks in the last correction - only an immediate
    // Backspace can undo it.
    _session.ClearPendingCorrection();

    switch (key.kind)
    {
    case KeyEvent::Kind::Space:
        // An active middle only: a passive completion is a click.
        if (bar.Shown() && bar.middleActive && ApplyKey(TypingSession::KeyAction::Space, L' ', lettersBefore))
            return true;
        Refresh(0, L" ");
        return false;
    case KeyEvent::Kind::Text:
        if (mark != 0 && _session.PunctuationApplies(mark) && ApplyKey(TypingSession::KeyAction::Punctuation, mark, lettersBefore))
            return true;
        // A dead key types nothing yet.
        if (key.ch != 0)
            Refresh(0, std::wstring_view(&key.ch, 1));
        return false;
    case KeyEvent::Kind::Backspace:
    {
        std::wstring before;
        bool reachesStart = false;
        if (_field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart))
            Refresh(LastCharUnits(before), {});
        else
            Refresh(0, {});
        return false;
    }
    case KeyEvent::Kind::Enter:
        // The app's - a line break, or sending the form - and it doesn't
        // correct: an edit right in front of it can lose the word in a
        // browser's editor.
        Refresh(0, L"\n");
        return false;
    case KeyEvent::Kind::Keep:
        return false;
    default:
        // Moves the caret, pastes, undoes, or a shortcut: where the caret
        // ends up and what's before it is the app's to say. The next key
        // reads it.
        OnCaretMoved();
        return false;
    }
}

bool KeyHandler::ApplyKey(TypingSession::KeyAction action, wchar_t trailing, int lettersTyped)
{
    TypingSession::WordAtCaret at;
    if (!Read(at))
        return false;
    TypingSession::KeyPlan plan = _session.PlanKey(action, trailing, lettersTyped, at);
    if (!plan.apply || at.suggestions.wordStart > at.before.size())
        return false;
    // The word and the key's character go in together: the key is eaten.
    size_t wordLength = at.before.size() - at.suggestions.wordStart;
    std::wstring text = plan.chosen + trailing;
    if (!_field.ReplaceBeforeCaret(wordLength, text))
        return false;
    _session.KeyApplied(plan, trailing, false);
    // The word is finished; the bar follows the text as it is now.
    _session.KeyFollows();
    HideBar();
    Show(at.before.substr(0, at.suggestions.wordStart) + text, at.reachesStart);
    return true;
}

bool KeyHandler::FindWritten(const std::wstring &before, const std::wstring &written, size_t &hidden)
{
    hidden = 0;
    if (!written.empty() && before.ends_with(written))
        return true;
    // Its last character (the key's: a space, a mark) left out of what the
    // field reports: still there, right after the caret the field reports.
    if (written.size() > 1 && before.ends_with(std::wstring_view(written).substr(0, written.size() - 1)))
    {
        hidden = 1;
        return true;
    }
    return false;
}

bool KeyHandler::RevertLastCorrection()
{
    const TypingSession::Correction &correction = _session.LastCorrection();
    std::wstring before;
    bool reachesStart = false;
    if (!_field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart))
        return false;
    // What we wrote, right before the caret.
    size_t hidden = 0;
    if (!FindWritten(before, correction.replacement, hidden))
        return false;
    size_t visible = correction.replacement.size() - hidden;
    std::wstring original = correction.original;
    _session.BeginRevert();
    // The character the app's own Backspace takes away again.
    std::wstring extra = _field.BackspaceReachesApp() ? L" " : L"";
    bool ok = _field.ReplaceBeforeCaret(visible, original + extra, hidden);
    _session.EndRevert(ok);
    if (ok)
        Show(before.substr(0, before.size() - visible) + original, reachesStart);
    return ok;
}

bool KeyHandler::PunctuationAfterCorrection(wchar_t mark)
{
    const std::wstring written = _session.LastCorrection().replacement;
    std::wstring before;
    bool reachesStart = false;
    size_t hidden = 0;
    if (!_field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart) || !FindWritten(before, written, hidden))
        return false;
    // "the " becomes "the,": still one correction - Backspace right after
    // gives back the typed word, as it would have before the mark.
    size_t visible = written.size() - hidden;
    std::wstring text = written.substr(0, written.size() - 1) + mark;
    if (!_field.ReplaceBeforeCaret(visible, text, hidden))
        return false;
    _session.PunctuationAfterCorrectionDone(text, 0);
    _session.KeyFollows();
    HideBar();
    Show(before.substr(0, before.size() - visible) + text, reachesStart);
    return true;
}

bool KeyHandler::OnBarClick(int index)
{
    if (!_field.Active())
        return false;
    TypingSession::AcceptPlan plan = _session.PlanAccept(index);
    std::wstring before;
    bool reachesStart = false;
    bool ok = plan.ok && _field.TextBeforeCaret(TypingSession::kContextChars, before, reachesStart) &&
        before.ends_with(plan.original) && _field.ReplaceBeforeCaret(plan.original.size(), plan.replacement);
    if (ok)
        _session.Accepted(plan);
    _session.AcceptFinished(plan, ok);
    if (ok)
        Show(before.substr(0, before.size() - plan.original.size()) + plan.replacement, reachesStart);
    else if (!_session.CurrentBar().Shown())
        HideBar();
    return ok;
}

void KeyHandler::OnCaretMoved()
{
    _session.ClearBar();
    HideBar();
    _session.ClickedAway();
    _session.SelectionOnly(std::wstring());
}

bool KeyHandler::DecidesOnText(const KeyEvent &key) const
{
    switch (key.kind)
    {
    case KeyEvent::Kind::Space:
    case KeyEvent::Kind::TakeRight:
        return true;
    case KeyEvent::Kind::Backspace:
        return _session.LastCorrection().active;
    case KeyEvent::Kind::Text:
        return CorrectingMark(key) != 0;
    default:
        return false;
    }
}

void KeyHandler::OnTextCaughtUp()
{
    if (_field.Active())
        Refresh(0, {});
}

void KeyHandler::OnFocusChanged()
{
    HideBar();
    _session.FocusChanged();
}
