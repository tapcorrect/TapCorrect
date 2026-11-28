#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// A "word frequency" per-line text file, loaded into one compact index:
// every word's lowercase form in a single string pool, sorted, so lookups
// and prefix completion are binary searches over a flat array. This
// replaced a trie (a node object with its own hash map per letter, plus
// three more copies of every word), which needed ~35 MB per process for
// 20,000 words and 176 MB with a 100,000-word German list - and every app
// the text service types in loads its own copy. Doesn't know where the file lives on disk - an
// in-proc DLL and a standalone exe resolve paths differently, so callers
// pass it in.
class Dictionary
{
public:
    // Returns false if the file couldn't be opened; the dictionary is left
    // empty in that case rather than partially loaded.
    bool LoadFromFile(const std::wstring &path);
    // The same from text already in memory ("word frequency" lines) -
    // replaces whatever was loaded. Used for the learned words
    // (SuggestionEngine::SetLearnedWords).
    void LoadFromText(const std::wstring &text);

    size_t WordCount() const { return _words.size(); }
    // The sum of all stored frequencies - what a frequency is relative to
    // (LanguageDetector compares how common a word is in two lists).
    int64_t TotalFrequency() const { return _totalFrequency; }

    // Lookups ignore case (the index is lowercase).
    // True if word is itself an entry (not just a prefix of one). Used by
    // autocorrect to never "correct" a word that's already right.
    bool Contains(std::wstring_view word) const;
    // The stored frequency, 0 if word isn't an entry (0 is never a real
    // stored frequency). Used to judge how "confidently a plain word"
    // something is, e.g. "mark" (common) vs "marc" (rare, likely the name).
    int FrequencyOf(std::wstring_view word) const;
    // Up to maxResults entries starting with prefix (lowercase), highest
    // frequency first, ties alphabetical for stable output.
    std::vector<std::pair<std::wstring, int>> FindCompletions(std::wstring_view prefix, size_t maxResults) const;

    // Autocorrect only considers candidates within a small length delta of
    // the typed word, and real typos overwhelmingly preserve the first
    // letter (the same "hand-picked, not corpus-tuned" tradeoff as the rest
    // of autocorrect's thresholds) - so it scans just the matching
    // (first letter, length) bucket instead of every word. Indices for
    // WordAt/FrequencyAt, in file order (most frequent first); empty for
    // buckets with no entries.
    const std::vector<uint32_t> &WordsBucket(wchar_t firstChar, size_t length) const;
    // The same, narrowed to a second letter: for the slips of a first letter
    // (a neighbouring key, the first two swapped) autocorrect allows little
    // else, so the second letter is one of a few - and these buckets are
    // small enough to look at on every keystroke.
    const std::vector<uint32_t> &WordsBucket(wchar_t firstChar, wchar_t secondChar, size_t length) const;
    std::wstring_view WordAt(uint32_t index) const; // lowercase
    int FrequencyAt(uint32_t index) const;
    // The word's letters as bits (letter_mask.h) - what autocorrect bounds
    // the distance by before computing it.
    uint32_t LettersAt(uint32_t index) const;
    // The index of lowerWord's entry (for WordAt/FrequencyAt), or -1.
    // lowerWord must already be lowercase. Autocorrect looks up the few
    // candidates that could start with any letter this way (a letter
    // missing in front of the typed word) instead of scanning every bucket.
    int64_t Find(std::wstring_view lowerWord) const;

    // The word's canonical casing as stored in the file (e.g. German nouns
    // like "Haus" are stored capitalized, most other words lowercase - see
    // resources/dictionaries/de_DE.txt). lowerWord must already be
    // lowercase. Returns lowerWord itself, unchanged, if it isn't an entry.
    // The index is lowercase, so this is the one place real casing comes
    // back - both Predictor::Complete and Autocorrector::Suggest apply it
    // as their final step.
    std::wstring CanonicalCasingOf(const std::wstring &lowerWord) const;

    // Whether word, exactly as cased, is a valid spelling. A file can list
    // the same word in several casings when they're all real - German
    // "lachen" (to laugh) and "Lachen" (laughter) - each line with its own
    // count; the most frequent one becomes the canonical casing, the counts
    // add up, and every listed casing stays valid, so the casing fix leaves
    // a correctly typed "lachen" alone instead of forcing "Lachen".
    bool IsValidCasing(const std::wstring &word) const;

private:
    static constexpr uint32_t kSameAsLowercase = UINT32_MAX;

    struct Word
    {
        uint32_t offset;    // into _pool
        uint32_t length;
        int frequency;
        uint32_t casing;    // offset into _casingPool (same length), or kSameAsLowercase
        uint32_t letters;   // LetterMask of the word
    };

    std::wstring _pool;       // every word, lowercase, in sorted order
    std::wstring _casingPool; // canonical casings that aren't just lowercase
    std::vector<Word> _words; // sorted by lowercase word
    int64_t _totalFrequency = 0;
    // Keyed by (towlower(firstChar) << 8) | length, and by the first two
    // letters and the length (dictionary.cpp, BucketKey).
    std::unordered_map<size_t, std::vector<uint32_t>> _buckets;
    std::unordered_map<size_t, std::vector<uint32_t>> _pairBuckets;
    // Only for words listed in more than one casing: every listed casing.
    std::unordered_map<uint32_t, std::vector<std::wstring>> _otherCasings;
};
