#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// How often words occur in far more text than the word lists come from
// (<language>_counts.bin, made by scripts\make_word_counts.ps1): never
// suggested, only there to tell a rare real word from a typo. Stored as
// hashes, not as words, so half a million of them stay small and need no
// parsing.
class WordCounts
{
public:
    bool LoadFromFile(const std::wstring &path);
    bool IsLoaded() const { return !_hashes.empty(); }

    // One copy per file and process: the German engine reads the English
    // counts too (SuggestionEngine::IsOtherLanguageWord), and every app
    // the text service types in pays for each copy. Never null; empty if
    // the file couldn't be read.
    static std::shared_ptr<const WordCounts> Shared(const std::wstring &path);

    // Roughly how often this word (lowercase) occurs, 0 if it isn't in there.
    float CountOf(std::wstring_view lowerWord) const;

    // The hash the file is sorted by; the script has the same one.
    static uint32_t Hash(std::wstring_view lowerWord);
    // A count is kept as round(log2(count) * kStepsPerDoubling) in one byte.
    static constexpr float kStepsPerDoubling = 8.0f;

private:
    std::vector<uint32_t> _hashes;
    std::vector<uint8_t> _steps;
};
