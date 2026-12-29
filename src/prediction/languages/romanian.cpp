#include "romanian.h"

#include "../casing.h"

#include <algorithm>
#include <string_view>

// Romanian. Nouns carry the article and the case at their end and verbs
// have many forms, more than a list holds, so a word (examples here are
// written without their marks) that is another form of one the list has is
// left as typed. Marks are shared with every language (casing.h,
// autocorrect.cpp): a word the list has with more marks is that word typed
// without them, not a form.
namespace
{
    // What may follow a stem: the article, cases and plurals of nouns and
    // adjectives, then verb forms and the nouns made from verbs.
    // Letters by code point: 0x0103 a breve, 0x021B t comma, 0x0219 s comma.
    constexpr std::wstring_view kEndings =
        L"a \x0103 u ul ului ule uri urile urilor e ea ei ele elor eaua i ii iii ilor ile le lui lor o il\x0103 ez ezi eaz\x0103 eze \x0103m a\x021Bi \x00E2nd ind at at\x0103 ate asem ase aser\x0103 ar\x0103 esc e\x0219ti e\x0219te easc\x0103 it it\x0103 i\x021Bi ite isem ise iser\x0103 ir\x0103 ut ut\x0103 u\x021Bi ute are area \x0103rii \x0103rile \x0103rilor ere erea erii erile ire irea irii irile tor toare torul torii toarea toarele torilor bil bil\x0103 bili bile";
    // Prefixes that make a new word of one the list has: "ne" (un-), "re".
    constexpr std::wstring_view kPrefixes =
        L"ne re pre des dez \x00EEn \x00EEm str\x0103 supra sub auto anti super inter r\x0103s";
    constexpr size_t kMinStem = 4;
    constexpr size_t kMinBase = 5;
    // The form the word is derived from has to be one people write.
    constexpr int kMinFrequency = 20;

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

    class RomanianRules final : public LanguageRules
    {
    public:
        explicit RomanianRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            // Spellings that are right, only written otherwise: with the
            // cedilla of old keyboards for the comma, and with i circumflex
            // inside a word as before 1993.
            std::wstring modern = Modern(lowerWord);
            if (modern != lowerWord && (_words.Contains(modern) || Stem(modern) != 0))
                return { lowerWord.size(), false, true };
            if (lowerWord.size() < kMinStem + 1 || HasMarkedTwin(lowerWord))
                return {};
            return { Stem(lowerWord) };
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            if (HasMarkedTwin(lowerWord))
                return false;
            return AnyOf(kPrefixes, [&](std::wstring_view prefix)
            {
                if (lowerWord.size() < prefix.size() + kMinBase || !lowerWord.starts_with(prefix))
                    return false;
                std::wstring rest = lowerWord.substr(prefix.size());
                return Has(rest) || Stem(rest) != 0;
            });
        }

    private:
        static bool IsVowel(wchar_t c) { return std::wstring_view(L"aeiou\x0103\x00E2\x00EE").find(c) != std::wstring_view::npos; }

        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        static std::wstring Modern(const std::wstring &lowerWord)
        {
            std::wstring modern = lowerWord;
            for (size_t i = 0; i < modern.size(); ++i)
            {
                if (modern[i] == 0x015F)
                    modern[i] = 0x0219;
                else if (modern[i] == 0x0163)
                    modern[i] = 0x021B;
                else if (modern[i] == 0x00EE && i > 0 && i + 1 < modern.size())
                    modern[i] = 0x00E2;
            }
            // "To be" went back to u: "sunt", "suntem", "sunte\x021Bi".
            if (lowerWord.size() >= 4 && lowerWord.starts_with(L"s\x00EEnt"))
                modern[1] = L'u';
            return modern;
        }

        // A list word with the same letters, all of the typed marks and more.
        bool HasMarkedTwin(const std::wstring &lowerWord) const
        {
            for (uint32_t index : _words.WordsBucket(lowerWord[0], lowerWord.size()))
            {
                std::wstring_view other = _words.WordAt(index);
                if (other == lowerWord)
                    continue;
                size_t i = 0;
                while (i < other.size() && (other[i] == lowerWord[i] || Casing::Base(other[i]) == lowerWord[i]))
                    ++i;
                // A final a against a breve is the article, not a mark left
                // out.
                if (i == other.size() && !(lowerWord.back() == L'a' && other.back() == 0x0103 &&
                        other.substr(0, other.size() - 1) == std::wstring_view(lowerWord).substr(0, lowerWord.size() - 1)))
                {
                    return true;
                }
            }
            return false;
        }

        // The stem's length if the word is a stem of the list with another
        // ending, else 0.
        size_t Stem(const std::wstring &word) const
        {
            size_t stemLength = 0;
            AnyOf(kEndings, [&](std::wstring_view ending)
            {
                if (word.size() < ending.size() + kMinStem || !word.ends_with(ending))
                    return false;
                std::wstring stem = word.substr(0, word.size() - ending.size());
                // Two vowels in a row hardly end a stem and begin its ending
                // (but for "copi" and "i"): a letter typed once too often or
                // for another ("familiee", "trebue") is that.
                if (IsVowel(ending[0]) && IsVowel(stem.back()) && !(stem.back() == L'i' && ending[0] == L'i'))
                    return false;
                if (Has(stem) || AnyOf(kEndings, [&](std::wstring_view other)
                    { return other != ending && Has(stem + std::wstring(other)); }))
                {
                    stemLength = stem.size();
                }
                return stemLength != 0;
            });
            return stemLength;
        }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeRomanianRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<RomanianRules>(words);
}
