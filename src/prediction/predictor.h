#pragma once

#include "candidate.h"
#include "dictionary.h"

#include <string_view>
#include <vector>

// Prefix completion only. Deliberately not a full context-based API
// (text before/after the caret, language): nothing uses those fields yet.
// Expand the signature when something needs the extra context.
class Predictor
{
public:
    // dictionaryPath is a file on disk; false if it couldn't be loaded.
    bool LoadDictionary(const std::wstring &dictionaryPath);

    std::vector<Candidate> Complete(std::wstring_view prefix, size_t maxResults) const;

    size_t DictionaryWordCount() const { return _dictionary.WordCount(); }

    // Shared with Autocorrector so both draw from the same loaded word
    // list instead of duplicating it.
    const Dictionary &GetDictionary() const { return _dictionary; }

private:
    Dictionary _dictionary;
};
