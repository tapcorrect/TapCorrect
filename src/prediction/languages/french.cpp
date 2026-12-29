#include "french.h"

#include "../word_set.h"

#include <algorithm>
#include <string_view>
#include <unordered_set>

// French. Accents are shared with every language (casing.h,
// autocorrect.cpp). What is French:
// The elision: a short word loses its vowel before the next one and is
// written onto it with an apostrophe ("l'ami", "j'ai", "qu'on",
// "jusqu'ici"). The word after the apostrophe is a word like any other; the
// words that elide are in fr_FR_elisions.txt. Words with an apostrophe
// inside that are one word ("aujourd'hui", "quelqu'un") are in the list.
// The verb: a regular one has some forty forms, more than a list holds for
// every verb, so a form of a verb the list has in the infinitive is left as
// typed. The same for a plural or feminine of a word the list has.
namespace
{
    struct Conjugation
    {
        const wchar_t *infinitive;
        std::wstring_view endings;
    };
    // Space separated; 0x00E2 a circumflex, 0x00E8 e grave, 0x00E9 e acute,
    // 0x00EE i circumflex.
    constexpr Conjugation kConjugations[] = {
        { L"er",
            L"e es ent ons ez ais ait ions iez aient ai as a \x00E2mes \x00E2tes \x00E8rent erai eras era erons erez "
            L"eront erais erait erions eriez eraient \x00E9 \x00E9\x0065 \x00E9s \x00E9\x0065s ant asse asses "
            L"\x00E2t assions assiez assent" },
        { L"ir",
            L"is it issons issez issent issais issait issions issiez issaient irai iras ira irons irez iront "
            L"irais irait irions iriez iraient i ie ies \x00EEmes \x00EEtes irent issant isse isses ons ez ent ais "
            L"ait ions iez aient ant" },
        { L"re",
            L"s ons ez ent ais ait ions iez aient u ue us ues rai ras ra rons rez ront rais rait rions riez "
            L"raient ant is it irent" },
    };
    constexpr size_t kMinStem = 3;
    constexpr size_t kMinCertainStem = 4;
    // The base word has to be one people write, not the list's noise.
    constexpr int kMinBaseFrequency = 10;
    constexpr size_t kMinPluralBase = 4;

    bool IsVowel(wchar_t c)
    {
        return std::wstring_view(L"aeiouy\x00E0\x00E2\x00E4\x00E6\x00E8\x00E9\x00EA\x00EB\x00EE\x00EF\x00F4\x00F6\x00F9\x00FB\x00FC\x0153")
                   .find(c) != std::wstring_view::npos;
    }

    class FrenchRules final : public LanguageRules
    {
    public:
        explicit FrenchRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        void Load(const std::wstring &directory, const std::wstring &code) override
        {
            LoadWordSet(directory + code + L"_elisions.txt", _elided);
        }

        bool SpaceBeforeMark(wchar_t mark) const override
        {
            return mark == L'?' || mark == L'!' || mark == L':' || mark == L';';
        }

        size_t ElidedLength(const std::wstring &lowerWord) const override
        {
            size_t apostrophe = lowerWord.find(L'\'');
            if (apostrophe == std::wstring::npos)
                return 0;
            size_t length = apostrophe + 1;
            // Nothing after it yet ("l'" being typed), or a word that can
            // follow an elision: a vowel or an h. Not "c'mon".
            if (!_elided.contains(lowerWord.substr(0, length)) ||
                (length < lowerWord.size() && !IsVowel(lowerWord[length]) && lowerWord[length] != L'h'))
            {
                return 0;
            }
            return length;
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            for (const Conjugation &conjugation : kConjugations)
            {
                std::wstring_view endings = conjugation.endings;
                for (size_t start = 0; start < endings.size();)
                {
                    size_t end = (std::min)(endings.find(L' ', start), endings.size());
                    std::wstring_view ending = endings.substr(start, end - start);
                    start = end + 1;
                    if (lowerWord.size() < ending.size() + kMinStem || !lowerWord.ends_with(ending))
                        continue;
                    std::wstring stem = lowerWord.substr(0, lowerWord.size() - ending.size());
                    bool found = conjugation.infinitive[0] == L'e' ? IsFirstGroupForm(stem, ending)
                                                                   : Has(stem + conjugation.infinitive);
                    // Certain: not even a slip to another word beats it
                    // ("brilles" isn't "grilles").
                    if (found)
                        return { stem.size(), false, stem.size() >= kMinCertainStem };
                }
            }
            // A plural ("s", "x" after eau and eu) or a feminine ("e", "es")
            // of a word the list has.
            for (std::wstring_view ending : { std::wstring_view(L"s"), std::wstring_view(L"x"), std::wstring_view(L"e"),
                     std::wstring_view(L"es") })
            {
                if (lowerWord.size() < ending.size() + kMinPluralBase || !lowerWord.ends_with(ending))
                    continue;
                std::wstring base = lowerWord.substr(0, lowerWord.size() - ending.size());
                wchar_t last = base.back();
                bool fits = ending == L"s" ? std::wstring_view(L"sxz").find(last) == std::wstring_view::npos
                    : ending == L"x"       ? last == L'u'
                                           // Only where the feminine is common: a letter
                                           // too many at the end stays a typo elsewhere.
                                           : std::wstring_view(L"\x00E9iutd").find(last) != std::wstring_view::npos;
                // A plural of a listed word is that word ("bern\u00e9es" isn't
                // "born\u00e9es"); a feminine may still be a slip.
                if (fits && Has(base))
                    return { base.size(), false, ending == L"s" || ending == L"x" };
            }
            return {};
        }

    private:
        bool Has(const std::wstring &word) const { return _words.FrequencyOf(word) >= kMinBaseFrequency; }

        // A form of a verb in -er, with the changes of spelling French makes
        // in the stem.
        bool IsFirstGroupForm(std::wstring stem, std::wstring_view ending) const
        {
            wchar_t first = ending[0];
            bool hard = first == L'a' || first == 0x00E2 || first == L'o';
            wchar_t last = stem.back();
            if (hard)
            {
                // "commen\u00e7ons", "mangeons": without the cedilla or the e
                // the form is wrong.
                if (last == L'c' || last == L'g')
                    return false;
                if (last == 0x00E7)
                    stem.back() = L'c';
                else if (stem.ends_with(L"ge"))
                    stem.pop_back();
            }
            else if (last == 0x00E7)
            {
                return false;
            }
            // Before a silent e, the vowel of the stem opens: "ach\u00e8te"
            // from "acheter", "pr\u00e9f\u00e8re" from "pr\u00e9f\u00e9rer",
            // "appelle" from "appeler".
            bool silent = ending == L"e" || ending == L"es" || ending == L"ent" || (first == L'e' && ending.size() > 2);
            if (silent && stem.size() > 2)
            {
                wchar_t vowel = stem[stem.size() - 2];
                wchar_t consonant = stem.back();
                if (!IsVowel(consonant))
                {
                    if (vowel == 0x00E8)
                    {
                        std::wstring open = stem;
                        open[open.size() - 2] = L'e';
                        std::wstring acute = stem;
                        acute[acute.size() - 2] = 0x00E9;
                        return Has(open + L"er") || Has(acute + L"er") || Has(stem + L"er");
                    }
                    // "achete", "prefere" without the accent: not a form. The
                    // future keeps "\u00e9" ("pr\u00e9f\u00e9rera").
                    if (vowel == L'e' || (vowel == 0x00E9 && ending.size() <= 3))
                        return false;
                    if ((consonant == L'l' || consonant == L't') && vowel == consonant && stem[stem.size() - 3] == L'e' &&
                        Has(stem.substr(0, stem.size() - 1) + L"er"))
                    {
                        return true;
                    }
                }
            }
            // "nettoie" from "nettoyer".
            if (silent && stem.back() == L'i' && Has(stem.substr(0, stem.size() - 1) + L"yer"))
                return true;
            return Has(stem + L"er");
        }

        const Dictionary &_words;
        std::unordered_set<std::wstring> _elided;
    };
}

std::unique_ptr<LanguageRules> MakeFrenchRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<FrenchRules>(words);
}
