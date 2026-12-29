#include "norwegian.h"

#include <string_view>
#include <vector>

// Norwegian (Bokmal). ae, o with stroke and a ring have keys of their own,
// yet are typed without their marks by someone on a foreign keyboard ("nar"
// for "n\u00e5r"), also written out as "ae", "oe" and "aa", so a word the
// list doesn't have is read with them put back. Nouns take their article as
// an ending ("huset", "bilene"), verbs their tenses, both the genitive or
// passive s, and words are written together ("sykehusseng"): far more than
// a list holds, so both are left as typed.
namespace
{
    // What the word an ending goes on may be: the part before the ending
    // itself, or with the e the ending replaced, or with the e of its last
    // syllable ("sykl-er" from "sykkel", "vintr-e" from "vinter").
    constexpr int kStem = 1;
    constexpr int kWithE = 2;
    constexpr int kDroppedE = 4;

    struct Ending
    {
        std::wstring_view text;
        int bases;
    };

    // Endings of nouns, adjectives and verbs, longest first. Both genders of
    // the definite form ("boken", "boka").
    constexpr Ending kEndings[] = {
        { L"enes", kStem | kWithE | kDroppedE }, { L"ende", kStem | kWithE }, { L"ene", kStem | kWithE | kDroppedE },
        { L"ens", kStem | kWithE }, { L"ets", kStem | kWithE }, { L"ers", kStem | kWithE | kDroppedE },
        { L"ere", kStem | kWithE | kDroppedE }, { L"est", kStem | kDroppedE }, { L"este", kStem | kDroppedE },
        { L"en", kStem | kWithE }, { L"et", kStem | kWithE | kDroppedE }, { L"er", kStem | kWithE | kDroppedE },
        { L"es", kStem | kWithE }, { L"te", kStem | kWithE }, { L"de", kStem | kWithE }, { L"dde", kStem },
        { L"a", kStem | kWithE }, { L"e", kStem | kDroppedE }, { L"r", kStem }, { L"t", kStem | kWithE },
        { L"n", kStem }, { L"d", kStem } };

    class NorwegianRules final : public LanguageRules
    {
    public:
        NorwegianRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool TypedWithoutMarks() const override { return true; }

        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const override
        {
            if (lowerWord.size() < 2 || _words.Contains(lowerWord))
                return {};
            size_t markable = 0;
            for (wchar_t c : lowerWord)
            {
                if (c == L'a' || c == L'o' || c == L'e')
                    ++markable;
                else if (c > L'z')
                    return {}; // typed with marks: the keyboard has them
            }
            if (markable == 0 || markable > kMaxMarkable)
                return {};
            std::wstring best;
            int bestFrequency = 0;
            std::wstring variant;
            Try(lowerWord, 0, variant, best, bestFrequency);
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
        static constexpr int kDoubledMinFrequency = 500;
        static constexpr int kCompoundMinFrequency = 30;
        static constexpr int kFormBaseMinFrequency = 100;
        static constexpr size_t kLongStem = 5;
        static constexpr int kLongBaseMinFrequency = 10;
        static constexpr int kBuiltMinFrequency = 10;
        static constexpr size_t kMinPart = 3;
        static constexpr size_t kMinCompound = 7;
        // A tail of three letters only if it is a very common word.
        static constexpr int kShortTailMinFrequency = 5000;

        // "u-" in front of a word ("uvanlig").
        bool IsNegation(const std::wstring &lowerWord) const
        {
            return lowerWord.size() > kMinPart + 2 && lowerWord[0] == L'u' &&
                _words.FrequencyOf(lowerWord.substr(1)) >= kCompoundMinFrequency;
        }

        bool IsWord(const std::wstring &lowerWord, int minFrequency) const
        {
            return lowerWord.size() >= kMinStem && _words.FrequencyOf(lowerWord) >= minFrequency;
        }

        // Every reading of typed[at..] with the letters put back, after
        // what variant holds; the commonest listed one wins.
        void Try(const std::wstring &typed, size_t at, std::wstring &variant, std::wstring &best,
            int &bestFrequency) const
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
            wchar_t next = at + 1 < typed.size() ? typed[at + 1] : 0;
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
            else if (c == L'e')
            {
                with(0x00E9, 1);
            }
        }

        // How much of the word is its stem if it is a form of a listed word,
        // else 0.
        size_t InflectedStem(const std::wstring &lowerWord) const
        {
            if (LacksLetterOfCommonWord(lowerWord) || DoublesLetterOfCommonWord(lowerWord))
                return 0;
            for (const Ending &ending : kEndings)
            {
                size_t minStem = ending.text.size() == 1 ? kMinStem + 1 : kMinStem;
                if (lowerWord.size() < ending.text.size() + minStem || !lowerWord.ends_with(ending.text))
                    continue;
                std::wstring stem = lowerWord.substr(0, lowerWord.size() - ending.text.size());
                // A long stem is hardly met by chance, so a rarer one will do.
                int minBase = stem.size() >= kLongStem && ending.text.size() > 1 ? kLongBaseMinFrequency
                    : kFormBaseMinFrequency;
                if (((ending.bases & kStem) != 0 && IsWord(stem, minBase)) ||
                    ((ending.bases & kWithE) != 0 && IsWord(stem + L'e', minBase)))
                {
                    return stem.size();
                }
                // Another form of the same long word is listed: this one is
                // a form too, though the word itself is not.
                if (stem.size() >= kLongStem && ending.text.size() > 1 && HasSiblingForm(stem, ending.text))
                    return stem.size();
                wchar_t last = stem.back();
                if ((ending.bases & kDroppedE) != 0 && (last == L'l' || last == L'r' || last == L'n') &&
                    !IsVowel(stem[stem.size() - 2]))
                {
                    std::wstring head = stem.substr(0, stem.size() - 1);
                    // "sykl" from "sykkel", "gaml" from "gammel": the
                    // consonant before the dropped e is doubled.
                    if (IsWord(head + L'e' + last, kDroppedEMinFrequency) ||
                        IsWord(head + head.back() + L'e' + last, kDroppedEMinFrequency))
                    {
                        return head.size();
                    }
                }
            }
            return 0;
        }

        bool HasSiblingForm(const std::wstring &stem, std::wstring_view ending) const
        {
            for (std::wstring_view other : { L"en", L"et", L"er", L"ene" })
            {
                if (other != ending && IsWord(stem + std::wstring(other), kLongBaseMinFrequency))
                    return true;
            }
            return false;
        }

        static bool IsVowel(wchar_t c)
        {
            return std::wstring_view(L"aeiouy\x00E5\x00E6\x00F8").find(c) != std::wstring_view::npos;
        }

        // Whether one letter put in gives a word everyone writes: then it
        // is rather that word with a letter left out than a form the list
        // lacks.
        bool LacksLetterOfCommonWord(const std::wstring &lowerWord) const
        {
            static const std::wstring_view kLetters = L"abcdefghijklmnopqrstuvwxyz\x00E5\x00E6\x00F8";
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

        // Whether taking one of two equal letters out gives a word everyone
        // writes: then it is rather that word with a letter typed twice than
        // a form or a compound the list lacks.
        bool DoublesLetterOfCommonWord(const std::wstring &lowerWord) const
        {
            for (size_t at = 1; at < lowerWord.size(); ++at)
            {
                if (lowerWord[at] == lowerWord[at - 1] &&
                    _words.FrequencyOf(lowerWord.substr(0, at) + lowerWord.substr(at + 1)) >= kDoubledMinFrequency)
                {
                    return true;
                }
            }
            return false;
        }

        // The first part of a compound: a word, a word with the linking s
        // or e ("dags-", "barne-"), or itself two parts.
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
            return IsWord(tail, minFrequency) || (tail.size() > kMinPart + 1 && FormOf(tail).stem > 0);
        }

        bool Splits(const std::wstring &lowerWord, int minFrequency, int depth) const
        {
            if (lowerWord.size() < kMinCompound || DoublesLetterOfCommonWord(lowerWord))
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

std::unique_ptr<LanguageRules> MakeNorwegianRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<NorwegianRules>(words, std::move(counts));
}
