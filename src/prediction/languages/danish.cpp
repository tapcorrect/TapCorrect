#include "danish.h"

#include <algorithm>
#include <string_view>
#include <utility>

// Danish. Nouns take their article as an ending ("huset", "bilerne"),
// adjectives and verbs their forms, nouns the genitive s, and words are
// written together ("sygehusseng"): far more than a list holds, so both are
// left as typed. The letters ae (0x00E6), o with stroke (0x00F8) and a ring
// (0x00E5) have keys of their own; without them they are written "ae", "oe"
// and "aa" or as the plain letter ("paa", "pa" for "p\x00e5"), so a word the
// list doesn't have is read with them put back.
namespace
{
    // What the word an ending goes on may be: the part before the ending
    // itself, with the e the ending replaced, without the consonant doubled
    // before it ("kat-ten"), or with the e of its last syllable
    // ("cykl-er" from "cykel", "gaml-e" from "gammel").
    constexpr int kStem = 1;
    constexpr int kWithE = 2;
    constexpr int kDoubled = 4;
    constexpr int kDroppedE = 8;
    constexpr int kAll = kStem | kWithE | kDoubled | kDroppedE;

    struct Ending
    {
        std::wstring_view text;
        int bases;
    };

    // Endings of nouns, adjectives and verbs, longest first.
    constexpr Ending kEndings[] = {
        { L"ernes", kStem | kDoubled | kDroppedE }, { L"erne", kStem | kDoubled | kDroppedE },
        { L"enes", kStem | kDoubled | kDroppedE }, { L"ende", kStem | kWithE | kDoubled },
        { L"edes", kStem | kWithE | kDoubled }, { L"este", kStem | kDoubled },
        { L"ene", kStem | kDoubled | kDroppedE }, { L"rne", kStem }, { L"ede", kStem | kWithE | kDoubled },
        { L"ere", kStem | kDoubled }, { L"est", kStem | kDoubled }, { L"ens", kAll }, { L"ets", kAll },
        { L"ers", kAll }, { L"tes", kStem }, { L"en", kAll }, { L"et", kAll }, { L"er", kAll },
        { L"es", kStem | kWithE | kDoubled }, { L"te", kStem }, { L"st", kStem },
        { L"e", kStem | kDoubled | kDroppedE }, { L"n", kStem }, { L"r", kStem }, { L"t", kStem } };

    class DanishRules final : public LanguageRules
    {
    public:
        DanishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool TypedWithoutMarks() const override { return true; }

        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const override
        {
            if (lowerWord.size() < 2 || _words.Contains(lowerWord))
                return {};
            // Typed with these letters: the keyboard has them.
            if (lowerWord.find_first_of(L"\x00E6\x00F8\x00E5") != std::wstring::npos)
                return {};
            if (std::count_if(lowerWord.begin(), lowerWord.end(), [](wchar_t c) { return c == L'a' || c == L'o'; }) >
                kMaxMarkable)
            {
                return {};
            }
            std::wstring best;
            int bestFrequency = 0;
            std::wstring variant;
            Try(lowerWord, 0, variant, best, bestFrequency);
            if (best.empty())
                return {};
            // A name keeps "aa" ("Aagaard"): with a capital only into a very
            // common word.
            bool commonOnly = lowerWord.size() == 2 || (capitalized && lowerWord.find(L"aa") != std::wstring::npos);
            if (bestFrequency < (commonOnly ? kMinCommonVariant : kMinVariant))
                return {};
            // A word only the counts know, about as much as its variant,
            // is that word; so is a name, with a capital.
            float own = _counts->CountOf(lowerWord);
            float ratio = capitalized ? kNameRatio : kOwnRatio;
            if (own > 0.0f && own * ratio > _counts->CountOf(best))
                return {};
            return best;
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (size_t stem = InflectedStem(lowerWord))
                return { stem, false, false };
            // The genitive or passive s on a word or one of its forms.
            if (lowerWord.size() >= kMinStem + 2 && lowerWord.back() == L's')
            {
                std::wstring base = lowerWord.substr(0, lowerWord.size() - 1);
                if (IsWord(base, kBaseMinFrequency) || InflectedStem(base) > 0)
                    return { base.size(), false, false };
            }
            // A form of a compound: "stilarten" from "stil" and "art".
            if (size_t stem = CompoundFormStem(lowerWord))
                return { stem, false, false };
            return {};
        }

        bool IsCompound(const std::wstring &lowerWord) const override
        {
            return Splits(lowerWord, kCompoundMinFrequency, 2) || IsNegation(lowerWord);
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            return Splits(lowerWord, kBuiltMinFrequency, 2) || FormOf(lowerWord).stem > 0;
        }

        bool IsDerived(const std::wstring &lowerWord) const override
        {
            return FormOf(lowerWord).stem > 0 || IsCompound(lowerWord);
        }

    private:
        static constexpr int kMaxMarkable = 5;
        static constexpr int kMinVariant = 30;
        static constexpr int kMinCommonVariant = 10000;
        static constexpr float kOwnRatio = 5.0f;
        static constexpr float kNameRatio = 20.0f;
        static constexpr size_t kMinStem = 3;
        static constexpr int kBaseMinFrequency = 20;
        static constexpr int kDroppedEMinFrequency = 100;
        static constexpr int kLeftOutMinFrequency = 500;
        static constexpr int kCompoundMinFrequency = 30;
        static constexpr int kFormBaseMinFrequency = 50;
        static constexpr int kBuiltMinFrequency = 10;
        static constexpr size_t kMinPart = 3;
        static constexpr size_t kMinCompound = 7;
        // A tail of three letters only if it is a very common word.
        static constexpr int kShortTailMinFrequency = 2000;

        // "u" in front of a word ("uvenlig").
        bool IsNegation(const std::wstring &lowerWord) const
        {
            return lowerWord.size() > kMinPart + 2 && lowerWord[0] == L'u' &&
                _words.FrequencyOf(lowerWord.substr(1)) >= kCompoundMinFrequency;
        }

        bool IsWord(const std::wstring &lowerWord, int minFrequency) const
        {
            return lowerWord.size() >= kMinStem && _words.FrequencyOf(lowerWord) >= minFrequency;
        }

        // Every reading of the typed word from position at on, with each
        // letter as typed or replaced.
        void Try(const std::wstring &typed, size_t at, std::wstring &variant, std::wstring &best, int &bestFrequency) const
        {
            if (at == typed.size())
            {
                int frequency = variant == typed ? 0 : _words.FrequencyOf(variant);
                if (frequency > bestFrequency)
                {
                    best = variant;
                    bestFrequency = frequency;
                }
                return;
            }
            auto with = [&](wchar_t letter, size_t taken)
            {
                variant.push_back(letter);
                Try(typed, at + taken, variant, best, bestFrequency);
                variant.pop_back();
            };
            wchar_t c = typed[at];
            wchar_t next = at + 1 < typed.size() ? typed[at + 1] : L'\0';
            with(c, 1);
            if (c == L'a')
            {
                with(0x00E5, 1);
                with(0x00E6, 1);
                if (next == L'a')
                    with(0x00E5, 2);
                else if (next == L'e')
                    with(0x00E6, 2);
            }
            else if (c == L'o')
            {
                with(0x00F8, 1);
                if (next == L'e')
                    with(0x00F8, 2);
            }
        }

        // How much of the word is its stem if it is a form of a listed word,
        // else 0.
        size_t InflectedStem(const std::wstring &lowerWord) const
        {
            if (LacksLetterOfCommonWord(lowerWord) || IsSwapOfCommonWord(lowerWord))
                return 0;
            static const std::wstring_view kVowels = L"aeiouy\x00E6\x00F8\x00E5";
            for (const Ending &ending : kEndings)
            {
                size_t minStem = ending.text.size() == 1 ? kMinStem + 1 : kMinStem;
                if (lowerWord.size() < ending.text.size() + minStem || !lowerWord.ends_with(ending.text))
                    continue;
                std::wstring stem = lowerWord.substr(0, lowerWord.size() - ending.text.size());
                wchar_t last = stem.back();
                // "-n" and "-r" go on a stem ending in e ("gade-n",
                // "gade-r"), a single letter never doubles the one before.
                if (ending.text.size() == 1 && (ending.text[0] == last || (ending.text != L"e" && ending.text != L"t" && last != L'e')))
                    continue;
                if (((ending.bases & kStem) != 0 && IsWord(stem, kFormBaseMinFrequency)) ||
                    ((ending.bases & kWithE) != 0 && IsWord(stem + L'e', kFormBaseMinFrequency)))
                {
                    return stem.size();
                }
                if ((ending.bases & kDoubled) != 0 && stem.size() > kMinStem && last == stem[stem.size() - 2] &&
                    kVowels.find(last) == std::wstring_view::npos &&
                    IsWord(stem.substr(0, stem.size() - 1), kFormBaseMinFrequency))
                {
                    return stem.size() - 1;
                }
                if ((ending.bases & kDroppedE) != 0 && (last == L'l' || last == L'r' || last == L'n') &&
                    kVowels.find(stem[stem.size() - 2]) == std::wstring_view::npos)
                {
                    std::wstring base = stem.substr(0, stem.size() - 1);
                    // "cykl" from "cykel", "gaml" from "gammel".
                    if (IsWord(base + L'e' + last, kDroppedEMinFrequency) ||
                        IsWord(base + base.back() + L'e' + last, kDroppedEMinFrequency))
                    {
                        return base.size();
                    }
                }
            }
            return 0;
        }

        // As InflectedStem, for an ending on the second part of a compound.
        size_t CompoundFormStem(const std::wstring &lowerWord) const
        {
            if (lowerWord.size() < kMinCompound || LacksLetterOfCommonWord(lowerWord) || IsSwapOfCommonWord(lowerWord))
                return 0;
            for (size_t split = kMinPart; split + kMinPart < lowerWord.size(); ++split)
            {
                std::wstring tail = lowerWord.substr(split);
                size_t stem = tail.size() > kMinPart + 1 ? InflectedStem(tail) : 0;
                if (stem > kMinPart - 1 && IsHead(lowerWord.substr(0, split), kCompoundMinFrequency, 1))
                    return split + stem;
            }
            return 0;
        }

        // Two letters typed the wrong way round ("sammne" for "sammen").
        bool IsSwapOfCommonWord(const std::wstring &lowerWord) const
        {
            std::wstring swapped = lowerWord;
            for (size_t i = 0; i + 1 < swapped.size(); ++i)
            {
                if (swapped[i] == swapped[i + 1])
                    continue;
                std::swap(swapped[i], swapped[i + 1]);
                if (_words.FrequencyOf(swapped) >= kLeftOutMinFrequency)
                    return true;
                std::swap(swapped[i], swapped[i + 1]);
            }
            return false;
        }

        // Whether one letter put in gives a word everyone writes: then it
        // is rather that word with a letter left out ("komer") than a form
        // the list lacks.
        bool LacksLetterOfCommonWord(const std::wstring &lowerWord) const
        {
            static const std::wstring_view kLetters = L"abcdefghijklmnopqrstuvwxyz\x00E6\x00F8\x00E5";
            for (size_t at = 1; at < lowerWord.size(); ++at)
            {
                std::wstring longer = lowerWord.substr(0, at) + L' ' + lowerWord.substr(at);
                for (wchar_t letter : kLetters)
                {
                    longer[at] = letter;
                    if (_words.FrequencyOf(longer) >= kLeftOutMinFrequency)
                        return true;
                }
            }
            return false;
        }

        // The first part of a compound: a word, a word with the linking s or
        // e ("dags-", "hunde-"), or itself two parts.
        bool IsHead(const std::wstring &head, int minFrequency, int depth) const
        {
            if (head.size() < kMinPart)
                return false;
            if (IsWord(head, minFrequency))
                return true;
            if ((head.back() == L's' || head.back() == L'e') && head.size() > kMinPart)
            {
                std::wstring base = head.substr(0, head.size() - 1);
                if (IsWord(base, minFrequency) || (depth > 0 && Splits(base, minFrequency, depth - 1)))
                    return true;
            }
            return depth > 0 && Splits(head, minFrequency, depth - 1);
        }

        bool IsTail(const std::wstring &tail, int minFrequency) const
        {
            if (tail.size() < kMinPart)
                return false;
            if (tail.size() == kMinPart)
                return _words.FrequencyOf(tail) >= kShortTailMinFrequency;
            return IsWord(tail, minFrequency) || (tail.size() > kMinPart + 1 && InflectedStem(tail) > 0);
        }

        bool Splits(const std::wstring &lowerWord, int minFrequency, int depth) const
        {
            if (lowerWord.size() < kMinCompound)
                return false;
            for (size_t split = kMinPart; split + kMinPart <= lowerWord.size(); ++split)
            {
                if (IsTail(lowerWord.substr(split), minFrequency) && IsHead(lowerWord.substr(0, split), minFrequency, depth))
                    return true;
            }
            return false;
        }

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakeDanishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<DanishRules>(words, std::move(counts));
}
