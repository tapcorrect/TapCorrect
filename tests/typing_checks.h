#pragma once

#include <string>

// The shared typing logic (src/typing) driven key by key through a text
// field in memory; casesPath: suggestion_cases.txt, typed key by key.
void RunTypingChecks(const std::wstring &dictionaryFolder, const std::string &casesPath);
