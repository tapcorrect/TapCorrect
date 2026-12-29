#include "hebrew.h"

#include <algorithm>
#include <string>
#include <vector>

// Hebrew. Examples are written here in Latin letters. Three things no word
// list covers:
// - the words for "and", "the", "in", "as", "to", "from" and "that" are one
//   or two letters written in front of the next word, also several at once
//   ("u-kshe-ha-"), so there are far more written words than any list holds;
// - pronouns and plural endings hang onto the end of a word;
// - a vowel may be written with a vav or yod or left out, and both spellings
//   are right.
namespace
{
    constexpr wchar_t kVav = 0x05D5;
    constexpr wchar_t kYod = 0x05D9;
    constexpr wchar_t kAlef = 0x05D0;
    constexpr wchar_t kTav = 0x05EA;

    // A stem this common makes a word with prefixes surely a word: not even
    // a slip away from another one is it corrected.
    constexpr int kSureStem = 100;
    // With a less common one it is a word unless one slip away from another.
    constexpr int kSomeStem = 30;
    // Enough to doubt a correction that needs more than one slip.
    constexpr int kLooseStem = 5;
    // A few letters in front of almost any short string make some word: a stem
    // of two letters only counts when it is very common, one of three when it
    // is common.
    constexpr int kStemOfTwo = 5000;
    constexpr int kStemOfThree = 300;
    // The other spelling of a word (with or without a vav or yod): how common
    // the listed one has to be, for a typed word the counts have seen and for
    // one they haven't - most of those are typos.
    constexpr int kTwinOfSeen = 30;
    constexpr int kTwinOfUnseen = 10000;
    constexpr size_t kShortestTwin = 4;

    // How common a word has to be for a typed word that is one slip from it
    // to count as that typo: letters swapped, one doubled, one left out.
    constexpr int kSwappedWord = 1000;
    constexpr int kDoubledWord = 10000;
    constexpr int kLongerWord = 10000;

    // Pronouns and plural endings hung onto a word, the bare word first. A
    // word the list lacks is a form of its stem when the list has this many
    // of the other ones.
    constexpr const wchar_t *kEndings[] = { L"", L"\x05D4", L"\x05D5", L"\x05D9", L"\x05DA", L"\x05DD", L"\x05DF", L"\x05EA",
        L"\x05E0\x05D5", L"\x05EA\x05D9", L"\x05EA\x05DD", L"\x05DB\x05DD", L"\x05D4\x05DD", L"\x05D9\x05D5", L"\x05D9\x05D4",
        L"\x05D9\x05DA", L"\x05D9\x05DD", L"\x05D5\x05EA", L"\x05EA\x05D5", L"\x05EA\x05D4", L"\x05E0\x05D9", L"\x05D4\x05D5" };
    constexpr size_t kShortestInflected = 4;
    constexpr int kListedForms = 3;
    constexpr int kListedForm = 10;

    // What may stand in front of a word: "and", then "that" or "when", then a
    // preposition or "the". "In the", "as the" and "to the" are written as
    // the preposition alone.
    std::vector<std::wstring> MakePrefixes()
    {
        const std::wstring he(1, 0x05D4), bet(1, 0x05D1), kaf(1, 0x05DB), lamed(1, 0x05DC), mem(1, 0x05DE), shin(1, 0x05E9);
        std::vector<std::wstring> prefixes;
        for (const std::wstring &vav : { std::wstring(), std::wstring(1, kVav) })
        {
            for (const std::wstring &that : { std::wstring(), shin, kaf + shin, mem + shin, lamed + kaf + shin })
            {
                for (const std::wstring &preposition :
                    { std::wstring(), he, bet, kaf, lamed, mem, mem + he, mem + bet, mem + lamed })
                {
                    std::wstring prefix = vav + that + preposition;
                    if (!prefix.empty() && std::find(prefixes.begin(), prefixes.end(), prefix) == prefixes.end())
                        prefixes.push_back(std::move(prefix));
                }
            }
        }
        std::stable_sort(prefixes.begin(), prefixes.end(),
            [](const std::wstring &a, const std::wstring &b) { return a.size() < b.size(); });
        return prefixes;
    }

    class HebrewRules final : public LanguageRules
    {
    public:
        HebrewRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        // A geresh makes a sound Hebrew has no letter for: foreign words and
        // names, of which the list has few.
        bool StaysAsTyped(const std::wstring &word, bool) const override
        {
            return word.size() == 1 || word.find_first_of(L"'\x2019\x05F3") != std::wstring::npos;
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < 3)
                return {};
            // One slip from a common word it is taken for that slip, not for
            // a word the list lacks.
            if (IsOneSlipFromCommon(lowerWord))
                return {};
            if (HasOtherSpelling(lowerWord, _counts->CountOf(lowerWord) > 0.0f ? kTwinOfSeen : kTwinOfUnseen))
                return { lowerWord.size(), false, true };
            int best = StemFrequency(lowerWord);
            if (best >= kSureStem || IsInflected(lowerWord))
                return { lowerWord.size(), false, true };
            if (best >= kSomeStem)
                return { lowerWord.size(), false, false };
            return {};
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            return lowerWord.size() >= 3 && StemFrequency(lowerWord) >= kLooseStem;
        }

    private:
        // Two letters swapped, a letter left out or one typed twice, against
        // a word common enough. A letter left out or doubled needs a more
        // common one: many real words are a letter apart.
        bool IsOneSlipFromCommon(const std::wstring &word) const
        {
            std::wstring other = word;
            for (size_t i = 0; i + 1 < word.size(); ++i)
            {
                if (word[i] != word[i + 1])
                {
                    std::swap(other[i], other[i + 1]);
                    if (_words.FrequencyOf(other) >= kSwappedWord)
                        return true;
                    std::swap(other[i], other[i + 1]);
                }
                else
                {
                    other.erase(i, 1);
                    if (_words.FrequencyOf(other) >= kDoubledWord)
                        return true;
                    other = word;
                }
            }
            for (size_t i = 0; i <= word.size(); ++i)
            {
                other.assign(word, 0, i);
                other += L' ';
                other.append(word, i);
                for (wchar_t letter = kAlef; letter <= kTav; ++letter)
                {
                    other[i] = letter;
                    if (_words.FrequencyOf(other) >= kLongerWord)
                        return true;
                }
            }
            return false;
        }

        bool IsInflected(const std::wstring &word) const
        {
            for (const wchar_t *suffix : kEndings)
            {
                std::wstring_view end(suffix);
                if (end.empty() || word.size() < end.size() + kShortestInflected || !word.ends_with(end))
                    continue;
                std::wstring stem = word.substr(0, word.size() - end.size());
                int members = 0;
                for (const wchar_t *other : kEndings)
                {
                    if (std::wstring_view(other) == end)
                        continue;
                    std::wstring form = stem + other;
                    // The bare stem ends in the final form of its letter,
                    // which comes right before the middle form.
                    if (!*other)
                    {
                        wchar_t &last = form.back();
                        if (last == 0x05DB || last == 0x05DE || last == 0x05E0 || last == 0x05E4 || last == 0x05E6)
                            last -= 1;
                    }
                    if (_words.FrequencyOf(form) >= kListedForm && ++members >= kListedForms)
                        return true;
                }
            }
            return false;
        }

        // A word of the list one vav or yod apart, inside the word: the other
        // spelling of it.
        bool HasOtherSpelling(const std::wstring &lowerWord, int minFrequency) const
        {
            if (lowerWord.size() < kShortestTwin)
                return false;
            std::wstring other;
            for (size_t i = 1; i < lowerWord.size(); ++i)
            {
                for (wchar_t letter : { kVav, kYod })
                {
                    other = lowerWord;
                    other.insert(i, 1, letter);
                    if (_words.FrequencyOf(other) >= minFrequency)
                        return true;
                }
                if (i + 1 < lowerWord.size() && (lowerWord[i] == kVav || lowerWord[i] == kYod))
                {
                    other = lowerWord;
                    other.erase(i, 1);
                    if (_words.FrequencyOf(other) >= minFrequency)
                        return true;
                }
            }
            return false;
        }

        // How common the commonest word is that lowerWord is, with prefixes
        // in front; 0 if it is none.
        int StemFrequency(const std::wstring &lowerWord) const
        {
            static const std::vector<std::wstring> prefixes = MakePrefixes();
            int best = 0;
            std::wstring stem;
            for (const std::wstring &prefix : prefixes)
            {
                if (lowerWord.size() < prefix.size() + 2 || !lowerWord.starts_with(prefix))
                    continue;
                stem.assign(lowerWord, prefix.size());
                int frequency = _words.FrequencyOf(stem);
                // A word beginning with vav doubles it behind a prefix.
                if (frequency == 0 && stem.size() > 2 && stem[0] == kVav && stem[1] == kVav)
                {
                    stem.erase(0, 1);
                    frequency = _words.FrequencyOf(stem);
                }
                if ((stem.size() == 2 && frequency < kStemOfTwo) || (stem.size() == 3 && frequency < kStemOfThree))
                    continue;
                best = (std::max)(best, frequency);
            }
            return best;
        }

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakeHebrewRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<HebrewRules>(words, std::move(counts));
}
