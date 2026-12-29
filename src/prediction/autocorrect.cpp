#include "casing.h"
#include "autocorrect.h"
#include "letter_mask.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace
{
    // Costs in "weighted edit distance" units, not real time/probability -
    // just relative weights so keyboard-adjacent typos and transpositions
    // (by far the most common real typos) rank far closer to their target
    // than an arbitrary wrong-word substitution would. Transposition is
    // priced below even an adjacent-key substitution: swapping two adjacent
    // typed letters (same letters, same length as the intended word) is a
    // stronger, more common typo signal than a single wrong-but-nearby key
    // (e.g. "teh" should win against "the" over "ten", even though h->n is
    // also a keyboard-adjacent substitution).
    constexpr float kSubstituteAdjacentCost = 0.35f;
    constexpr float kSubstituteDefaultCost = 1.0f;
    // Deleting a character FROM the typed word (i.e. the real word is
    // shorter than what was typed) costs more than inserting one INTO it
    // (i.e. the real word is longer - still mid-completion). Typing one
    // unwanted extra letter is a rare typo pattern; not having finished
    // typing yet, or a wrong/adjacent key, are overwhelmingly more common -
    // this keeps a delete-based candidate from outranking an equally-close
    // insert/substitute one on a raw-edit-count tie (e.g. "hel" is one
    // delete from "he" and one insert from "help" - "help" should win).
    constexpr float kInsertCost = 1.0f;
    // ... but a word that is the typed one with a single letter added
    // mid-word, and nothing else changed, costs this: a letter left out is a
    // common slip in fast typing, and at 1.0 it lost to any neighbouring-key
    // slip however rare the word ("wrden" was "Erden", "macen" "Maden",
    // "auh" "ahh"). Only alone: cheaper inserts in every edit let two-change
    // corrections beat completions ("weitergef" -> "weitergeht") and reach
    // words two slips away ("Azrue" -> "Anrufe").
    constexpr float kSingleInsertCost = 0.7f;
    // The same for a doubled letter typed once ("haten" for "hatten"): never
    // dearer than any other letter left out, or "halten" would win.
    constexpr float kSingleDoubledInsertCost = 0.65f;
    constexpr float kDeleteCost = 1.5f;
    constexpr float kTransposeCost = 0.2f;
    // A doubled letter typed once too often ("untill") or once too few
    // ("tomorow") is one of the most common typos - far likelier than an
    // arbitrary extra or missing letter. Without this, deleting the extra
    // "l" (1.5) lost to two adjacent-key slips: "untill" -> "unroll".
    // Measured: 0.75 fixes "untill" with every audit unchanged; 0.5 and
    // below also turned "xyzzy" into "xyz" and cost German typo fixes.
    constexpr float kDoubledLetterCost = 0.75f;
    // A letter typed without its accent, or with another one ("tambien"
    // for "tambi\u00e9n", "nino" for "ni\u00f1o"): Spanish typed on a keyboard
    // without dead keys, or in a hurry, leaves most accents out. Cheaper
    // than any slip: no other key was hit. Only where the list lacks the
    // plain form - a word typed as it is listed ("esta" next to "est\u00e1") is
    // never corrected. Umlauts aren't accents here (Casing::Base).
    constexpr float kAccentCost = 0.2f;

    // For LowerBound: which letter bits may be the same letter with or
    // without an accent. The accented vowels and the Polish letters share
    // the "other" bit (letter_mask.h), n with tilde has its own.
    constexpr uint32_t kVowelBits = (1u << (L'a' - L'a')) | (1u << (L'e' - L'a')) | (1u << (L'i' - L'a')) |
        (1u << (L'o' - L'a')) | (1u << (L'u' - L'a')) | (1u << (L'y' - L'a'));
    constexpr uint32_t kAccentedConsonantBits = (1u << (L'c' - L'a')) | (1u << (L'l' - L'a')) |
        (1u << (L'n' - L'a')) | (1u << (L's' - L'a')) | (1u << (L'z' - L'a'));
    constexpr uint32_t AccentTwinsOf(int bit)
    {
        if (bit == kOtherLetterBit)
            return kVowelBits | kAccentedConsonantBits;
        if (bit == kTildeNBit)
            return 1u << (L'n' - L'a');
        if (bit == L'n' - L'a')
            return (1u << kTildeNBit) | (1u << kOtherLetterBit);
        if (bit < 26 && (((kVowelBits | kAccentedConsonantBits) >> bit) & 1u) != 0)
            return 1u << kOtherLetterBit;
        return 0;
    }
    // The same for Cyrillic: ie, i and ghe, whose twins share the bit.
    constexpr uint32_t kCyrillicTwinBits = (1u << (0x0435 - 0x0430)) | (1u << 26) | (1u << (0x0433 - 0x0430));
    constexpr uint32_t CyrillicTwinsOf(int bit)
    {
        return bit == kOtherLetterBit ? kCyrillicTwinBits
            : ((kCyrillicTwinBits >> bit) & 1u) != 0 ? 1u << kOtherLetterBit : 0;
    }
    // And for Greek: the vowels, and sigma with its form at a word's end.
    constexpr uint32_t GreekBit(int letter) { return 1u << (letter - 0x03B1); }
    constexpr uint32_t kGreekVowelBits = GreekBit(0x03B1) | GreekBit(0x03B5) | GreekBit(0x03B7) | GreekBit(0x03B9) |
        GreekBit(0x03BF) | GreekBit(0x03C5) | GreekBit(0x03C9);
    constexpr uint32_t GreekTwinsOf(int bit)
    {
        if (bit == kOtherLetterBit)
            return kGreekVowelBits;
        if (bit == 0x03C2 - 0x03B1)
            return GreekBit(0x03C3);
        if (bit == 0x03C3 - 0x03B1)
            return GreekBit(0x03C2);
        return ((kGreekVowelBits >> bit) & 1u) != 0 ? 1u << kOtherLetterBit : 0;
    }
    template <typename TwinsOf> constexpr auto MakeAccentTwins(TwinsOf twinsOf)
    {
        struct Table { uint32_t bits[32]; } table{};
        for (int bit = 0; bit < 32; ++bit)
            table.bits[bit] = twinsOf(bit);
        return table;
    }
    constexpr auto kAccentTwinTable = MakeAccentTwins(AccentTwinsOf);
    constexpr auto kCyrillicTwinTable = MakeAccentTwins(CyrillicTwinsOf);
    constexpr auto kGreekTwinTable = MakeAccentTwins(GreekTwinsOf);
    constexpr uint32_t kNoTwins[32] = {};
    // The bits of the umlauts (kExtraLetters), for a language that types
    // them as a, o and u.
    constexpr int kAUmlautBit = 26;
    constexpr int kOUmlautBit = 27;
    constexpr int kUUmlautBit = 28;
    // The first letter is typed with more care than the rest (and read
    // first), so the same slips cost more there: a word one first-letter
    // slip away doesn't beat a completion or a mid-word slip of the same
    // kind ("hel" is "help", not "gel"), and a rare real word isn't taken
    // for one so readily ("Teuerung" isn't "Steuerung" the way "Teuerng"
    // is - see SuggestionEngine::IsRareWord, which treats what costs more
    // than one mid-word slip as unlikely).
    constexpr float kFirstSubstituteAdjacentCost = 0.5f;
    constexpr float kFirstTransposeCost = 0.35f;
    constexpr float kFirstInsertCost = 1.25f;
    constexpr float kFirstDeleteCost = 1.75f;
    // What each edit beyond the first costs in the ranking (Suggest), on top
    // of the distance - see there.
    constexpr float kExtraEditCost = 0.1f;

    // Candidates whose length differs from the typed word by more than
    // this are skipped outright - cheap pruning, not a scoring factor.
    constexpr size_t kMaxLengthDelta = 2;

    // Suggest() requires BOTH: the normalized similarity must clear this
    // bar, AND the raw weighted distance must be small in absolute terms.
    // The second guards against e.g. a long word that's 60% similar to
    // something wildly different just by sharing a common prefix/suffix.
    constexpr float kConfidenceThreshold = 0.6f;
    constexpr float kMaxEditDistance = 2.0f;


    // Words shorter than this are never auto-corrected - too easy to
    // mistake a real short word/abbreviation for a "typo" of something else.
    constexpr size_t kMinCorrectableLength = 3;

    // Caps WeightedEditDistance's DP table to a fixed stack buffer (no
    // realistic typed word or dictionary entry is anywhere near this long).
    // Anything longer is treated as an automatic non-match rather than
    // falling back to a heap allocation.
    constexpr size_t kMaxWordLength = 31;

    constexpr float kFarAway = 1000.0f; // far past kMaxEditDistance - never picked

    // The typed word, prepared for measuring many candidates against it:
    // what substituting any letter for each of its letters costs, by the
    // letter's bit (letter_mask.h), so the table below doesn't ask the
    // keyboard per cell.
    class TypedWord
    {
    public:
        TypedWord(std::wstring_view typed, const KeyboardLayout &keyboard, bool looseUmlauts = false)
            : _typed(typed), _looseUmlauts(looseUmlauts)
        {
            const Alphabet alphabet = typed.empty() ? Alphabet::Latin : AlphabetOf(typed[0]);
            for (size_t i = 0; i < typed.size() && i < kMaxWordLength; ++i)
            {
                // An "e" after "i" typed once too often costs the same: "ie"
                // for "i" is how German is misspelt most ("Wiederruf" for
                // "Widerruf", "Maschiene") - one letter too many, yet no
                // stray key.
                _doubled[i] = i > 0 && (typed[i] == typed[i - 1] || (typed[i] == L'e' && typed[i - 1] == L'i'));
                for (int bit = 0; bit < 32; ++bit)
                {
                    LettersOfBit letters = LettersFor(bit, alphabet);
                    bool adjacent = (letters.first != 0 && keyboard.AreAdjacent(typed[i], letters.first)) ||
                        (letters.second != 0 && keyboard.AreAdjacent(typed[i], letters.second));
                    _substitute[i][bit] = adjacent ? kSubstituteAdjacentCost : kSubstituteDefaultCost;
                    if (i == 0)
                        _substituteFirst[bit] = adjacent ? kFirstSubstituteAdjacentCost : kSubstituteDefaultCost;
                }
            }
        }

        // Restricted Damerau-Levenshtein: standard insert/delete/substitute
        // DP plus an adjacent-transposition case, all with tunable costs
        // instead of uniform 1s. Gives up, returning something above
        // maxDistance, as soon as the distance is known to exceed it.
        //
        // The DP table is a fixed-size stack buffer, not a heap-allocated
        // vector<vector<float>> or even a single vector<float> - Suggest()
        // calls this against every dictionary word on each lookup
        // (hundreds of calls), and each heap allocation measurably added
        // up: ~4ms/call with nested vectors, ~2.3ms with one flat vector,
        // both well outside "near-instant". A word/candidate longer than
        // the buffer is treated as an automatic non-match rather than
        // falling back to allocating.
        float DistanceTo(std::wstring_view b, float maxDistance, int &edits) const
        {
            const std::wstring_view a = _typed;
            const size_t n = a.size();
            const size_t m = b.size();
            edits = 99;
            if (n > kMaxWordLength || m > kMaxWordLength)
                return kFarAway;

            // Alongside each cost, how many edits that cheapest way takes
            // (of equally cheap ways, the fewer): Suggest ranks by it too,
            // and SuggestionEngine tells a slip from two by it (IsRareWord).
            const size_t stride = m + 1;
            float d[(kMaxWordLength + 1) * (kMaxWordLength + 1)];
            int e[(kMaxWordLength + 1) * (kMaxWordLength + 1)];
            auto at = [&](size_t i, size_t j) -> float & { return d[i * stride + j]; };
            auto editsAt = [&](size_t i, size_t j) -> int & { return e[i * stride + j]; };

            // Row i, column j: the first i letters of a against the first j
            // of b. Deleting a letter of a (i), inserting one of b (j): the
            // first letter of either word is the dearer first-letter slip.
            at(0, 0) = 0.0f;
            editsAt(0, 0) = 0;
            for (size_t i = 1; i <= n; ++i)
            {
                at(i, 0) = kFirstDeleteCost + static_cast<float>(i - 1) * kDeleteCost;
                editsAt(i, 0) = static_cast<int>(i);
            }
            for (size_t j = 1; j <= m; ++j)
            {
                at(0, j) = kFirstInsertCost + static_cast<float>(j - 1) * kInsertCost;
                editsAt(0, j) = static_cast<int>(j);
            }

            // Only cells near the diagonal can stay within maxDistance: a
            // cell |i - j| off it needs that many insertions or deletions,
            // kDoubledLetterCost each at the least. The cells just outside
            // that band are set far away before they're read.
            const size_t band = (std::min)(static_cast<size_t>(maxDistance / kDoubledLetterCost), kMaxWordLength);
            if ((n > m ? n - m : m - n) > band)
                return kFarAway;

            float previousRowMin = 0.0f; // row 0 has at(0, 0) = 0
            for (size_t i = 1; i <= n; ++i)
            {
                const size_t low = i > band ? i - band : 1;
                const size_t high = (std::min)(m, i + band);
                if (low > 1)
                {
                    at(i, low - 1) = kFarAway;
                    editsAt(i, low - 1) = 99;
                }
                if (i > 1 && high == i + band)
                {
                    at(i - 1, high) = kFarAway;
                    editsAt(i - 1, high) = 99;
                }
                const float *substitute = i == 1 ? _substituteFirst : _substitute[i - 1];
                const float deleteStep = i == 1 ? kFirstDeleteCost : _doubled[i - 1] ? kDoubledLetterCost : kDeleteCost;
                float rowMin = at(i, 0);
                for (size_t j = low; j <= high; ++j)
                {
                    bool same = a[i - 1] == b[j - 1];
                    float bestCost = at(i - 1, j - 1) +
                        (same ? 0.0f
                            : SameButMarks(a[i - 1], b[j - 1]) ? kAccentCost
                            : (i == 1 && j > 1 ? _substitute[0] : substitute)[LetterBitIndex(b[j - 1])]);
                    int bestEdits = editsAt(i - 1, j - 1) + (same ? 0 : 1);
                    auto offer = [&](float cost, int count)
                    {
                        if (cost < bestCost || (cost == bestCost && count < bestEdits))
                        {
                            bestCost = cost;
                            bestEdits = count;
                        }
                    };
                    offer(at(i - 1, j) + deleteStep, editsAt(i - 1, j) + 1);
                    offer(at(i, j - 1) + (j == 1 ? kFirstInsertCost : (b[j - 1] == b[j - 2]) ? kDoubledLetterCost : kInsertCost),
                        editsAt(i, j - 1) + 1);
                    if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
                        offer(at(i - 2, j - 2) + (i == 2 && j == 2 ? kFirstTransposeCost : kTransposeCost), editsAt(i - 2, j - 2) + 1);

                    at(i, j) = bestCost;
                    editsAt(i, j) = bestEdits;
                    rowMin = (std::min)(rowMin, bestCost);
                }
                // Every cell of a later row costs at least some cell of this
                // row or the one before it (a transposition reaches back two
                // rows; the row's own first cell, i deletions, is past any
                // limit by here) - so once both rows are past maxDistance,
                // the result is too. Most candidates share little more than
                // a first letter with the typed word and are given up after
                // a few rows.
                if (rowMin > maxDistance && previousRowMin > maxDistance)
                    return rowMin;
                previousRowMin = rowMin;
            }
            edits = editsAt(n, m);
            return at(n, m);
        }

    private:
        // The typed letter may be the candidate's without its mark. Where
        // umlauts are left out, only that way round for them and the ring:
        // a letter typed with its mark was meant.
        bool SameButMarks(wchar_t typed, wchar_t candidate) const
        {
            if (!_looseUmlauts)
                return Casing::Base(typed) == Casing::Base(candidate);
            if (typed == 0x00E5 || typed == 0x00E4 || typed == 0x00F6 || typed == 0x00FC ||
                typed == 0x00E6 || typed == 0x00F8)
                return false;
            return Casing::BaseWithoutUmlauts(typed) == Casing::BaseWithoutUmlauts(candidate);
        }

        std::wstring_view _typed;
        bool _looseUmlauts;
        float _substitute[kMaxWordLength][32] = {};
        float _substituteFirst[32] = {}; // the first letter against the candidate's first
        bool _doubled[kMaxWordLength] = {};
    };
}

bool RestoresMarks(std::wstring_view typed, std::wstring_view meant, bool looseUmlauts)
{
    if (typed.size() != meant.size() || typed == meant)
        return false;
    for (size_t i = 0; i < typed.size(); ++i)
    {
        if (typed[i] != meant[i] && !Casing::LacksMarkOf(typed[i], meant[i]) &&
            !(looseUmlauts && typed[i] == Casing::BaseWithoutUmlauts(meant[i])))
            return false;
    }
    return true;
}

float WeightedEditDistance(std::wstring_view a, std::wstring_view b, const KeyboardLayout &keyboard, float maxDistance)
{
    int edits = 0;
    return TypedWord(a, keyboard).DistanceTo(b, maxDistance, edits);
}

Autocorrector::Autocorrector(const Dictionary &dictionary)
    : _dictionary(dictionary)
{
    SetKeyboardLayout(KeyboardLayout());
    SetUmlautsAreAccents(false);
}

void Autocorrector::SetUmlautsAreAccents(bool loose)
{
    _looseUmlauts = loose;
    std::copy(std::begin(kAccentTwinTable.bits), std::end(kAccentTwinTable.bits), std::begin(_accentTwins));
    if (!loose)
        return;
    _accentTwins[L'a' - L'a'] |= 1u << kAUmlautBit;
    _accentTwins[L'o' - L'a'] |= 1u << kOUmlautBit;
    _accentTwins[kAUmlautBit] |= (1u << (L'a' - L'a')) | (1u << kOtherLetterBit);
    _accentTwins[kOUmlautBit] |= 1u << (L'o' - L'a');
    _accentTwins[L'u' - L'a'] |= 1u << kUUmlautBit;
    _accentTwins[kUUmlautBit] |= 1u << (L'u' - L'a');
    // g with breve, d, r and t with caron, t with comma share the bit of the
    // other letters.
    for (wchar_t letter : { L'g', L'd', L'r', L't' })
    {
        _accentTwins[letter - L'a'] |= 1u << kOtherLetterBit;
        _accentTwins[kOtherLetterBit] |= 1u << (letter - L'a');
    }
}

void Autocorrector::SetKeyboardLayout(const KeyboardLayout &keyboard)
{
    _keyboard = keyboard;
    // For LowerBound: each letter's own bit and its neighbours' bits.
    if (MaskHasBaseLetters(_keyboard.LettersAlphabet()))
    {
        // By key: several letters may count as one there.
        for (int bit = 0; bit < 32; ++bit)
            _nearMask[bit] = bit < kOtherLetterBit ? 1u << bit : 0;
        for (wchar_t key : _keyboard.Keys())
        {
            for (wchar_t neighbor : _keyboard.NeighborsOf(key))
                _nearMask[MaskBitIndex(key)] |= 1u << MaskBitIndex(neighbor);
        }
        return;
    }
    for (int bit = 0; bit < 32; ++bit)
    {
        _nearMask[bit] = 0;
        if (bit >= kOtherLetterBit)
        {
            // Hard sign and yi are keys like any other.
            for (wchar_t letter : _keyboard.LettersAlphabet() == Alphabet::Cyrillic ? _keyboard.Keys() : std::wstring())
            {
                if (LetterBitIndex(letter) != kOtherLetterBit)
                    continue;
                for (wchar_t neighbor : _keyboard.NeighborsOf(letter))
                    _nearMask[bit] |= 1u << LetterBitIndex(neighbor);
            }
            continue;
        }
        _nearMask[bit] = 1u << bit;
        LettersOfBit letters = LettersFor(bit, _keyboard.LettersAlphabet());
        for (wchar_t letter : { letters.first, letters.second })
        {
            for (wchar_t neighbor : _keyboard.NeighborsOf(letter))
                _nearMask[bit] |= 1u << LetterBitIndex(neighbor);
        }
    }
}

float Autocorrector::LowerBound(uint32_t letters, size_t length, uint32_t otherLetters, size_t otherLength,
    Alphabet alphabet) const
{
    // What the distance is at least, from the letters alone - no order, no
    // counts: a letter of one word that the other doesn't have must be
    // substituted or deleted/inserted (kDoubledLetterCost at the least),
    // one that the other has only a neighbouring key of must at least be
    // substituted for it (kSubstituteAdjacentCost); a swap changes no
    // letters. Each letter needs an edit of its own, on either side, so the
    // dearer side is the bound - and the length difference, in insertions
    // or deletions, too. Most of a bucket is further away than any
    // candidate may be, and this says so in a few dozen operations.
    // A letter that may be an accented form of one the other word has
    // (or the plain form of one) may cost as little as kAccentCost.
    const uint32_t *twins = alphabet == Alphabet::Cyrillic ? kCyrillicTwinTable.bits
        : alphabet == Alphabet::Greek ? kGreekTwinTable.bits
        : alphabet == Alphabet::Latin ? _accentTwins : kNoTwins; // Hebrew, Arabic: in the mask they are the same letter
    auto cost = [&](uint32_t mine, uint32_t others)
    {
        float total = 0.0f;
        for (uint32_t rest = mine & ~others; rest != 0; rest &= rest - 1)
        {
            int bit = std::countr_zero(rest);
            total += (others & twins[bit]) != 0 ? kAccentCost
                : (others & _nearMask[bit]) != 0 ? kSubstituteAdjacentCost : kDoubledLetterCost;
        }
        return total;
    };
    float bound = (std::max)(cost(letters, otherLetters), cost(otherLetters, letters));
    return (std::max)(bound, kDoubledLetterCost * static_cast<float>(
        otherLength > length ? otherLength - length : length - otherLength));
}

std::optional<Autocorrector::Suggestion> Autocorrector::Suggest(std::wstring_view typed, bool nounMeant) const
{
    if (typed.size() < kMinCorrectableLength)
        return std::nullopt;

    std::wstring lower(typed);
    for (auto &ch : lower)
        ch = static_cast<wchar_t>(Casing::Lower(ch));

    // Never "correct" a word that's already valid.
    if (_dictionary.Contains(lower))
        return std::nullopt;

    bool haveBest = false;
    uint32_t best = 0;
    float bestScore = 0.0f;
    float bestConfidence = -1.0f;
    int bestEdits = 1;

    // An apostrophe is typed on purpose (Shift+# on a German keyboard), not
    // by slipping onto a neighboring key, so a word that has one is only
    // ever corrected to another word that has one too ("didn'" ->
    // "didn't"). Without this, edit distance happily traded it away: "it's"
    // -> "Iris", "we're" -> "weird", "didn't" -> "disney" (before the
    // dictionary had "didn't" at all), German "geht's" -> "gehts".
    bool typedHasApostrophe = lower.find(L'\'') != std::wstring::npos;

    // One candidate. It's in the running only if it clears both bars: the
    // weighted distance in absolute terms, and the confidence - the
    // distance relative to the longer of the two words. Confidence (not
    // raw distance) ranks them: two candidates can tie on raw distance
    // (e.g. "hel" is one delete from "he" and one insert from "help")
    // while differing a lot in how *relatively* close they are once
    // length is accounted for - "help" (0.75 confidence) is a much better
    // match for "hel" than "he" (0.67) even though both are a single edit
    // away. Comparing raw distance let whichever got scanned first
    // (shorter candidates, scanned first) win ties it shouldn't have.
    const uint32_t typedMask = LetterMask(lower);
    const Alphabet alphabet = AlphabetOf(lower[0]);
    const TypedWord typedWord(lower, _keyboard, _looseUmlauts);
    _stats = {};
    auto isNoun = [&](std::wstring_view candidate)
    {
        std::wstring capitalized(candidate);
        capitalized[0] = static_cast<wchar_t>(Casing::Upper(capitalized[0]));
        return _dictionary.IsValidCasing(capitalized);
    };
    // What the winner scores at the least (see the first look below): a word
    // that can't reach it, or what the best so far has, isn't measured. A
    // common word close by leads early, and then nearly every rarer one is
    // out by how rare it is - in a list with few first letters (Arabic)
    // that is what keeps this fast.
    float floorScore = -1000.0f;
    constexpr float kScoreLeeway = 0.001f; // rounding never decides
    // A letter left out is measured dearer than it is ranked by.
    auto leftOutLeeway = [&](size_t length) { return length == lower.size() + 1 ? kInsertCost - kSingleInsertCost : 0.0f; };
    // How common a word of this length has to be to reach that score, were
    // it as near as a word can be that isn't the typed one. Worked out anew
    // only when the length or the score to reach is another.
    size_t rareLength = 0;
    float rareScore = 0.0f;
    float rareBelow = 0.0f;
    auto tooRare = [&](uint32_t index, size_t length)
    {
        float toReach = haveBest ? (std::max)(floorScore, bestScore) : floorScore;
        if (length != rareLength || toReach != rareScore)
        {
            rareLength = length;
            rareScore = toReach;
            float nearest = (std::max)(kAccentCost, kDoubledLetterCost * static_cast<float>(
                length > lower.size() ? length - lower.size() : lower.size() - length));
            float needed = (toReach - 1.0f - kScoreLeeway + (nearest - leftOutLeeway(length)) /
                static_cast<float>((std::max)(lower.size(), length))) / kSlipFrequencyWeight;
            rareBelow = needed <= 0.0f ? 0.0f : std::pow(10.0f, (std::min)(needed, 30.0f));
        }
        return static_cast<float>((std::max)(1, _dictionary.FrequencyAt(index))) < rareBelow;
    };
    auto consider = [&](uint32_t index, float sourceLimit, bool firstLook)
    {
        ++_stats.considered;
        std::wstring_view candidate = _dictionary.WordAt(index);
        if (tooRare(index, candidate.size()))
        {
            ++_stats.boundedOut;
            return;
        }
        if (typedHasApostrophe && candidate.find(L'\'') == std::wstring_view::npos)
            return;
        float candidateMaxLen = static_cast<float>((std::max)(lower.size(), candidate.size()));
        // The distance past which the candidate fails one bar or the other
        // (or the limit its source sets) - the cheap bound rules most
        // candidates out, and WeightedEditDistance gives up there for the
        // rest (a little leeway, so rounding never loses a candidate right
        // at the bar).
        float limit = (std::min)({ kMaxEditDistance, (1.0f - kConfidenceThreshold) * candidateMaxLen, sourceLimit }) + 0.01f;
        const float lowerBound = LowerBound(typedMask, lower.size(), _dictionary.LettersAt(index), candidate.size(), alphabet);
        if (lowerBound > limit)
        {
            ++_stats.boundedOut;
            return;
        }
        const float commonness = std::log10(static_cast<float>((std::max)(1, _dictionary.FrequencyAt(index))));
        // The distance past which its score can't be reached any more.
        const float reachable = (1.0f + kSlipFrequencyWeight * commonness + kScoreLeeway -
            (haveBest ? (std::max)(floorScore, bestScore) : floorScore)) * candidateMaxLen + leftOutLeeway(candidate.size());
        const bool reachDecides = reachable < limit;
        // Letters without a bit of their own can be nearer than the bound says
        // (t with a comma is t without its mark): those are measured.
        const bool boundHolds = ((typedMask | _dictionary.LettersAt(index)) & (1u << kOtherLetterBit)) == 0;
        if (reachDecides && (reachable < 0.0f || (boundHolds && lowerBound > reachable)))
        {
            ++_stats.boundedOut;
            return;
        }
        ++_stats.computed;
        int edits = 0;
        float distance = typedWord.DistanceTo(candidate, reachDecides ? reachable : limit, edits);
        if (reachDecides && distance > reachable)
            return;
        if (edits == 1 && candidate.size() == lower.size() + 1 && std::abs(distance - kInsertCost) < 0.001f)
            distance = kSingleInsertCost;
        else if (edits == 1 && candidate.size() == lower.size() + 1 && std::abs(distance - kDoubledLetterCost) < 0.001f)
            distance = kSingleDoubledInsertCost;
        if (_marksLeftOut && edits > 1 && RestoresMarks(lower, candidate, _looseUmlauts))
            edits = 1;
        float candidateConfidence = 1.0f - (distance / candidateMaxLen);
        if (candidateConfidence < kConfidenceThreshold || distance > kMaxEditDistance || distance > sourceLimit + 0.01f)
            return;
        // How common the word is breaks near-ties: "übet" is one
        // transposed pair from the rare "übte" (144) and one adjacent
        // key from "über" (196,855) - the slightly closer match must not
        // beat the far likelier word. Logarithmic and small, so a clearly closer match still
        // wins ("wnat" stays "want", not the more common "what"). An
        // exact tie keeps the candidate seen first: the typed first
        // letter's own bucket comes before the slipped ones, and within a
        // bucket the more frequent word (file order).
        // And every edit beyond the first counts against it, whatever the
        // word's length: the confidence spreads a second slip's cost over
        // the whole word, so that a common word two cheap slips away kept
        // beating the word one letter away ("Abbld": "bald" over "Abbild",
        // "Momnte": "konnte" over "Momente").
        // One slip of a finger (a neighbouring key, a swapped pair, a letter
        // doubled or left out, also the first one) leaves the word itself
        // open, and then how common the word is decides much more: "haten"
        // is "hatten", not "Hafen", "falche" "falsche", not "flache", "eisst"
        // "weisst", not the rare "wisst". Not for an extra letter (deleting
        // one costs more for a reason: "Gibtr" isn't "gibt"), not for a key
        // far from the right one (no slip: "fpt" isn't "fit"), not for two
        // changes ("bewrtung" isn't "Bewegung").
        bool oneSlip = edits == 1 && distance <= kFirstInsertCost + 0.001f &&
            std::abs(distance - kSubstituteDefaultCost) > 0.001f;
        float score = candidateConfidence +
            (oneSlip ? kSlipFrequencyWeight : kFrequencyWeight) * commonness -
            kExtraEditCost * static_cast<float>(edits - 1);
        if (firstLook)
        {
            floorScore = (std::max)(floorScore, score - (nounMeant ? kNotANounCost : 0.0f) - kScoreLeeway);
            return;
        }
        // Asked only of a candidate about to lead: "Angebt" is "Angebot",
        // not "angeht", though the key next to the right one is closer.
        if (nounMeant && (!haveBest || score > bestScore) && !isNoun(candidate))
            score -= kNotANounCost;
        if (!haveBest || score > bestScore)
        {
            haveBest = true;
            bestScore = score;
            best = index;
            bestConfidence = candidateConfidence;
            bestEdits = edits;
        }
    };

    // Which words to measure against. Only words within kMaxLengthDelta of
    // the typed word can pass the bars, and real typos overwhelmingly keep
    // the first letter, so the list is bucketed by first letter and length
    // (Dictionary::WordsBucket) and the typed letter's buckets are the main
    // scan - O(a few buckets) per keystroke, not O(the whole list).
    constexpr float kNoLimit = 1000.0f;
    const size_t n = lower.size();
    // A first look at the commonest words of about this length: it only says
    // what the winner has to score, the scans below decide in their order.
    constexpr size_t kFirstLookWords = 100;
    for (size_t len : { n, n + 1, n - 1 })
    {
        size_t looked = 0;
        for (uint32_t index : _dictionary.WordsBucket(lower[0], len))
        {
            if (++looked > kFirstLookWords)
                break;
            consider(index, kNoLimit, true);
        }
    }
    for (size_t len = n > kMaxLengthDelta ? n - kMaxLengthDelta : 0; len <= n + kMaxLengthDelta; ++len)
    {
        for (uint32_t index : _dictionary.WordsBucket(lower[0], len))
            consider(index, kNoLimit, false);
        // A first letter typed without its dots is under another letter too.
        if (_looseUmlauts && Casing::UmlautOf(lower[0]) != 0)
        {
            for (uint32_t index : _dictionary.WordsBucket(Casing::UmlautOf(lower[0]), len))
                consider(index, kNoLimit, false);
        }
    }

    // The slips a first letter does suffer put the word under another
    // letter, so those are looked at too - the ones a slip reaches, not
    // every letter: "lch" doesn't become "ich", a first letter that's simply
    // wrong is no slip. A neighbouring key ("winnvoll" -> "sinnvoll"), or
    // the first two letters swapped ("hte" -> "the"): then the rest of the
    // word may have one cheap slip of its own ("winvoll") and no more - a
    // word further away than that, under another letter, is guesswork. So
    // its second letter is one of a few (the typed one, a key next to it,
    // the third letter if the two were swapped, the first doubled), which is
    // what keeps these scans small (Dictionary::WordsBucket by two letters).
    // One letter too many in front ("xsinnvoll") or too few ("chnell" ->
    // "schnell"): by direct lookup, since that letter could be any key.
    const float firstSlipLimit = kFirstSubstituteAdjacentCost + kDoubledLetterCost;
    std::wstring seconds(1, lower[1]);
    for (wchar_t second : std::wstring(_keyboard.NeighborsOf(lower[1])) + lower[2])
    {
        if (seconds.find(second) == std::wstring::npos)
            seconds += second;
    }
    const size_t minSlipLen = n > 1 ? n - 1 : 1;
    auto scanPair = [&](wchar_t first, wchar_t second, float sourceLimit)
    {
        for (size_t len = minSlipLen; len <= n + 1; ++len)
        {
            for (uint32_t index : _dictionary.WordsBucket(first, second, len))
                consider(index, sourceLimit, false);
        }
    };
    std::wstring_view neighbors = _keyboard.NeighborsOf(lower[0]);
    for (wchar_t neighbor : neighbors)
    {
        for (wchar_t second : seconds)
            scanPair(neighbor, second, firstSlipLimit);
        if (seconds.find(neighbor) == std::wstring::npos)
            scanPair(neighbor, neighbor, firstSlipLimit);
    }
    if (neighbors.find(lower[1]) == std::wstring_view::npos)
        scanPair(lower[1], lower[0], kFirstTransposeCost + kDoubledLetterCost);
    int64_t shorter = _dictionary.Find(std::wstring_view(lower).substr(1));
    if (shorter >= 0)
        consider(static_cast<uint32_t>(shorter), kNoLimit, false);
    std::wstring longer = L" " + lower;
    for (wchar_t key : _keyboard.Keys())
    {
        longer[0] = key;
        int64_t index = _dictionary.Find(longer);
        if (index >= 0)
            consider(static_cast<uint32_t>(index), kNoLimit, false);
    }

    if (!haveBest)
        return std::nullopt;

    // The dictionary's index is lowercase - restore real casing (e.g.
    // German nouns like "Haus") for the actual suggestion text.
    return Suggestion{ _dictionary.CanonicalCasingOf(std::wstring(_dictionary.WordAt(best))), bestConfidence, bestEdits };
}
