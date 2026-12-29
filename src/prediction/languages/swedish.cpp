#include "swedish.h"

#include <algorithm>
#include <string_view>
#include <utility>

// Swedish. The letters a ring, a umlaut and o umlaut have keys of their own,
// yet are typed without their marks by someone on a foreign keyboard ("nar"
// for "n\u00e4r"), so a word the list doesn't have is read with them put
// back. Nouns take their article as an ending ("huset", "bilarna"), verbs
// their tenses, both the genitive or passive s, and words are written
// together ("sjukhuss\u00e4ng"): far more than a list holds, so both are
// left as typed.
namespace
{
    // What the word an ending goes on may be: the part before the ending
    // itself, or with the a or e the ending replaced, or with the e of its
    // last syllable ("cykl-ar" from "cykel").
    constexpr int kStem = 1;
    constexpr int kWithA = 2;
    constexpr int kWithE = 4;
    constexpr int kDroppedE = 8;

    struct Ending
    {
        std::wstring_view text;
        int bases;
    };

    // Endings of nouns, adjectives and verbs, longest first.
    constexpr Ending kEndings[] = {
        { L"arnas", kStem | kWithE | kDroppedE }, { L"ernas", kStem }, { L"ornas", kWithA },
        { L"arna", kStem | kWithE | kDroppedE }, { L"erna", kStem }, { L"orna", kWithA },
        { L"ande", kStem | kWithA }, { L"ende", kStem | kWithA }, { L"ades", kStem | kWithA },
        { L"aste", kStem }, { L"are", kStem | kWithA }, { L"ast", kStem }, { L"ade", kStem | kWithA },
        { L"dde", kStem }, { L"ats", kStem | kWithA }, { L"rna", kStem },
        { L"en", kStem | kWithE }, { L"et", kStem | kWithE | kDroppedE }, { L"ar", kStem | kWithA | kWithE | kDroppedE },
        { L"er", kStem | kWithA }, { L"or", kWithA },
        { L"at", kStem | kWithA }, { L"an", kStem | kWithA }, { L"ad", kStem | kWithA }, { L"de", kStem | kWithA },
        { L"te", kStem | kWithA }, { L"da", kStem }, { L"ta", kStem }, { L"dd", kStem }, { L"tt", kStem },
        { L"a", kStem }, { L"n", kStem }, { L"t", kStem | kWithA }, { L"r", kStem }, { L"d", kStem } };

    class SwedishRules final : public LanguageRules
    {
    public:
        SwedishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool TypedWithoutMarks() const override { return true; }

        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const override
        {
            if (lowerWord.size() < 2 || _words.Contains(lowerWord))
                return {};
            std::vector<size_t> at;
            for (size_t i = 0; i < lowerWord.size(); ++i)
            {
                wchar_t c = lowerWord[i];
                if (c == L'a' || c == L'o' || c == L'e')
                    at.push_back(i);
                else if (c > L'z')
                    return {}; // typed with marks: the keyboard has them
            }
            if (at.empty() || at.size() > kMaxMarkable)
                return {};
            std::wstring best;
            int bestFrequency = 0;
            std::wstring variant = lowerWord;
            Try(lowerWord, at, 0, variant, best, bestFrequency);
            if (best.empty() || bestFrequency < (lowerWord.size() == 2 ? kMinShortVariant : kMinVariant))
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
        static constexpr size_t kMaxMarkable = 5;
        static constexpr int kMinVariant = 30;
        static constexpr int kMinShortVariant = 10000;
        static constexpr float kOwnRatio = 5.0f;
        static constexpr float kNameRatio = 20.0f;
        static constexpr size_t kMinStem = 3;
        static constexpr int kBaseMinFrequency = 20;
        static constexpr int kDroppedEMinFrequency = 100;
        static constexpr int kLeftOutMinFrequency = 500;
        static constexpr int kCompoundMinFrequency = 30;
        static constexpr int kFormBaseMinFrequency = 100;
        static constexpr int kBuiltMinFrequency = 10;
        static constexpr size_t kMinPart = 3;
        static constexpr size_t kMinCompound = 7;
        // A tail of three letters only if it is a very common word.
        static constexpr int kShortTailMinFrequency = 5000;

        // "o-" in front of a word ("ov\u00e4nlig").
        bool IsNegation(const std::wstring &lowerWord) const
        {
            return lowerWord.size() > kMinPart + 2 && lowerWord[0] == L'o' &&
                _words.FrequencyOf(lowerWord.substr(1)) >= kCompoundMinFrequency;
        }

        bool IsWord(const std::wstring &lowerWord, int minFrequency) const
        {
            return lowerWord.size() >= kMinStem && _words.FrequencyOf(lowerWord) >= minFrequency;
        }

        void Try(const std::wstring &typed, const std::vector<size_t> &at, size_t next, std::wstring &variant,
            std::wstring &best, int &bestFrequency) const
        {
            if (next == at.size())
            {
                int frequency = variant == typed ? 0 : _words.FrequencyOf(variant);
                if (frequency > bestFrequency)
                {
                    best = variant;
                    bestFrequency = frequency;
                }
                return;
            }
            size_t i = at[next];
            std::wstring_view letters = typed[i] == L'a' ? std::wstring_view(L"a\x00E5\x00E4")
                : typed[i] == L'o' ? std::wstring_view(L"o\x00F6") : std::wstring_view(L"e\x00E9");
            for (wchar_t letter : letters)
            {
                variant[i] = letter;
                Try(typed, at, next + 1, variant, best, bestFrequency);
            }
            variant[i] = typed[i];
        }

        // How much of the word is its stem if it is a form of a listed word,
        // else 0. The word the ending goes on may have lost its last vowel
        // ("flick-or" from "flicka", "cykl-ar" from "cykel").
        size_t InflectedStem(const std::wstring &lowerWord) const
        {
            if (LacksLetterOfCommonWord(lowerWord))
                return 0;
            for (const Ending &ending : kEndings)
            {
                size_t minStem = ending.text.size() == 1 ? kMinStem + 1 : kMinStem;
                if (lowerWord.size() < ending.text.size() + minStem || !lowerWord.ends_with(ending.text))
                    continue;
                std::wstring stem = lowerWord.substr(0, lowerWord.size() - ending.text.size());
                if (((ending.bases & kStem) != 0 && IsWord(stem, kFormBaseMinFrequency)) ||
                    ((ending.bases & kWithA) != 0 && IsWord(stem + L'a', kFormBaseMinFrequency)) ||
                    ((ending.bases & kWithE) != 0 && IsWord(stem + L'e', kFormBaseMinFrequency)))
                {
                    return stem.size();
                }
                wchar_t last = stem.back();
                if ((ending.bases & kDroppedE) != 0 && (last == L'l' || last == L'r' || last == L'n') &&
                    std::wstring_view(L"aeiouy\x00E5\x00E4\x00F6").find(stem[stem.size() - 2]) == std::wstring_view::npos &&
                    IsWord(stem.substr(0, stem.size() - 1) + L'e' + last, kDroppedEMinFrequency))
                {
                    return stem.size() - 1;
                }
            }
            return 0;
        }

        // Whether one letter put in gives a word everyone writes: then it
        // is rather that word with a letter left out ("komer", "stanade")
        // than a form the list lacks.
        bool LacksLetterOfCommonWord(const std::wstring &lowerWord) const
        {
            static const std::wstring_view kLetters = L"abcdefghijklmnopqrstuvwxyz\x00E5\x00E4\x00F6";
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

        // The first part of a compound: a word, a word with the linking s
        // ("dags-"), a word without its last a ("skol-"), or itself two parts.
        bool IsHead(const std::wstring &head, int minFrequency, int depth) const
        {
            if (head.size() < kMinPart)
                return false;
            if (IsWord(head, minFrequency) || IsWord(head + L'a', minFrequency))
                return true;
            if (head.back() == L's' && head.size() > kMinPart &&
                (IsWord(head.substr(0, head.size() - 1), minFrequency) || (depth > 0 && Splits(head.substr(0, head.size() - 1), minFrequency, depth - 1))))
            {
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
            return IsWord(tail, minFrequency) || (tail.size() > kMinPart + 1 && FormOf(tail).stem > 0);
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

std::unique_ptr<LanguageRules> MakeSwedishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<SwedishRules>(words, std::move(counts));
}
