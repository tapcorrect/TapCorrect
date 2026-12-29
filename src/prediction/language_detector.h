#pragma once

#include "dictionary.h"
#include "languages.h"

#include <deque>
#include <string>
#include <string_view>
#include <vector>

// The words the user typed lately, by keys - not pasted, not already in the
// field: what the language is decided by, never a paste. Lowercase, plain apostrophes;
// the last kCapacity of them, oldest dropped first.
class TypedWords
{
public:
    // A word, or a word with the space or mark after it ("the ").
    void Add(std::wstring_view word);
    bool Contains(std::wstring_view lowerWord) const;
    // The position of lowerWord among the last `window` words before
    // position `before`, or npos. Lets the detector follow the text before
    // the caret and what was typed in step with each other.
    size_t FindBefore(std::wstring_view lowerWord, size_t before, size_t window) const;
    void Clear() { _words.clear(); }
    size_t Size() const { return _words.size(); }
    static constexpr size_t kCapacity = 32;

private:
    std::deque<std::wstring> _words;
};

// Which language the text before the caret is being written in, so a
// multilingual user doesn't have to switch with Ctrl+Shift+W for every
// English sentence in a German text (or the other way round) - the iPhone
// keyboard does the same with several languages enabled.
//
// Each word right before the caret counts as evidence for the language
// whose word list has it more often, relative to the list's size: "the",
// "you", "think" for English, "ich", "nicht", "und" for German, "que",
// "pero", "est\u00e1" for Spanish; words several lists have about equally
// ("war", "will", "also", names) barely count. The language picked in the
// tray is the starting point: without clear evidence - the start of a
// text, a single short word - it stays. Only the languages the user writes
// in (ticked in the settings) take part.
class LanguageDetector
{
public:
    // languages.h
    using Language = Languages::Language;
    static constexpr int kLanguageCount = Languages::kCount;
    static constexpr unsigned Bit(Language language) { return Languages::Bit(language); }
    static constexpr unsigned kAllLanguages = Languages::kAll;

    // Measured with prediction_tests.exe --detect on held-out Tatoeba
    // sentences: the results hardly depend on them, as long
    // as selectedBias stays below maxWordEvidence.
    struct Settings
    {
        // How many words before the caret count (the word being typed
        // included, once it's a word of either list).
        int contextWords = 8;
        // Words before the last sentence end (". ! ?" or a line break)
        // count this much: a new sentence may be in the other language.
        float earlierSentenceWeight = 0.5f;
        // One word's evidence is capped (natural log of the frequency
        // ratio): a single word only one list has can't outvote the rest.
        float maxWordEvidence = 3.0f;
        // Extra evidence for the language picked in the tray. 1 rather than
        // 2: the first word of a sentence in the other language is
        // recognized more often (de 92.7 -> 92.9%, en 90.3 -> 90.8%) at no
        // cost - and equal to maxWordEvidence would be fatal: one word could
        // then never outvote the tray (de text, en tray: 1,257 false
        // corrections instead of 132).
        float selectedBias = 1.0f;
        // The language leaves the tray's choice only when this many words
        // clearly belong to the other one: one or two words
        // shouldn't switch it.
        int wordsToSwitch = 3;
        // A word says "clearly" from this much evidence on, against the
        // tray's language.
        float clearWordEvidence = 1.0f;
    };

    // No language takes part until SetDictionary gives it a list.
    LanguageDetector() = default;
    // English and German (the measurements and older tests).
    LanguageDetector(const Dictionary &english, const Dictionary &german);

    // A language's list (outliving the detector), or nullptr: then it
    // never takes part.
    void SetDictionary(Language language, const Dictionary *dictionary);

    // typed: if given, only the text that matches what was typed, in the
    // same order, counts (from the caret backwards, until two words in a
    // row don't match), and the word at the caret only if lastWordTyped - so
    // text that was pasted or already there says nothing, and with nothing
    // typed yet the tray's language stands.
    // Without it (the measurements, --detect), every word counts.
    // allowed: the languages that may be detected (Bit), the selected one
    // always among them.
    Language Detect(std::wstring_view textBeforeCaret, Language selected, const TypedWords *typed = nullptr,
        bool lastWordTyped = true, unsigned allowed = Bit(Language::English) | Bit(Language::German)) const;

    // The likeliest of the allowed languages when none of them is the tray's
    // (it is written in another alphabet): from the first word on, first
    // where nothing speaks for another.
    Language Likeliest(std::wstring_view textBeforeCaret, Language first, const TypedWords *typed,
        bool lastWordTyped, unsigned allowed) const;

    // German against English: the summed evidence, without the tray bias:
    // above 0 German, below 0 English.
    // clearEnglish / clearGerman: how many of the counted words clearly
    // belong to each language (settings.clearWordEvidence).
    float Evidence(std::wstring_view textBeforeCaret, const TypedWords *typed = nullptr, bool lastWordTyped = true,
        int *clearEnglish = nullptr, int *clearGerman = nullptr) const;

    // How much one word (lowercase, plain apostrophes) says: above 0
    // German, below 0 English, 0 if neither list has it.
    float WordEvidence(std::wstring_view lowerWord) const;

    // The same for any two languages: above 0 for a, below 0 for b.
    float PairEvidence(Language a, Language b, std::wstring_view lowerWord) const;

    // The languages (Bit each) that have every letter of the word, of those
    // given; all of them if none has.
    static unsigned WithLettersOf(std::wstring_view word, unsigned languages);

    Settings settings;

private:
    struct CountedWord
    {
        std::wstring word; // lowercase
        float weight;
    };
    // The words that count, nearest the caret first, with their weight.
    std::vector<CountedWord> CountedWords(std::wstring_view text, const TypedWords *typed, bool lastWordTyped) const;

    // How much more the words speak for a than for b.
    float Against(Language a, Language b, const std::vector<CountedWord> &words) const;

    Language Pick(std::wstring_view text, Language selected, const TypedWords *typed, bool lastWordTyped,
        unsigned allowed, float bias, int wordsToSwitch) const;

    const Dictionary *_lists[kLanguageCount] = {};
};
