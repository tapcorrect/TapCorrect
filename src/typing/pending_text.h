#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The text before the caret a field will report once it has handled the
// keys passed on to it and the edits sent to it, for fields that report
// later than the keys arrive. GTK on Wayland sends a field's text to the
// input method only with its next input-method update, so a fast typist's
// next key can come before the report of the last one; an input method
// that decides on the reported text then decides on an old one. With this
// the front end knows whether a report is still due, and waits for it
// before a key that decides something.
//
// Only for knowing whether to wait: nothing is ever edited on the strength
// of the expected text. Whatever doesn't match starts over from the report.
class PendingText
{
public:
    // Nothing is known (another field, a caret moved by the app, a key whose
    // effect only the app knows): no report is awaited until the next one.
    void Clear();
    // The field reported this text before the caret. The keys and edits it
    // already contains are done; a report that matches none of the expected
    // texts is taken as it is, and nothing more is awaited. True if the
    // report was expected: the last one, or it with some of the changes
    // passed on since (nothing else changed the text, the caret didn't
    // move); false if it starts over.
    // afterLine: the text after the caret up to the end of its line, when
    // the field reports it; it tells whether the field overwrites.
    bool Reported(std::wstring before, std::optional<std::wstring> afterLine = std::nullopt);
    // A key passed on to the field, or an edit sent to it: `remove` UTF-16
    // units go from the end of the text before the caret, then `append`.
    void Passed(size_t remove, std::wstring_view append);
    // Backspace passed on: the last character goes (two units for a pair).
    void PassedBackspace();
    // Whether something passed on isn't in the last report yet.
    bool Due() const;
    // Whether a report is known to compare the next one with.
    bool Tracking() const { return _reported.has_value(); }

    // Whether the field may overwrite the characters after the caret
    // instead of inserting before them (the Insert key in GTK's text
    // widgets and LibreOffice). Then a commit with no key of the user's in
    // it takes characters the user didn't type over: GTK one per commit,
    // LibreOffice as many as it writes. Assumed not, until the Insert key
    // or a report says otherwise; a report after typed characters settles
    // it when there is text after the caret on the line (the same: it
    // inserts; its start gone: it overwrites).
    bool MayOverwrite() const { return _mode != Mode::Inserting; }
    // The Insert key was pressed: it may have switched.
    void InsertKey() { _mode = Mode::Unknown; }
    // Another field has the focus: what was seen of the last one says
    // nothing about it, unless it was the usual inserting.
    void NewField();

private:
    struct Change
    {
        bool backspace = false;
        size_t remove = 0;
        std::wstring append;
    };
    static void Apply(std::wstring &text, const Change &change);
    // What a report's text after the caret says about _mode.
    void FollowAfterLine(std::optional<std::wstring> afterLine);

    enum class Mode
    {
        Inserting,
        Unknown,
        Overwriting,
    };

    std::optional<std::wstring> _reported;
    std::vector<Change> _pending;
    // The text after the caret on its line in the last report that had
    // everything passed on in it, and whether characters went in since.
    std::optional<std::wstring> _settledAfter;
    bool _typedSince = false;
    Mode _mode = Mode::Inserting;
};
