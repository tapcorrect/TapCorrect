#include "indonesian.h"

#include <algorithm>
#include <string_view>

// Indonesian. Words take prefixes and suffixes by regular rules, many more
// forms than a list holds: "dibersihkannya" is di- + bersih + -kan + -nya.
// A word that is such a form of one the list has is left as typed. The
// prefixes me- and pe- change with the first letter of the base and often
// replace it ("kirim": "mengirim", "tulis": "menulis", "sapu": "menyapu",
// "pukul": "memukul"), so only the shape that fits the base counts: a wrong
// one ("menbaca") is still a typo. A word doubled with a hyphen
// ("anak-anak") needs no rule: each half is a word.
namespace
{
    // How often (subtitle counts) the base of a form has to be: the list
    // goes down to words seen a handful of times, typos among them.
    constexpr int kMinBaseFrequency = 50;
    constexpr size_t kMinBase = 3;
    // "se", "ke" and "ku" are two letters: a short base behind them is as
    // likely a typo of another word.
    constexpr size_t kMinBaseShortPrefix = 4;

    bool IsVowel(wchar_t c) { return std::wstring_view(L"aeiou").find(c) != std::wstring_view::npos; }
    bool OneOf(wchar_t c, std::wstring_view letters) { return letters.find(c) != std::wstring_view::npos; }

    class IndonesianRules final : public LanguageRules
    {
    public:
        explicit IndonesianRules(const Dictionary &words)
            : _words(words)
        {
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            size_t stem = StemOf(lowerWord, kMinBaseFrequency);
            // With an ending after the base, or behind one of the verb
            // prefixes, the form is meant: not even a slip to another word
            // beats it. pe-, se-, ke- and ku- alone are too little for that
            // ("peting" is "penting", not pe- and "ting").
            bool verb = lowerWord.starts_with(L"ber") || lowerWord.starts_with(L"ter") ||
                lowerWord.starts_with(L"di") || lowerWord.starts_with(L"me");
            return { stem, false, stem != 0 && (stem < lowerWord.size() || verb) };
        }

        bool IsDerived(const std::wstring &lowerWord) const override { return StemOf(lowerWord, kMinBaseFrequency) != 0; }

        // A looser look: any base the list has, so a correction that needs
        // more than one slip is doubted.
        bool CouldBeBuilt(const std::wstring &lowerWord) const override { return StemOf(lowerWord, 1) != 0; }

    private:
        // The length up to the end of the base if the word is a regular form,
        // else 0. Endings are taken off from the outside: a particle (-lah,
        // -kah, -pun), a possessive or object (-nya, -ku, -mu), then -kan,
        // -i or -an, which need a prefix or, for -kan, nothing else.
        size_t StemOf(const std::wstring &word, int minFrequency) const
        {
            std::wstring_view rest = word;
            bool clitic = false;
            auto strip = [&](std::initializer_list<std::wstring_view> endings)
            {
                for (std::wstring_view ending : endings)
                {
                    if (rest.size() >= ending.size() + kMinBase && rest.ends_with(ending))
                    {
                        rest.remove_suffix(ending.size());
                        return true;
                    }
                }
                return false;
            };
            // Tried with each ending kept or taken off: "sekolah" ends in
            // "lah" by itself.
            if (size_t found = WithDerivation(rest, minFrequency, clitic))
                return found;
            for (int layer = 0; layer < 2; ++layer)
            {
                if (!(layer == 0 ? strip({ L"lah", L"kah", L"pun" }) : strip({ L"nya", L"ku", L"mu" })))
                    continue;
                clitic = true;
                if (size_t found = WithDerivation(rest, minFrequency, clitic))
                    return found;
                if (layer == 0 && strip({ L"nya", L"ku", L"mu" }))
                {
                    if (size_t found = WithDerivation(rest, minFrequency, clitic))
                        return found;
                }
            }
            return 0;
        }

        size_t WithDerivation(std::wstring_view rest, int minFrequency, bool clitic) const
        {
            // A word of the list with a clitic on it: "rumahnya".
            if (clitic && Has(rest, minFrequency))
                return rest.size();
            if (size_t found = WithPrefix(rest, minFrequency))
                return found;
            // Behind a prefix and before an ending, two affixes say enough
            // for a rarer base ("kelestarian").
            int circumfixFrequency = (std::max)(1, minFrequency / 5);
            // -in: how -kan and -i are said ("gangguin", "nyamain").
            for (std::wstring_view suffix : { std::wstring_view(L"kan"), std::wstring_view(L"in"), std::wstring_view(L"an"),
                     std::wstring_view(L"i") })
            {
                if (rest.size() < suffix.size() + kMinBaseShortPrefix || !rest.ends_with(suffix))
                    continue;
                std::wstring_view base = rest.substr(0, rest.size() - suffix.size());
                // -i and -an alone are one letter from a typo ("sayai"):
                // only with a prefix.
                if ((suffix == L"kan" || suffix == L"in") && Has(base, minFrequency))
                    return base.size();
                if (size_t found = WithPrefix(base, circumfixFrequency))
                    return found;
            }
            return 0;
        }

        // The base behind a prefix, or behind two ("memper-", "diper-",
        // "keber-", "seter-").
        size_t WithPrefix(std::wstring_view word, int minFrequency) const
        {
            if (size_t found = OnePrefix(word, minFrequency))
                return found;
            for (std::wstring_view outer : { std::wstring_view(L"mem"), std::wstring_view(L"di"), std::wstring_view(L"ke"),
                     std::wstring_view(L"se") })
            {
                if (word.size() <= outer.size() || !word.starts_with(outer))
                    continue;
                std::wstring_view inner = word.substr(outer.size());
                if (!inner.starts_with(L"per") && !inner.starts_with(L"ber") && !inner.starts_with(L"ter"))
                    continue;
                if (size_t found = OnePrefix(inner, minFrequency))
                    return outer.size() + found;
            }
            return 0;
        }

        size_t OnePrefix(std::wstring_view word, int minFrequency) const
        {
            auto base = [&](size_t length, size_t minBase) -> size_t
            {
                if (word.size() < length + minBase)
                    return 0;
                return Has(word.substr(length), minFrequency) ? word.size() : 0;
            };
            // Behind me- or pe-: the letters of `length` gone, `dropped` put
            // back where the prefix replaced it.
            auto nasal = [&](size_t length, wchar_t dropped) -> size_t
            {
                std::wstring with(1, dropped);
                with += word.substr(length);
                return with.size() >= kMinBase && Has(with, minFrequency) ? word.size() : 0;
            };

            for (std::wstring_view plain : { std::wstring_view(L"di"), std::wstring_view(L"ber"), std::wstring_view(L"ter"),
                     std::wstring_view(L"per"), std::wstring_view(L"kau"),
                     std::wstring_view(L"nge") })
            {
                if (word.starts_with(plain))
                {
                    if (size_t found = base(plain.size(), kMinBase))
                        return found;
                }
            }
            for (std::wstring_view twoLetters : { std::wstring_view(L"se"), std::wstring_view(L"ke"), std::wstring_view(L"ku") })
            {
                if (word.starts_with(twoLetters))
                {
                    if (size_t found = base(2, kMinBaseShortPrefix))
                        return found;
                }
            }
            // "bekerja", "terasa": the r of ber- and ter- goes before a base
            // with one. "belajar", "pelajar".
            if ((word.starts_with(L"be") || word.starts_with(L"te")) && word.size() > 4 &&
                (word[2] == L'r' || word.substr(3, 2) == L"er"))
            {
                if (size_t found = base(2, kMinBase))
                    return found;
            }
            if (word.starts_with(L"bel") || word.starts_with(L"pel"))
            {
                if (size_t found = base(3, kMinBaseShortPrefix))
                    return found;
            }

            if (word.size() < 2 + kMinBase || (word[0] != L'm' && word[0] != L'p') || word[1] != L'e')
                return 0;
            std::wstring_view after = word.substr(2);
            // me-, pe- before l, m, n, r, w, y.
            if (OneOf(after[0], L"lmrwy") || after.starts_with(L"ng") || after.starts_with(L"ny"))
            {
                if (size_t found = base(2, kMinBase))
                    return found;
            }
            // meng-e- before a base of one syllable: "mengecek".
            if (after.starts_with(L"nge") && word.size() >= 8 - 2 && word.size() <= 9)
            {
                if (size_t found = base(5, kMinBase))
                    return found;
            }
            if (after.starts_with(L"ng") && after.size() > 2)
            {
                wchar_t next = after[2];
                if (IsVowel(next) || OneOf(next, L"ghkqx"))
                {
                    if (size_t found = base(4, kMinBase))
                        return found;
                }
                if (IsVowel(next))
                    return nasal(4, L'k');
                return 0;
            }
            if (after.starts_with(L"ny") && after.size() > 2)
                return IsVowel(after[2]) ? nasal(4, L's') : 0;
            if (after[0] == L'm' && after.size() > 1)
            {
                if (OneOf(after[1], L"bfpv"))
                    return base(3, kMinBase);
                return IsVowel(after[1]) ? nasal(3, L'p') : 0;
            }
            if (after[0] == L'n' && after.size() > 1)
            {
                if (OneOf(after[1], L"cdjzs"))
                    return base(3, kMinBase);
                return IsVowel(after[1]) ? nasal(3, L't') : 0;
            }
            // pe- as it is: "pedagang", "petani".
            return word[0] == L'p' ? base(2, kMinBaseShortPrefix) : 0;
        }

        bool Has(std::wstring_view lowerWord, int minFrequency) const
        {
            return _words.FrequencyOf(std::wstring(lowerWord)) >= minFrequency;
        }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeIndonesianRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<IndonesianRules>(words);
}
