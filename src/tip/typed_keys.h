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
