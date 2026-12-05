#pragma once

#include <string>
#include <string_view>
#include <vector>

// The words the user taught by keeping them as typed when a correction was
// on offer: a click on it ("keep what I typed"), or Backspace right after
// Space applied the correction and then going on with the word as it was. Shared
// by both languages - a word kept while typing English is meant whichever
// language is selected. SuggestionEngine::SetLearnedWords decides, per
// language, which of them count yet (see there).
//
// The file behind it (one per user, see src/common/learned_words_file.h) is
// plain UTF-8, one word per line, one line each time the word was kept - so
// it's only ever appended to while typing, and how often a word was kept is
// how many lines it has. A line "-word" takes one of them back (Ctrl+Z right
// after the word was learned), appended the same way. Windows-free like the
// rest of src/prediction; the text service and the tray app do the file
// access.
class LearnedWords
{
public:
    struct Entry
    {
        std::wstring word;  // exactly as kept, casing included
        int timesKept = 0;
    };

    // How often a word has to be kept before it counts as learned: once or
    // twice may have been about that one place. A word learned from use is
    // written this often at once.
    static constexpr int kTimesToLearn = 3;
    // What it was before: a word kept this often was learned then, and
    // stays learned (KeepLearnedFrom).
    static constexpr int kTimesToLearnBefore = 2;

    // Replaces the content with the file's (UTF-8 bytes).
    void Parse(const std::string &utf8);

    // One more time this word was kept.
    void Add(std::wstring word);

    // Forgets the word (in every casing).
    void Remove(std::wstring_view word);

    // Takes back one time this exact word was kept - forgotten if that was
    // the only one.
    void TakeBack(std::wstring_view word);

    int TimesKept(std::wstring_view word) const;

    // Every word kept at least `times` but fewer than kTimesToLearn times
    // is kept up to kTimesToLearn: the words learned under an earlier,
    // lower count stay learned. Returns how many words that were.
    int KeepLearnedFrom(int times);

    // Oldest first (by when each word was first kept).
    const std::vector<Entry> &Entries() const { return _entries; }
    bool Empty() const { return _entries.empty(); }

    // The file content for these entries - what the tray writes back after
    // the user removed some.
    std::string Serialize() const;

    // One appended line for word.
    static std::string Line(std::wstring_view word);
    // The appended line that takes back one keep of word ("-word").
    static std::string TakeBackLine(std::wstring_view word);

    // Whether word can be learned at all: letters (any script), digits,
    // apostrophes and hyphens (not first - that marks a take-back line), 2
    // to 31 characters, at least one letter. Keeps the file to plausible
    // words (no stray punctuation, nothing that would break its
    // one-word-per-line format).
    static bool IsLearnable(std::wstring_view word);

private:
    std::vector<Entry> _entries;
};
