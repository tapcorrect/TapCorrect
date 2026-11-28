#pragma once

// Upper and lower case of a character, umlauts included. std::towlower and
// std::towupper only know A-Z in the "C" locale, the one every process here
// runs in (we're a guest in other apps: setlocale isn't ours to call) - so
// "Über" was never found under "über", and got "corrected" to "Überraschung".
// Covers Latin-1, which is all the two word lists use; "ß" has no capital
// here and stays as it is.
namespace Casing
{
    constexpr wchar_t Lower(wchar_t c)
    {
        if ((c >= L'A' && c <= L'Z') || (c >= 0x00C0 && c <= 0x00DE && c != 0x00D7))
            return static_cast<wchar_t>(c + 0x20);
        return c;
    }

    constexpr wchar_t Upper(wchar_t c)
    {
        if ((c >= L'a' && c <= L'z') || (c >= 0x00E0 && c <= 0x00FE && c != 0x00F7))
            return static_cast<wchar_t>(c - 0x20);
        return c;
    }
}
