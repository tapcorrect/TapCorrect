#pragma once

#include <cstdint>

// Is a character a letter, a capital, a small letter, a digit, a space? The
// same answer on every platform, where the C runtime's iswalpha and friends
// differ: glibc's "C" locale (the one a guest in other apps runs in) knows
// no letter outside ASCII, the Microsoft runtime knows them all. The answers
// are the Microsoft runtime's, kept as a table (char_classes_table.inc,
// written by tools/char_classes), so Windows behaves exactly as before and
// every other platform the same.
//
// Takes one UTF-16 code unit, which is what the engine's text holds on
// every platform (utf8.h); a value above 0xFFFF is none of these.
namespace CharClasses
{
    enum : uint8_t
    {
        kLetter = 1,
        kUpper = 2,
        kLower = 4,
        kDigit = 8,
        kSpace = 16,
    };

    uint8_t Of(wchar_t c);

    inline bool IsLetter(wchar_t c) { return (Of(c) & kLetter) != 0; }
    inline bool IsUpper(wchar_t c) { return (Of(c) & kUpper) != 0; }
    inline bool IsLower(wchar_t c) { return (Of(c) & kLower) != 0; }
    inline bool IsDigit(wchar_t c) { return (Of(c) & kDigit) != 0; }
    inline bool IsSpace(wchar_t c) { return (Of(c) & kSpace) != 0; }
    inline bool IsLetterOrDigit(wchar_t c) { return (Of(c) & (kLetter | kDigit)) != 0; }
}
