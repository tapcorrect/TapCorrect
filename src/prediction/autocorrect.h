#pragma once

#include "dictionary.h"
#include "keyboard_layout.h"

#include <cstdint>
#include <optional>
#include <string_view>

// Confidence-thresholded fuzzy correction against the dictionary. Never
// touches a word that's already valid; only suggests when the best match
// clears both a distance and a confidence bar (see autocorrect.cpp for the
// exact numbers; they are hand-picked, not tuned against a corpus).
class Autocorrector
{
public:
    struct Suggestion
    {
        std::wstring text;
        float confidence;
        // How many edits the typed word is from it (the cheapest way; of
        // equally cheap ways, the fewest): one slip, or more.
        int edits = 1;
    };

    // dictionary must outlive this object.
    explicit Autocorrector(const Dictionary &dictionary);

    // nounMeant: the typed word is meant as a noun (a capital mid-sentence in
    // a language that capitalizes them), so a candidate the list has only
    // small has to be that much closer (kNotANounCost).
    std::optional<Suggestion> Suggest(std::wstring_view typed, bool nounMeant = false) const;

    // Ranking among candidates: confidence plus this times log10(frequency)
    // - see Suggest. Measured, not guessed: on German typos, 0 fixed 96.6%,
    // 0.02 98.5%, 0.03 98.7%, 0.05 no better. SuggestionEngine weighs
    // completions against corrections with the same term.
    static constexpr float kFrequencyWeight = 0.03f;
    // The same for a candidate one finger slip away (see Suggest): measured
    // on the 2,000 most common words, a left-out letter is fixed 4 to 8
    // points more often. A stronger weight, or this one for every candidate,
    // also changed more words typed on purpose.
    static constexpr float kSlipFrequencyWeight = 0.06f;
    static constexpr float kNotANounCost = 0.05f;

    // The physical keyboard typos are judged against (default US QWERTY).
    void SetKeyboardLayout(const KeyboardLayout &keyboard);

    // What the last Suggest() did, for measuring (prediction_tests.exe
    // --suggest): candidates looked at, how many the cheap bound ruled out,
    // how many had their distance computed.
    struct Stats
    {
        uint32_t considered = 0;
        uint32_t boundedOut = 0;
        uint32_t computed = 0;
    };
    const Stats &LastStats() const { return _stats; }

private:
    // At least how far two words are from each other, from their letters
    // (as bits, letter_mask.h) and lengths alone - cheap, so that most of a
    // bucket never needs the real distance.
    float LowerBound(uint32_t letters, size_t length, uint32_t otherLetters, size_t otherLength) const;

    const Dictionary &_dictionary;
    KeyboardLayout _keyboard;
    uint32_t _nearMask[32] = {}; // per letter bit: the letter and its neighbouring keys
    mutable Stats _stats;
};

// Exposed for predictor_bench and unit testing - the weighted (restricted)
// Damerau-Levenshtein distance Suggest() ranks candidates by. Gives up as
// soon as the distance is known to exceed maxDistance, returning some value
// above it - Suggest() only wants to know that for most candidates.
float WeightedEditDistance(std::wstring_view a, std::wstring_view b, const KeyboardLayout &keyboard,
    float maxDistance = 1000.0f);
