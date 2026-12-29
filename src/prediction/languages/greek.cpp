#include "greek.h"

#include "../casing.h"

#include <algorithm>
#include <string_view>

// Greek. Examples are written here in Latin letters. Every word of two
// syllables or more carries an accent (the tonos), and leaving it out is the
// commonest slip, which the shared accent handling covers. What is special:
// - text in capitals is written without accents, and its small letters say
//   nothing about where they belonged: a word all in capitals stays;
// - a word stressed third from the end takes a second accent before a weak
//   pronoun ("to aftokinito mou");
// - short words lose their last vowel before the next one and are written
//   onto it with an apostrophe ("s'agapo", "ap'ton");
// - nouns, adjectives and verbs take many endings, more than the list holds.
namespace
{
    // The endings of one paradigm, space separated.
    constexpr std::wstring_view kParadigms[] = {
        L"\x03BF\x03C2 \x03BF\x03C5 \x03BF \x03B5 \x03BF\x03B9 \x03BF\x03C5\x03C2 \x03C9\x03BD",
        L"\x03CC\x03C2 \x03BF\x03CD \x03CC \x03AD \x03BF\x03AF \x03BF\x03CD\x03C2 \x03CE\x03BD",
        L"\x03BF\x03C2 \x03B7 \x03BF \x03BF\x03C5 \x03B7\x03C2 \x03BF\x03B9 \x03B5\x03C2 \x03B1 \x03BF\x03C5\x03C2 \x03C9\x03BD \x03B5",
        L"\x03CC\x03C2 \x03AE \x03CC \x03BF\x03CD \x03AE\x03C2 \x03BF\x03AF \x03AD\x03C2 \x03AC \x03BF\x03CD\x03C2 \x03CE\x03BD \x03AD",
        L"\x03B1\x03C2 \x03B1 \x03B5\x03C2 \x03C9\x03BD \x03B7\x03B4\x03B5\x03C2",
        L"\x03B7\x03C2 \x03B7 \x03B5\x03C2 \x03C9\x03BD \x03B7\x03B4\x03B5\x03C2",
        L"\x03B1 \x03B1\x03C2 \x03B5\x03C2 \x03C9\x03BD",
        L"\x03AC \x03AC\x03C2 \x03AD\x03C2 \x03CE\x03BD",
        L"\x03B7 \x03B7\x03C2 \x03B5\x03C2 \x03B5\x03B9\x03C2 \x03B5\x03C9\x03C2 \x03B5\x03C9\x03BD \x03C9\x03BD",
        L"\x03AE \x03AE\x03C2 \x03AD\x03C2 \x03CE\x03BD",
        L"\x03BF \x03BF\x03C5 \x03B1 \x03C9\x03BD",
        L"\x03CC \x03BF\x03CD \x03AC \x03CE\x03BD",
        L"\x03B9 \x03B9\x03BF\x03C5 \x03B9\x03B1 \x03B9\x03C9\x03BD",
        L"\x03AF \x03B9\x03BF\x03CD \x03B9\x03AC \x03B9\x03CE\x03BD",
        L"\x03BC\x03B1 \x03BC\x03B1\x03C4\x03BF\x03C2 \x03BC\x03B1\x03C4\x03B1 \x03BC\x03B1\x03C4\x03C9\x03BD",
        L"\x03C9 \x03B5\x03B9\x03C2 \x03B5\x03B9 \x03BF\x03C5\x03BC\x03B5 \x03BF\x03BC\x03B5 \x03B5\x03C4\x03B5 \x03BF\x03C5\x03BD \x03BF\x03C5\x03BD\x03B5",
        L"\x03CE \x03B5\x03AF\x03C2 \x03B5\x03AF \x03BF\x03CD\x03BC\x03B5 \x03B5\x03AF\x03C4\x03B5 \x03BF\x03CD\x03BD \x03BF\x03CD\x03BD\x03B5",
        L"\x03CE \x03AC\x03C2 \x03AC\x03B5\x03B9 \x03AC \x03AC\x03BC\x03B5 \x03BF\x03CD\x03BC\x03B5 \x03AC\x03C4\x03B5 \x03AC\x03BD\x03B5 \x03BF\x03CD\x03BD",
        L"\x03B1 \x03B5\x03C2 \x03B5 \x03B1\x03BC\x03B5 \x03B1\x03C4\x03B5 \x03B1\x03BD \x03B1\x03BD\x03B5",
        L"\x03BF\x03BC\x03B1\x03B9 \x03B5\x03C3\x03B1\x03B9 \x03B5\x03C4\x03B1\x03B9 \x03CC\x03BC\x03B1\x03C3\x03C4\x03B5 \x03B5\x03C3\x03C4\x03B5 \x03CC\x03C3\x03B1\x03C3\x03C4\x03B5 \x03BF\x03BD\x03C4\x03B1\x03B9",
        L"\x03CE \x03B5\x03AF\x03C2 \x03B5\x03AF \x03B5\x03AF\x03C4\x03B5 \x03BF\x03CD\x03BC\x03B5 \x03BF\x03CD\x03BD",
        L"\x03CC\x03BC\x03BF\x03C5\x03BD \x03CC\x03C3\x03BF\x03C5\x03BD \x03CC\x03C4\x03B1\x03BD \x03CC\x03BC\x03B1\x03C3\x03C4\x03B1\x03BD \x03CC\x03C3\x03B1\x03C3\x03C4\x03B1\x03BD \x03BF\x03BD\x03C4\x03B1\x03BD \x03BF\x03BD\x03C4\x03B1\x03BD",
        L"\x03BF\x03CD\x03C3\x03B1 \x03BF\x03CD\x03C3\x03B5\x03C2 \x03BF\x03CD\x03C3\x03B5 \x03BF\x03CD\x03C3\x03B1\x03BC\x03B5 \x03BF\x03CD\x03C3\x03B1\x03C4\x03B5 \x03BF\x03CD\x03C3\x03B1\x03BD" };
    // The words written onto the next one.
    constexpr std::wstring_view kElided = L"\x03C3' \x03BC' \x03C4' \x03BD' \x03B8' \x03BA' \x03B3\x03B9' \x03B1\x03C0' \x03BA\x03B9' \x03B1\x03BB\x03BB' \x03B1\x03C6' \x03C5\x03C0' \x03BA\x03B1\x03C4' \x03C0\x03B1\x03C1' \x03BC\x03B5\x03B8' \x03B5\x03C0' \x03B5\x03C6' \x03BC\x03B5\x03C4' \x03B1\x03BD\x03B8' \x03BA\x03B1\x03B8' \x03BF\x03C5\x03B4' \x03BC\x03B7\x03B4' \x03B4\x03B9'";
    // The vowels with a tonos, or with dieresis and tonos.
    constexpr std::wstring_view kAccented = L"\x03AC\x03AD\x03AE\x03AF\x03CC\x03CD\x03CE\x0390\x03B0";

    // "again" in front of a verb or its noun: any word of the list takes it.
    constexpr std::wstring_view kAgain = L"\x03BE\x03B1\x03BD\x03B1";
    // Other words written in front of one.
    constexpr std::wstring_view kPrefixes = L"\x03C0\x03B1\x03C1\x03B1 \x03C5\x03C0\x03B5\x03C1 \x03C5\x03C0\x03BF \x03B1\x03BD\x03C4\x03B9 \x03B1\x03C5\x03C4\x03BF \x03C0\x03BF\x03BB\x03C5 \x03BC\x03B9\x03C3\x03BF \x03C8\x03B9\x03BB\x03BF \x03BA\x03B1\x03BB\x03BF \x03BA\x03B1\x03BA\x03BF \x03C3\x03C5\x03BD \x03C0\x03C1\x03BF \x03B1\x03BD\x03B1 \x03B5\x03C0\x03B1\x03BD\x03B1 \x03B5\x03BA";

    constexpr std::wstring_view kVowels = L"\x03B1\x03B5\x03B7\x03B9\x03BF\x03C5\x03C9\x03AC\x03AD\x03AE\x03AF\x03CC\x03CD\x03CE\x03CA\x03CB\x0390\x03B0";

    // A stem shorter than this takes in most typos with some ending.
    constexpr size_t kMinStem = 4;
    // The form the word is derived from has to be one people write.
    constexpr int kMinFrequency = 5;

    // Calls with each of the space separated parts, until one returns true.
    template <typename Call> bool AnyOf(std::wstring_view parts, Call call)
    {
        for (size_t start = 0; start < parts.size();)
        {
            size_t end = (std::min)(parts.find(L' ', start), parts.size());
            if (end > start && call(parts.substr(start, end - start)))
                return true;
            start = end + 1;
        }
        return false;
    }

    size_t Accents(std::wstring_view word)
    {
        return static_cast<size_t>(std::count_if(word.begin(), word.end(),
            [](wchar_t c) { return kAccented.find(c) != std::wstring_view::npos; }));
    }

    class GreekRules final : public LanguageRules
    {
    public:
        explicit GreekRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }
        bool StaysAsTyped(const std::wstring &word, bool allCapitals) const override
        {
            // Polytonic writing (ancient and older Greek) is meant as typed.
            return allCapitals || std::any_of(word.begin(), word.end(), [](wchar_t c) { return c >= 0x1F00 && c < 0x2000; });
        }

        size_t ElidedLength(const std::wstring &lowerWord) const override
        {
            size_t length = 0;
            AnyOf(kElided, [&](std::wstring_view elided)
            {
                if (lowerWord.starts_with(elided))
                    length = elided.size();
                return length != 0;
            });
            return length;
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            return !HasSameLetters(lowerWord) && AnyOf(kPrefixes, [&](std::wstring_view prefix)
            {
                return lowerWord.size() >= prefix.size() + kMinStem && lowerWord.starts_with(prefix) &&
                    Has(lowerWord.substr(prefix.size()));
            });
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() >= kAgain.size() + kMinStem && lowerWord.starts_with(kAgain) &&
                Has(lowerWord.substr(kAgain.size())))
            {
                return { lowerWord.size(), false, true };
            }
            // Without its accent a word is not a form but a word typed
            // without it; with it somewhere else than the list has it, too.
            size_t accents = Accents(lowerWord);
            if (accents == 2 && IsStressedBeforePronoun(lowerWord))
            {
                // The word without the second accent is the list's.
                std::wstring single = lowerWord;
                size_t last = lowerWord.find_last_of(kAccented);
                single[last] = Casing::Base(single[last]);
                return Has(single) ? WordForm{ lowerWord.size(), false, true } : WordForm{};
            }
            if (accents != 1 || lowerWord.size() < kMinStem + 1 || HasSameLetters(lowerWord))
                return {};
            size_t stemLength = 0;
            for (std::wstring_view paradigm : kParadigms)
            {
                AnyOf(paradigm, [&](std::wstring_view ending)
                {
                    if (lowerWord.size() < ending.size() + kMinStem || !lowerWord.ends_with(ending))
                        return false;
                    std::wstring stem = lowerWord.substr(0, lowerWord.size() - ending.size());
                    if (AnyOf(paradigm, [&](std::wstring_view other)
                        { return other != ending && Has(stem + std::wstring(other)); }))
                    {
                        stemLength = stem.size();
                    }
                    return stemLength != 0;
                });
                if (stemLength != 0)
                    break;
            }
            return { stemLength };
        }

    private:
        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        // Accented third syllable from the end and last one: a syllable
        // without an accent between them, none after.
        static bool IsStressedBeforePronoun(std::wstring_view word)
        {
            size_t first = word.find_first_of(kAccented), last = word.find_last_of(kAccented);
            auto isVowel = [](wchar_t c) { return kVowels.find(c) != std::wstring_view::npos; };
            return std::any_of(word.begin() + first + 1, word.begin() + last, isVowel) &&
                std::none_of(word.begin() + last + 1, word.end(), isVowel);
        }

        // A list word of the same letters but for the accents.
        bool HasSameLetters(const std::wstring &lowerWord) const
        {
            for (uint32_t index : _words.WordsBucket(Casing::Base(lowerWord[0]), lowerWord.size()))
            {
                std::wstring_view other = _words.WordAt(index);
                if (other != lowerWord && std::equal(other.begin(), other.end(), lowerWord.begin(), lowerWord.end(),
                        [](wchar_t a, wchar_t b) { return Casing::Base(a) == Casing::Base(b); }))
                {
                    return true;
                }
            }
            return false;
        }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeGreekRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<GreekRules>(words);
}
