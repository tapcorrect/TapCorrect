#pragma once

#include <string>
#include <unordered_set>

// A plain word file: one per line, "#" starts a comment, stored lowercase.
// False if the file isn't there (the set is left as it is).
bool LoadWordSet(const std::wstring &path, std::unordered_set<std::wstring> &words);
