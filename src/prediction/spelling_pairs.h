#pragma once

#include <string>
#include <unordered_map>

// The words the two sides of a language spell differently (American and
// British English, <code>_spellings.txt: "american british" per line),
// looked up by either spelling.
struct SpellingTwin
{
    std::wstring twin;    // the other spelling of the word looked up
    bool british = false; // whether the word looked up is the British one
};
using SpellingTwins = std::unordered_map<std::wstring, SpellingTwin>;

// Adds both directions of every pair, lowercase; "#" starts a comment.
// False if the file isn't there (the map is left as it is).
bool LoadSpellingPairs(const std::wstring &path, SpellingTwins &twins);
