#include "czech.h"

#include "../casing.h"

#include <string_view>

// Czech. Nouns, adjectives and verbs take so many endings that no list holds
// them all, so a word (examples here are written without their marks) that is
// a regular form of one it has is left as typed. Accents and carons are shared
// with every language (casing.h, autocorrect.cpp); what is Czech's own is
// that they are very often left out altogether.
namespace
{
    // The endings of an adjective, and of the participles and verbal nouns
    // that decline like one, after the stem. 0x00E1 a acute, 0x00E9 e acute,
    // 0x011B e caron, 0x00ED i acute, 0x00FD y acute.
    constexpr std::wstring_view kHardEndings[] = { L"\x00FD", L"\x00E1", L"\x00E9", L"\x00E9ho", L"\x00E9mu",
        L"\x00E9m", L"\x00FDm", L"\x00FDch", L"\x00FDmi", L"ou" };
    // ... and of the soft ones ("jarni"), verbal nouns included ("delani").
    constexpr std::wstring_view kSoftEndings[] = { L"\x00ED", L"\x00EDho", L"\x00EDmu", L"\x00EDm", L"\x00EDch", L"\x00EDmi" };
    // What the past tense and the passive participle put after the stem.
    constexpr std::wstring_view kVerbEndings[] = { L"l", L"la", L"lo", L"li", L"ly", L"n", L"na", L"no", L"ni", L"ny" };
    // Not, and most: written onto the word.
    constexpr std::wstring_view kNot = L"ne";
    constexpr std::wstring_view kMost = L"nej";

    constexpr size_t kMinStem = 4;
    // "ne" in front of a shorter word takes in too many typos.
    constexpr size_t kMinNegated = 4;
    // The form the word is derived from has to be one people write.
    constexpr int kMinFrequency = 30;

    class CzechRules final : public LanguageRules
    {
    public:
        explicit CzechRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < kMinStem + 1 || HasMarkedTwin(lowerWord))
                return {};
            if (size_t stem = AdjectiveStem(lowerWord))
                return { stem };
            // "neodpustil" from "odpustil", "nejzajimavejsi".
            for (std::wstring_view prefix : { kMost, kNot })
            {
                if (lowerWord.size() < prefix.size() + kMinNegated || !lowerWord.starts_with(prefix))
                    continue;
                std::wstring rest = lowerWord.substr(prefix.size());
                if (Has(rest) || AdjectiveStem(rest) != 0)
                    return { lowerWord.size() };
            }
            return { VerbStem(lowerWord) };
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < kNot.size() + kMinNegated || !lowerWord.starts_with(kNot) || HasMarkedTwin(lowerWord))
                return false;
            return Has(lowerWord.substr(kNot.size()));
        }

    private:
        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        // The stem's length if the word is a stem with one adjective ending
        // and the list has that stem with the ending a dictionary names it
        // by, else 0.
        size_t AdjectiveStem(const std::wstring &word) const
        {
            for (std::wstring_view ending : kHardEndings)
            {
                if (word.size() >= ending.size() + kMinStem && word.ends_with(ending))
                {
                    std::wstring stem = word.substr(0, word.size() - ending.size());
                    if (Has(stem + L'\x00FD'))
                        return stem.size();
                }
            }
            for (std::wstring_view ending : kSoftEndings)
            {
                if (word.size() >= ending.size() + kMinStem && word.ends_with(ending))
                {
                    std::wstring stem = word.substr(0, word.size() - ending.size());
                    if (Has(stem + L'\x00ED'))
                        return stem.size();
                }
            }
            return 0;
        }

        // The same for the past tense and the passive participle of a verb
        // the list has in the infinitive or the masculine past: "delal",
        // "delala", "delany". Case endings of nouns were measured and left
        // out: they took far more typos at a word's end than real words.
        size_t VerbStem(const std::wstring &word) const
        {
            for (std::wstring_view ending : kVerbEndings)
            {
                if (word.size() < ending.size() + kMinStem || !word.ends_with(ending))
                    continue;
                std::wstring stem = word.substr(0, word.size() - ending.size());
                if (Has(stem + L't') || (ending.front() == L'l' && Has(stem + L'l')))
                    return stem.size();
            }
            return 0;
        }

        // A list word with the same letters and more marks: the word was
        // typed without them.
        bool HasMarkedTwin(const std::wstring &lowerWord) const
        {
            for (uint32_t index : _words.WordsBucket(lowerWord[0], lowerWord.size()))
            {
                std::wstring_view other = _words.WordAt(index);
                size_t i = 0;
                while (i < other.size() && (lowerWord[i] == other[i] || Casing::Base(other[i]) == lowerWord[i]))
                    ++i;
                if (i == other.size() && other != lowerWord)
                    return true;
            }
            return false;
        }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeCzechRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<CzechRules>(words);
}
