#include "pending_text.h"

#include <algorithm>

void PendingText::Clear()
{
    _reported.reset();
    _pending.clear();
    _settledAfter.reset();
    _typedSince = false;
}

void PendingText::NewField()
{
    Clear();
    if (_mode != Mode::Inserting)
        _mode = Mode::Unknown;
}

void PendingText::Apply(std::wstring &text, const Change &change)
{
    if (change.backspace)
    {
        if (text.empty())
            return;
        bool pair = text.size() >= 2 && (text.back() & 0xFC00) == 0xDC00 && (text[text.size() - 2] & 0xFC00) == 0xD800;
        text.resize(text.size() - (pair ? 2 : 1));
        return;
    }
    text.resize(text.size() - std::min(change.remove, text.size()));
    text += change.append;
}

bool PendingText::Reported(std::wstring before, std::optional<std::wstring> afterLine)
{
    if (_reported)
    {
        // The most changes the report contains: a report equal to the text
        // after all of them is up to date, whatever came between.
        std::wstring expected = *_reported;
        size_t done = expected == before ? 0 : _pending.size() + 1;
        for (size_t i = 0; i < _pending.size(); ++i)
        {
            Apply(expected, _pending[i]);
            if (expected == before)
                done = i + 1;
        }
        if (done <= _pending.size())
        {
            for (size_t i = 0; i < done; ++i)
                _typedSince = _typedSince || !_pending[i].append.empty();
            _pending.erase(_pending.begin(), _pending.begin() + static_cast<std::ptrdiff_t>(done));
            _reported = std::move(before);
            FollowAfterLine(std::move(afterLine));
            return true;
        }
    }
    // Not what was expected (or nothing was): start over from the report.
    _pending.clear();
    _reported = std::move(before);
    _settledAfter = std::move(afterLine);
    _typedSince = false;
    return false;
}

void PendingText::FollowAfterLine(std::optional<std::wstring> afterLine)
{
    if (_settledAfter && afterLine && _settledAfter->ends_with(*afterLine) && afterLine->size() < _settledAfter->size() &&
        (_typedSince || !_pending.empty()))
        _mode = Mode::Overwriting;
    // GTK reports a character typed over in two steps, the old one gone,
    // then the new one there. Only a report with everything in it can tell
    // that nothing was lost, and only against another such report.
    if (!_pending.empty())
        return;
    if (_typedSince && _settledAfter && afterLine && !afterLine->empty() && *afterLine == *_settledAfter)
        _mode = Mode::Inserting;
    _settledAfter = std::move(afterLine);
    _typedSince = false;
}

void PendingText::Passed(size_t remove, std::wstring_view append)
{
    if (!_reported)
        return;
    Change change;
    change.remove = remove;
    change.append = append;
    _pending.push_back(std::move(change));
}

void PendingText::PassedBackspace()
{
    if (!_reported)
        return;
    Change change;
    change.backspace = true;
    _pending.push_back(std::move(change));
}

bool PendingText::Due() const
{
    return _reported.has_value() && !_pending.empty();
}
