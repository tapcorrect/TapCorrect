#pragma once

#include <algorithm>
#include <string>
#include <vector>

// Words decided late: an app that was behind the keys has caught up, and
// the words typed meanwhile are corrected after the fact by typing the text
// again from the first change on.
namespace LateChanges
{
    // One word to replace in the text before the caret.
    struct Change
    {
        // Characters typed after the key that ended the word.
        size_t typedAfter = 0;
        // The word as it stands, and what it becomes.
        size_t wordLength = 0;
        std::wstring chosen;
        // The space that key typed goes too: a mark follows it.
        bool takesSpace = false;
    };

    // Carries a change out in text. A change that doesn't fit the text is
    // left out.
    inline void Apply(std::wstring &text, const Change &change)
    {
        if (text.size() < change.typedAfter + 1)
            return;
        size_t wordEnd = text.size() - change.typedAfter - 1;
        if (wordEnd < change.wordLength)
            return;
        size_t rest = wordEnd + (change.takesSpace && change.typedAfter > 0 ? 1 : 0);
        text = text.substr(0, wordEnd - change.wordLength) + change.chosen + text.substr(rest);
    }

    // How many keys an app may be sent for that: as many as it shows within
    // a time that is bearable after a hang, at the pace it has (milliseconds
    // a key, AppLag::Pace; negative: unknown). A page that takes long for
    // every key gets few, or it would be busy with them for seconds.
    inline size_t KeysFor(double paceMs)
    {
        constexpr double kTypingMs = 1500.0;
        // Unknown: a guess that is right for most apps. The most: the
        // characters typed in a row are 32 at most, so more Backspaces never
        // go out; the rest is for what a long replacement adds.
        constexpr size_t kUnknown = 32;
        constexpr size_t kMost = 96;
        if (paceMs < 0.0)
            return kUnknown;
        if (paceMs * static_cast<double>(kMost) <= kTypingMs)
            return kMost;
        return static_cast<size_t>(kTypingMs / paceMs);
    }

    struct Typing
    {
        // The first change carried out: the size of the list for none.
        size_t first = 0;
        size_t backspaces = 0;
        std::wstring text;
    };

    // The keys that carry out as many of the changes as maxKeys allows
    // (Backspaces and characters together). Everything from the first
    // changed character to the caret is deleted and typed again, so the
    // earliest change costs the most: the changes nearest the caret are
    // kept, earlier ones stay as typed. changes: in the order typed.
    inline Typing Plan(const std::wstring &before, const std::vector<Change> &changes, size_t maxKeys)
    {
        for (size_t first = 0; first < changes.size(); ++first)
        {
            std::wstring text = before;
            for (size_t i = first; i < changes.size(); ++i)
                Apply(text, changes[i]);
            size_t same = std::mismatch(before.begin(), before.end(), text.begin(), text.end()).first - before.begin();
            size_t backspaces = before.size() - same;
            if (backspaces + text.size() - same <= maxKeys)
                return { first, backspaces, text.substr(same) };
        }
        return { changes.size(), 0, {} };
    }
}
