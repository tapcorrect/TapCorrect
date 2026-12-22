#pragma once

#include <string>
#include <string_view>

// The search above the lists in the settings windows (learned words,
// shortcuts), shared by Windows and Linux.
namespace ListSearch
{
    // Whether text contains what was typed into the search field: anywhere
    // in it, upper and lower case alike, umlauts and accents optional
    // ("ubel" and "uebel" both find the word with the umlaut), sharp s as
    // "ss". Spaces around the search are ignored; an empty one finds
    // everything.
    bool Matches(std::wstring_view search, std::wstring_view text);
}
