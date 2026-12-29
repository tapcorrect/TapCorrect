#include "dutch.h"

#include <algorithm>
#include <string_view>
#include <vector>

// Dutch: compounds written as one word ("ziekenhuisbed"), diminutives,
// regular verb, plural and adjective forms, words written with an apostrophe
// ("'s morgens", "foto's") and IJ, one letter with two capitals. Everything
// is read from the word list; the module has no data files of its own.
namespace
{
    // The list's count a word needs to be a part of a longer one.
    constexpr int kPartMinFrequency = 50;
    // The count a base needs for a form built on it.
    constexpr int kBaseMinFrequency = 20;
    // A base of two letters ("ei") only when very common.
    constexpr int kShortBaseMinFrequency = 2000;
    constexpr int kInfinitiveMinFrequency = 10;
    constexpr int kCommonVerbMinFrequency = 3000;
    // A tail of three letters ("bed", "tas") only when very common.
    constexpr int kShortTailMinFrequency = 3000;
    constexpr size_t kMinCompound = 7;
    constexpr size_t kMinHead = 3;
    constexpr size_t kMinTail = 4;
    // A verb form shorter than this needs another form of its verb in the
    // list: many "-en" words are plurals.
    constexpr size_t kSureVerbForm = 7;

    bool IsVowel(wchar_t c)
    {
        return std::wstring_view(L"aeiouy\x00E9\x00E8\x00EB\x00EF\x00F6\x00FC").find(c) != std::wstring_view::npos;
    }

    class DutchRules final : public LanguageRules
    {
    public:
        explicit DutchRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool IsLeadingClitic(const std::wstring &lowerWord) const override
        {
            // 's ("des"), 't ("het"), 'n ("een"), 'k ("ik"), 'm ("hem"),
            // 'r ("er").
            return lowerWord.size() == 1 && std::wstring_view(L"stnkmr").find(lowerWord[0]) != std::wstring_view::npos;
        }

        size_t CapitalLetters(const std::wstring &lowerWord) const override
        {
            return lowerWord.starts_with(L"ij") ? 2 : 1;
        }

        // "fotos" is "foto's" where the list has the word with its
        // apostrophe and not without.
        std::wstring WrittenFormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < 4 || lowerWord.back() != L's' || _words.Contains(lowerWord))
                return {};
            std::wstring written = lowerWord.substr(0, lowerWord.size() - 1) + L"'s";
            return _words.Contains(written) ? written : std::wstring();
        }

        // The stem length reported is how much of the word a correction has
        // to keep for the word still to count as a form: everything before
        // the ending, a doubled letter included, so that "kommen" is still
        // corrected to "komen" and "beettje" to "beetje".
        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (size_t stem = ApostropheStem(lowerWord))
                return { stem, false, true };
            if (DiminutiveStem(lowerWord))
                return { lowerWord.size() - (lowerWord.ends_with(L"s") ? 3 : 2), false, false };
            if (size_t stem = VerbStem(lowerWord))
                return { stem, false, false };
            if (size_t stem = EndingStem(lowerWord))
                return { stem, false, false };
            return {};
        }

        bool IsDerived(const std::wstring &lowerWord) const override
        {
            return FormOf(lowerWord).stem > 0 || IsCompound(lowerWord);
        }

        bool IsCompound(const std::wstring &lowerWord) const override
        {
            return IsCompoundOfDepth(lowerWord, 1);
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override;

    private:
        bool Known(const std::wstring &word, int minFrequency) const
        {
            return _words.FrequencyOf(word) >= minFrequency;
        }

        static bool HasUnstressedPrefix(const std::wstring &word)
        {
            return word.starts_with(L"be") || word.starts_with(L"ge") || word.starts_with(L"ver") ||
                word.starts_with(L"ont") || word.starts_with(L"her");
        }

        bool IsBase(const std::wstring &word) const
        {
            return word.size() >= 3 ? Known(word, kBaseMinFrequency)
                                    : word.size() == 2 && Known(word, kShortBaseMinFrequency);
        }

        // "foto's", "Anna's", "tv's", "sms'en", "65'er": an ending written
        // after an apostrophe on a word the list has.
        size_t ApostropheStem(const std::wstring &lowerWord) const
        {
            size_t at = lowerWord.find(L'\'');
            if (at == std::wstring::npos || at < 2)
                return 0;
            std::wstring ending = lowerWord.substr(at + 1);
            if (ending != L"s" && ending != L"en" && ending != L"er" && ending != L"ers" && ending != L"tje" &&
                ending != L"tjes")
            {
                return 0;
            }
            return Known(lowerWord.substr(0, at), 1) ? at : 0;
        }

        // -je, -tje, -etje, -pje, -kje and their plurals.
        size_t DiminutiveStem(const std::wstring &lowerWord) const;
        // Regular forms of a verb whose infinitive the list has.
        size_t VerbStem(const std::wstring &lowerWord) const;
        // Plural -s and -en, adjective -e, -er, -st(e).
        size_t EndingStem(const std::wstring &lowerWord) const;
        bool IsInfinitiveOf(bool softEnding, const std::wstring &infinitive) const;
        bool IsCompoundOfDepth(const std::wstring &lowerWord, int depth) const;
        bool IsTail(const std::wstring &tail) const;
        bool IsHead(const std::wstring &head, int depth) const;

        const Dictionary &_words;
    };

    size_t DutchRules::DiminutiveStem(const std::wstring &lowerWord) const
    {
        std::wstring word = lowerWord;
        if (word.ends_with(L"jes"))
            word.pop_back();
        if (word.size() < 4 || !word.ends_with(L"je"))
            return 0;
        std::wstring base = word.substr(0, word.size() - 2); // "huis-je"
        if (IsBase(base))
            return base.size();
        if (base.ends_with(L"t"))
        {
            std::wstring stem = base.substr(0, base.size() - 1); // "stoel-tje"
            if (IsBase(stem))
                return stem.size();
            // "auto-otje", "oma-atje", "cafe-etje" (written with its accent).
            if (stem.size() >= 3 && stem[stem.size() - 1] == stem[stem.size() - 2] && IsVowel(stem.back()))
            {
                std::wstring single = stem.substr(0, stem.size() - 1);
                if (IsBase(single))
                    return single.size();
                if (single.back() == L'e' && IsBase(single.substr(0, single.size() - 1) + wchar_t(0x00E9)))
                    return single.size() - 1;
            }
        }
        if (base.ends_with(L"et"))
        {
            std::wstring stem = base.substr(0, base.size() - 2); // "ring-etje"
            if (IsBase(stem))
                return stem.size();
            // "mann-etje", "ball-etje": the short vowel's consonant doubled.
            if (stem.size() >= 3 && stem[stem.size() - 1] == stem[stem.size() - 2] && !IsVowel(stem.back()) &&
                IsBase(stem.substr(0, stem.size() - 1)))
            {
                return stem.size() - 1;
            }
        }
        if (base.ends_with(L"mp") && IsBase(base.substr(0, base.size() - 1))) // "boom-pje"
            return base.size() - 1;
        if (base.ends_with(L"nk") && IsBase(base.substr(0, base.size() - 1) + L"g")) // "konink-je"
            return base.size() - 1;
        return 0;
    }

    bool DutchRules::IsInfinitiveOf(bool softEnding, const std::wstring &infinitive) const
    {
        if (infinitive.size() < 4 || !Known(infinitive, kInfinitiveMinFrequency))
            return false;
        // 't kofschip: after a voiceless consonant the past is -te and the
        // participle -t, after any other -de and -d. The infinitive's v and
        // z count as voiced although the stem writes f and s.
        std::wstring before = infinitive.substr(0, infinitive.size() - 2);
        bool voiceless = !before.empty() && (std::wstring_view(L"tkfspx").find(before.back()) != std::wstring_view::npos ||
            before.ends_with(L"ch"));
        return softEnding ? !voiceless : voiceless;
    }

    size_t DutchRules::VerbStem(const std::wstring &lowerWord) const
    {
        struct Ending
        {
            const wchar_t *text;
            // Which the verb's consonant must allow: none, -de/-d or -te/-t.
            int past;
        };
        constexpr Ending kEndings[] = { { L"den", 1 }, { L"ten", 2 }, { L"de", 1 }, { L"te", 2 }, { L"d", 3 },
            { L"t", 0 }, { L"", 0 } };
        // A participle: "ge-maakt", "op-ge-bouwd".
        size_t ge = lowerWord.find(L"ge");
        bool participle = ge != std::wstring::npos && ge <= 6 && lowerWord.size() >= ge + 5 &&
            (ge == 0 || Known(lowerWord.substr(0, ge), kBaseMinFrequency));
        for (int pass = 0; pass < (participle ? 2 : 1); ++pass)
        {
            std::wstring word = pass == 1 ? lowerWord.substr(0, ge) + lowerWord.substr(ge + 2) : lowerWord;
            for (const Ending &ending : kEndings)
            {
                std::wstring_view tail = ending.text;
                // A participle ends in t or d; without "ge-" only after a
                // prefix that takes none ("verbouwd", "beleefd").
                if (pass == 1 && tail != L"t" && tail != L"d")
                    continue;
                if (pass == 0 && tail == L"d" && !HasUnstressedPrefix(word))
                    continue;
                if (!word.ends_with(tail) || word.size() < tail.size() + 3)
                    continue;
                std::wstring stem = word.substr(0, word.size() - tail.size());
                size_t n = stem.size();
                wchar_t last = stem[n - 1];
                // No word ends in a doubled consonant, in v or in z.
                if (last == stem[n - 2] || last == L'v' || last == L'z')
                    continue;
                // "hij praat", not "praatt".
                if (tail == L"t" && last == L't')
                    continue;
                // The infinitives this stem can come from: "werk-en",
                // "maak" - "maken", "bak" - "bakken", "leef" - "leven",
                // "reis" - "reizen".
                std::vector<std::wstring> infinitives{ stem + L"en" };
                bool longVowel = n >= 3 && !IsVowel(last) && stem[n - 2] == stem[n - 3] && IsVowel(stem[n - 2]) &&
                    stem[n - 2] != L'i';
                std::wstring open = longVowel ? stem.substr(0, n - 2) + last : stem;
                if (longVowel)
                    infinitives.push_back(open + L"en");
                if (!IsVowel(last) && IsVowel(stem[n - 2]) && !IsVowel(n >= 3 ? stem[n - 3] : L'x'))
                    infinitives.push_back(stem + last + L"en");
                if (last == L'f')
                    infinitives.push_back(open.substr(0, open.size() - 1) + L"ven");
                if (last == L's')
                    infinitives.push_back(open.substr(0, open.size() - 1) + L"zen");
                for (const std::wstring &infinitive : infinitives)
                {
                    bool soft = IsInfinitiveOf(true, infinitive);
                    bool hard = IsInfinitiveOf(false, infinitive);
                    if (!soft && !hard)
                        continue;
                    if ((ending.past == 1 && !soft) || (ending.past == 2 && !hard) || (ending.past == 3 && !soft))
                        continue;
                    // A participle in -t is the hard kind.
                    if (pass == 1 && tail == L"t" && !hard)
                        continue;
                    if (pass == 0 && lowerWord.size() < kSureVerbForm && !Known(stem + L"t", kInfinitiveMinFrequency) &&
                        !Known(stem + (soft ? L"de" : L"te"), kInfinitiveMinFrequency) &&
                        !Known(L"ge" + stem + (soft ? L"d" : L"t"), kInfinitiveMinFrequency))
                    {
                        continue;
                    }
                    if (pass == 1)
                        return (std::max)(ge, lowerWord.size() - 1);
                    // "praat-te", "moet-ten": for a common verb, whose past
                    // the list has if it is regular, the doubled t or d
                    // belongs to the stem a correction has to keep. A rarer
                    // one's past ("spoedden") is a form like any other.
                    size_t shared = word.size() - tail.size();
                    return !tail.empty() && tail[0] == last && Known(infinitive, kCommonVerbMinFrequency)
                        ? shared + 1 : shared;
                }
            }
        }
        return 0;
    }

    size_t DutchRules::EndingStem(const std::wstring &lowerWord) const
    {
        size_t n = lowerWord.size();
        if (n < 5)
            return 0;
        // "tafel-s", "keuken-s", "meisje-s", "tante-s".
        if (lowerWord.back() == L's')
        {
            std::wstring base = lowerWord.substr(0, n - 1);
            for (const wchar_t *end : { L"el", L"er", L"em", L"en", L"e", L"eur", L"aar", L"ier" })
            {
                if (base.ends_with(end) && IsBase(base))
                    return base.size();
            }
        }
        // An adjective without its ending, the list having it with one:
        // "bourgondisch" from "bourgondische".
        for (const wchar_t *end : { L"aans", L"isch", L"lijk", L"ig", L"ief", L"baar", L"ees" })
        {
            if (lowerWord.ends_with(end) && IsBase(lowerWord + L'e'))
                return n;
        }
        // "iets leuks", "niets onaangenaams": an adjective with its -s.
        if (lowerWord.back() == L's')
        {
            std::wstring base = lowerWord.substr(0, n - 1);
            for (const wchar_t *end : { L"lijk", L"ig", L"aam", L"ief", L"isch", L"baar", L"iek", L"oos", L"ant", L"ent" })
            {
                if (base.ends_with(end) && IsBase(base))
                    return base.size();
            }
        }
        for (const wchar_t *ending : { L"ers", L"ste", L"en", L"er", L"st", L"e" })
        {
            std::wstring_view tail = ending;
            if (!lowerWord.ends_with(tail) || n < tail.size() + 3)
                continue;
            std::wstring stem = lowerWord.substr(0, n - tail.size());
            size_t m = stem.size();
            wchar_t last = stem[m - 1];
            if (IsVowel(last))
                continue;
            bool vowelEnding = tail != L"st" && tail != L"ste";
            std::wstring base = stem;
            if (vowelEnding && m >= 3 && last == stem[m - 2])
            {
                base = stem.substr(0, m - 1); // "bakk-en" - "bak"
            }
            else if (vowelEnding && IsVowel(stem[m - 2]) && !IsVowel(stem[m - 3]))
            {
                // An open syllable: the long vowel is written once ("boom" -
                // "bomen", "brief" - "brieven"). A short one would have
                // doubled the consonant, so the stem as it is is no base.
                if (stem[m - 2] != L'i' && stem[m - 2] != L'e')
                    base = stem.substr(0, m - 1) + stem[m - 2] + last;
                else if (stem[m - 2] == L'e')
                    base = IsBase(stem) && m >= 4 ? stem : stem.substr(0, m - 1) + L'e' + last;
            }
            if (base.back() == L'v')
                base.back() = L'f';
            else if (base.back() == L'z')
                base.back() = L's';
            // With the ending's first letter: a correction has to keep it
            // too, or "zoner" would pass as a form although "zonder" is meant.
            if (IsBase(base))
                return m + 1;
        }
        return 0;
    }

    bool DutchRules::IsTail(const std::wstring &tail) const
    {
        if (tail.size() < kMinTail)
            return tail.size() == 3 && Known(tail, kShortTailMinFrequency);
        if (Known(tail, kPartMinFrequency))
            return true;
        // Its diminutive or plural: "verjaardags-feestje", "-huizen".
        return DiminutiveStem(tail) > 0 || (tail.ends_with(L"en") && EndingStem(tail) >= 3) ||
            (tail.ends_with(L"s") && Known(tail.substr(0, tail.size() - 1), kPartMinFrequency));
    }

    bool DutchRules::IsHead(const std::wstring &head, int depth) const
    {
        if (head.size() < kMinHead)
            return false;
        if (Known(head, kPartMinFrequency))
            return true;
        // With its linking letters: "verjaardag-s", "boek-en", "zonn-e".
        for (const wchar_t *link : { L"s", L"en", L"e" })
        {
            std::wstring_view tail = link;
            if (head.size() < kMinHead + tail.size() || !head.ends_with(tail))
                continue;
            std::wstring bare = head.substr(0, head.size() - tail.size());
            if (Known(bare, kPartMinFrequency))
                return true;
            size_t m = bare.size();
            if (tail != L"s" && m >= 4 && bare[m - 1] == bare[m - 2] && Known(bare.substr(0, m - 1), kPartMinFrequency))
                return true;
            if (tail == L"s" && depth > 0 && IsCompoundOfDepth(bare, depth - 1))
                return true;
        }
        return depth > 0 && IsCompoundOfDepth(head, depth - 1);
    }

    bool DutchRules::IsCompoundOfDepth(const std::wstring &lowerWord, int depth) const
    {
        if (lowerWord.size() < kMinCompound || lowerWord.find(L'\'') != std::wstring::npos)
            return false;
        for (size_t split = kMinHead; split + 3 <= lowerWord.size(); ++split)
        {
            if (IsTail(lowerWord.substr(split)) && IsHead(lowerWord.substr(0, split), depth))
                return true;
        }
        return false;
    }

    bool DutchRules::CouldBeBuilt(const std::wstring &lowerWord) const
    {
        // A verb prefix on a verb the list has: "rond-gelopen", "mee-nemen".
        constexpr const wchar_t *kPrefixes[] = { L"aan", L"achter", L"af", L"bij", L"binnen", L"boven", L"buiten",
            L"door", L"heen", L"in", L"langs", L"mee", L"mis", L"na", L"neer", L"om", L"onder", L"op", L"over",
            L"rond", L"samen", L"tegen", L"terug", L"thuis", L"toe", L"uit", L"vast", L"verder", L"voor", L"voorbij",
            L"weg", L"her", L"ver", L"ont", L"be", L"ge", L"on" };
        for (std::wstring_view prefix : kPrefixes)
        {
            if (!lowerWord.starts_with(prefix) || lowerWord.size() < prefix.size() + kMinTail)
                continue;
            std::wstring rest = lowerWord.substr(prefix.size());
            if (Known(rest, kBaseMinFrequency) || FormOf(rest).stem > 0)
                return true;
        }
        // A compound of two words of the list, the second one short.
        if (lowerWord.size() < kMinHead + 3 || lowerWord.find(L'\'') != std::wstring::npos)
            return false;
        std::wstring tail = lowerWord.substr(lowerWord.size() - 3);
        return Known(tail, kShortTailMinFrequency) && IsHead(lowerWord.substr(0, lowerWord.size() - 3), 1);
    }
}

std::unique_ptr<LanguageRules> MakeDutchRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<DutchRules>(words);
}
