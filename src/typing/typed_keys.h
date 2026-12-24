#pragma once

#include "../prediction/casing.h"

#include <string>

// Whether the text before the caret ends in what was typed last. If it
// doesn't, the page is behind the keys, and Backspaces typed for an old word
// would delete what was typed since.
inline bool TextHasTypedKeys(const std::wstring &before, const std::wstring &typed)
{
    if (before.size() < typed.size())
        return false;
    // Every character has to be the one typed, or a late report of another
    // text would pass. A page may capitalize, turn a quote or a dash into a
    // typographic one or a space into another: that's still the same key.
    auto key = [](wchar_t c) -> wchar_t
    {
        switch (c)
        {
        case 0x00A0: case L'\n': case L'\r':
            return L' ';
        case L'"': case 0x2018: case 0x2019: case 0x201A: case 0x201C: case 0x201D: case 0x201E:
        case 0x00AB: case 0x00BB: case 0x2039: case 0x203A:
            return L'\'';
        case 0x2010: case 0x2011: case 0x2013: case 0x2014:
            return L'-';
        default:
            return static_cast<wchar_t>(Casing::Lower(c));
        }
    };
    size_t offset = before.size() - typed.size();
    for (size_t i = 0; i < typed.size(); ++i)
    {
        if (key(before[offset + i]) != key(typed[i]))
            return false;
    }
    return true;
}

// How many of the typed characters, counted from the last one, the text
// before the caret doesn't have yet: 0 when it has them all. Negative when
// the text is no earlier state of them, or too little of it to tell - the
// app may have changed the text itself (a list mark, an emoticon).
// minEarlier: how many typed characters the text has to end in. Fewer than
// four say too little where a word depends on it: a word typed twice would
// pass for the earlier state of itself.
inline int TypedKeysMissing(const std::wstring &before, const std::wstring &typed, size_t minEarlier = 4)
{
    if (TextHasTypedKeys(before, typed))
        return 0;
    for (size_t length = typed.size(); length-- > minEarlier;)
    {
        if (TextHasTypedKeys(before, typed.substr(0, length)))
            return static_cast<int>(typed.size() - length);
    }
    return -1;
}

// Whether the text before the caret is where the typed characters stood some
// keys ago, and not where they stand now: sure evidence of a page behind the
// keys. A text that merely differs is none, and then the word at the caret
// is still the one just typed.
inline bool TextIsBehindTypedKeys(const std::wstring &before, const std::wstring &typed)
{
    return TypedKeysMissing(before, typed) > 0;
}
