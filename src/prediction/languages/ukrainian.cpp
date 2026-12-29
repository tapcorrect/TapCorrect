#include "ukrainian.h"

#include "../casing.h"

#include <algorithm>
#include <string_view>

// Ukrainian. Nouns, adjectives and verbs take so many endings that no list
// holds them all, so a word that is another form of one the list has is left
// as typed. And the apostrophe, part of many words, is often left out: a
// word the list only has with it gets it back. (Comments write the words in
// Latin letters.)
namespace
{
    // What may follow the stem of an infinitive: the infinitive's ending and
    // the endings of its forms, space separated.
    struct Conjugation
    {
        std::wstring_view infinitive;
        std::wstring_view endings;
    };
    constexpr Conjugation kConjugations[] = {
        // -aty
        { L"\x0430\x0442\x0438", L"\x0430\x044E \x0430\x0454\x0448 \x0430\x0454 \x0430\x0454\x043C \x0430\x0454\x043C\x043E \x0430\x0454\x0442\x0435 \x0430\x044E\x0442\x044C \x0430\x0432 \x0430\x043B\x0430 \x0430\x043B\x043E \x0430\x043B\x0438 \x0430\x0439 \x0430\x0439\x0442\x0435 \x0430\x0439\x043C\x043E \x0430\x0442\x0438\x043C\x0443 \x0430\x0442\x0438\x043C\x0435\x0448 \x0430\x0442\x0438\x043C\x0435 \x0430\x0442\x0438\x043C\x0435\x043C\x043E \x0430\x0442\x0438\x043C\x0435\x0442\x0435 \x0430\x0442\x0438\x043C\x0443\x0442\x044C \x0430\x044E\x0447\x0438 \x0430\x0432\x0448\x0438 \x0430\x0442\x044C \x0430\x0442\x0438\x0441\x044C \x0430\x043D\x043E \x0430\x043D\x0438\x0439 \x0430\x043D\x0430 \x0430\x043D\x0435 \x0430\x043D\x0456 \x0430\x043D\x043E\x0433\x043E \x0430\x043D\x0456\x0439 \x0430\x043D\x0438\x043C \x0430\x043D\x0438\x0445 \x0430\x043D\x043D\x044F \x0430\x043D\x043D\x044E \x0430\x043D\x043D\x044F\x043C \x0430\x043D\x043D\x044F\x0445" },
        // -uvaty
        { L"\x0443\x0432\x0430\x0442\x0438", L"\x0443\x044E \x0443\x0454\x0448 \x0443\x0454 \x0443\x0454\x043C \x0443\x0454\x043C\x043E \x0443\x0454\x0442\x0435 \x0443\x044E\x0442\x044C \x0443\x0439 \x0443\x0439\x0442\x0435 \x0443\x0439\x043C\x043E \x0443\x0432\x0430\x0432 \x0443\x0432\x0430\x043B\x0430 \x0443\x0432\x0430\x043B\x043E \x0443\x0432\x0430\x043B\x0438 \x0443\x0432\x0430\x0442\x0438\x043C\x0443 \x0443\x0432\x0430\x0442\x0438\x043C\x0435\x0448 \x0443\x0432\x0430\x0442\x0438\x043C\x0435 \x0443\x0432\x0430\x0442\x0438\x043C\x0435\x043C\x043E \x0443\x0432\x0430\x0442\x0438\x043C\x0435\x0442\x0435 \x0443\x0432\x0430\x0442\x0438\x043C\x0443\x0442\x044C \x0443\x044E\x0447\x0438 \x0443\x0432\x0430\x0432\x0448\x0438 \x043E\x0432\x0430\x043D\x0438\x0439 \x043E\x0432\x0430\x043D\x0430 \x043E\x0432\x0430\x043D\x0435 \x043E\x0432\x0430\x043D\x0456 \x043E\x0432\x0430\x043D\x043E\x0433\x043E \x043E\x0432\x0430\x043D\x0456\x0439 \x043E\x0432\x0430\x043D\x0438\x043C \x043E\x0432\x0430\x043D\x0438\x0445 \x0443\x0432\x0430\x043D\x043D\x044F \x0443\x0432\x0430\x043D\x043D\x044E \x0443\x0432\x0430\x043D\x043D\x044F\x043C \x0443\x0432\x0430\x043D\x043D\x044F\x0445" },
        // -juvaty
        { L"\x044E\x0432\x0430\x0442\x0438", L"\x044E\x044E \x044E\x0454\x0448 \x044E\x0454 \x044E\x0454\x043C \x044E\x0454\x043C\x043E \x044E\x0454\x0442\x0435 \x044E\x044E\x0442\x044C \x044E\x0439 \x044E\x0439\x0442\x0435 \x044E\x0439\x043C\x043E \x044E\x0432\x0430\x0432 \x044E\x0432\x0430\x043B\x0430 \x044E\x0432\x0430\x043B\x043E \x044E\x0432\x0430\x043B\x0438 \x044E\x0432\x0430\x0442\x0438\x043C\x0443 \x044E\x0432\x0430\x0442\x0438\x043C\x0435\x0448 \x044E\x0432\x0430\x0442\x0438\x043C\x0435 \x044E\x0432\x0430\x0442\x0438\x043C\x0435\x043C\x043E \x044E\x0432\x0430\x0442\x0438\x043C\x0435\x0442\x0435 \x044E\x0432\x0430\x0442\x0438\x043C\x0443\x0442\x044C \x044E\x044E\x0447\x0438 \x044E\x0432\x0430\x043D\x0438\x0439 \x044E\x0432\x0430\x043D\x0430 \x044E\x0432\x0430\x043D\x0435 \x044E\x0432\x0430\x043D\x0456 \x044E\x0432\x0430\x043D\x043D\x044F \x044E\x0432\x0430\x043D\x043D\x044E \x044E\x0432\x0430\x043D\x043D\x044F\x043C \x044E\x0432\x0430\x043D\x043D\x044F\x0445" },
        // -yty
        { L"\x0438\x0442\x0438", L"\x044E \x0443 \x0438\x0448 \x0438\x0442\x044C \x0438\x043C \x0438\x043C\x043E \x0438\x0442\x0435 \x044F\x0442\x044C \x0430\x0442\x044C \x0438\x0432 \x0438\x043B\x0430 \x0438\x043B\x043E \x0438\x043B\x0438 \x0438 \x0456\x0442\x044C \x0456\x043C\x043E \x044C \x044C\x0442\x0435 \x044C\x043C\x043E \x0438\x0442\x0438\x043C\x0443 \x0438\x0442\x0438\x043C\x0435\x0448 \x0438\x0442\x0438\x043C\x0435 \x0438\x0442\x0438\x043C\x0435\x043C\x043E \x0438\x0442\x0438\x043C\x0435\x0442\x0435 \x0438\x0442\x0438\x043C\x0443\x0442\x044C \x044F\x0447\x0438 \x0430\x0447\x0438 \x0438\x0432\x0448\x0438 \x0435\x043D\x0438\x0439 \x0435\x043D\x0430 \x0435\x043D\x0435 \x0435\x043D\x0456 \x0435\x043D\x043E\x0433\x043E \x0435\x043D\x0456\x0439 \x0435\x043D\x0438\x043C \x0435\x043D\x0438\x0445 \x0435\x043D\x043D\x044F \x0435\x043D\x043D\x044E \x0435\x043D\x043D\x044F\x043C \x0435\x043D\x043D\x044F\x0445" },
        // -ity
        { L"\x0456\x0442\x0438", L"\x0456\x044E \x0456\x0454\x0448 \x0456\x0454 \x0456\x0454\x043C\x043E \x0456\x0454\x0442\x0435 \x0456\x044E\x0442\x044C \x0456\x0432 \x0456\x043B\x0430 \x0456\x043B\x043E \x0456\x043B\x0438 \x0456\x0439 \x0456\x0439\x0442\x0435 \x0456\x0442\x0438\x043C\x0443 \x0456\x0442\x0438\x043C\x0435\x0448 \x0456\x0442\x0438\x043C\x0435 \x0456\x0442\x0438\x043C\x0443\x0442\x044C \x0456\x043D\x043D\x044F \x0456\x043D\x043D\x044E \x0456\x043D\x043D\x044F\x043C \x0456\x043D\x043D\x044F\x0445 \x044E \x0438\x0448 \x0438\x0442\x044C \x0438\x043C\x043E \x0438\x0442\x0435 \x044F\x0442\x044C" },
        // -yaty
        { L"\x044F\x0442\x0438", L"\x044F\x044E \x044F\x0454\x0448 \x044F\x0454 \x044F\x0454\x043C \x044F\x0454\x043C\x043E \x044F\x0454\x0442\x0435 \x044F\x044E\x0442\x044C \x044F\x0432 \x044F\x043B\x0430 \x044F\x043B\x043E \x044F\x043B\x0438 \x044F\x0439 \x044F\x0439\x0442\x0435 \x044F\x0439\x043C\x043E \x044F\x0442\x0438\x043C\x0443 \x044F\x0442\x0438\x043C\x0435\x0448 \x044F\x0442\x0438\x043C\x0435 \x044F\x0442\x0438\x043C\x0435\x043C\x043E \x044F\x0442\x0438\x043C\x0435\x0442\x0435 \x044F\x0442\x0438\x043C\x0443\x0442\x044C \x044F\x043D\x043D\x044F \x044F\x043D\x043D\x044E \x044F\x043D\x043D\x044F\x043C \x044F\x043D\x043D\x044F\x0445" },
        // -nuty
        { L"\x043D\x0443\x0442\x0438", L"\x043D\x0443 \x043D\x0435\x0448 \x043D\x0435 \x043D\x0435\x043C \x043D\x0435\x043C\x043E \x043D\x0435\x0442\x0435 \x043D\x0443\x0442\x044C \x043D\x0443\x0432 \x043D\x0443\x043B\x0430 \x043D\x0443\x043B\x043E \x043D\x0443\x043B\x0438 \x043D\x044C \x043D\x044C\x0442\x0435 \x043D\x0456\x0442\x044C \x043D\x0456\x043C\x043E \x043D\x0443\x0442\x0438\x043C\x0443 \x043D\x0443\x0442\x0438\x043C\x0435\x0448 \x043D\x0443\x0442\x0438\x043C\x0435 \x043D\x0443\x0442\x0438\x043C\x0435\x043C\x043E \x043D\x0443\x0442\x0438\x043C\x0435\x0442\x0435 \x043D\x0443\x0442\x0438\x043C\x0443\x0442\x044C \x043D\x0443\x0432\x0448\x0438 \x043D\x0443\x0442\x0438\x0439 \x043D\x0443\x0442\x0430 \x043D\x0443\x0442\x0435 \x043D\x0443\x0442\x0456" },
        // -ty after a consonant ("nesty", "hrysty") and in the past
        { L"\x0442\x0438", L"\x0432 \x043B\x0430 \x043B\x043E \x043B\x0438 \x0442\x0438\x043C\x0443 \x0442\x0438\x043C\x0435\x0448 \x0442\x0438\x043C\x0435 \x0442\x0438\x043C\x0435\x043C\x043E \x0442\x0438\x043C\x0435\x0442\x0435 \x0442\x0438\x043C\x0443\x0442\x044C" },
    };
    // Case endings of nouns and adjectives; the empty stem itself counts too.
    constexpr std::wstring_view kCaseEndings =
        L"\x0430 \x0443 \x044F \x044E \x0456 \x0457 \x0438 \x043E \x0435 \x0454 \x044C \x0439 \x0435\x0439 \x0454\x043C \x0435\x043C \x043E\x043C \x043E\x044E \x0435\x044E \x0454\x044E \x043E\x0432\x0456 \x0435\x0432\x0456 \x0454\x0432\x0456 \x0430\x043C \x044F\x043C \x0430\x0445 \x044F\x0445 \x0430\x043C\x0438 \x044F\x043C\x0438 \x0456\x0432 \x0457\x0432 \x0438\x0439 \x0456\x0439"
        L" \x043E\x0433\x043E \x043E\x043C\x0443 \x044C\x043E\x043C\x0443 \x0438\x043C\x0438 \x0456\x043C\x0438 \x0438\x043C \x0456\x043C \x0438\x0445 \x0456\x0445 \x043E\x0457 \x0457\x0439";
    // Verb and noun prefixes, "ne" (not) and "nai" (most).
    constexpr std::wstring_view kPrefixes =
        L"\x043D\x0435 \x043D\x0430\x0439 \x0449\x043E\x043D\x0430\x0439 \x043F\x043E \x0437\x0430 \x043D\x0430 \x0432\x0438 \x0432\x0456\x0434 \x0434\x043E \x0437 \x0437\x0456 \x0441 \x0443 \x043F\x0456\x0434 \x043F\x0435\x0440\x0435\x0434 \x043F\x0440\x0438 \x043F\x0440\x043E \x043F\x0440\x0435 \x043F\x0435\x0440\x0435 \x0440\x043E\x0437 \x0440\x043E \x0431\x0435\x0437 \x043E\x0431 \x043D\x0430\x0434";
    constexpr std::wstring_view kReflexive = L"\x0441\x044F \x0441\x044C";
    // a e ie y i yi o u yu ya.
    constexpr std::wstring_view kVowels = L"\x0430\x0435\x0454\x0438\x0456\x0457\x043E\x0443\x044E\x044F";
    // ya yu ie yi, and the letters an apostrophe separates them from: the
    // labials, r, and the consonant a prefix ends in.
    constexpr std::wstring_view kIotated = L"\x044F\x044E\x0454\x0457";
    constexpr std::wstring_view kBeforeApostrophe = L"\x0431\x043F\x0432\x043C\x0444\x0440\x0437\x0434\x043D";

    constexpr size_t kMinStem = 3;
    // A case ending on a short stem would take in most typos.
    constexpr size_t kMinNounStem = 4;
    constexpr size_t kMinBase = 4;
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

    class UkrainianRules final : public LanguageRules
    {
    public:
        explicit UkrainianRules(const Dictionary &words)
            : _words(words)
        {
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < kMinStem || HasMarkedTwin(lowerWord) || !WithApostrophe(lowerWord).empty())
                return {};
            // "u" and "v" trade places at the start of a word, after what
            // comes before it ("uchora", "vchora"), and "sja" hangs on a
            // verb or not.
            if (HasEuphonicTwin(lowerWord) || (lowerWord.size() >= kMinBase && Has(lowerWord + L"\x0441\x044F")))
                return { lowerWord.size(), false, true };
            if (lowerWord.size() < kMinStem + 2)
                return {};
            if (WordForm form = VerbForm(lowerWord); form.stem > 0)
                return form;
            return NounForm(lowerWord);
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            if (HasMarkedTwin(lowerWord) || !WithApostrophe(lowerWord).empty())
                return false;
            return AnyOf(kPrefixes, [&](std::wstring_view prefix)
            {
                if (lowerWord.size() < prefix.size() + kMinBase || !lowerWord.starts_with(prefix))
                    return false;
                std::wstring rest = lowerWord.substr(prefix.size());
                return Has(rest) || VerbForm(rest).stem != 0 || NounForm(rest).stem != 0;
            });
        }

        // "mjach" for "m'jach".
        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool) const override
        {
            if (_words.Contains(lowerWord))
                return {};
            return WithApostrophe(lowerWord);
        }

    private:
        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        // The word with an apostrophe where the list has it so, else empty.
        std::wstring WithApostrophe(const std::wstring &lowerWord) const
        {
            if (lowerWord.find(L'\'') != std::wstring::npos)
                return {};
            for (size_t i = 1; i < lowerWord.size(); ++i)
            {
                if (kIotated.find(lowerWord[i]) == std::wstring_view::npos ||
                    kBeforeApostrophe.find(lowerWord[i - 1]) == std::wstring_view::npos)
                {
                    continue;
                }
                std::wstring marked = lowerWord.substr(0, i) + L'\'' + lowerWord.substr(i);
                if (Has(marked))
                    return marked;
            }
            return {};
        }

        // The same word starting with the other of "u" and "v", before a
        // consonant.
        bool HasEuphonicTwin(const std::wstring &lowerWord) const
        {
            if (lowerWord.size() < kMinBase || (lowerWord[0] != L'\x0443' && lowerWord[0] != L'\x0432') ||
                kVowels.find(lowerWord[1]) != std::wstring_view::npos)
            {
                return false;
            }
            std::wstring other = lowerWord;
            other[0] = other[0] == L'\x0443' ? L'\x0432' : L'\x0443';
            return Has(other);
        }

        // A list word with the same letters but yi for i or ghe with upturn
        // for ghe: the word was typed without the mark.
        bool HasMarkedTwin(const std::wstring &lowerWord) const
        {
            for (uint32_t index : _words.WordsBucket(lowerWord[0], lowerWord.size()))
            {
                std::wstring_view other = _words.WordAt(index);
                if (other == lowerWord || other.size() != lowerWord.size())
                    continue;
                size_t i = 0;
                while (i < other.size() && (other[i] == lowerWord[i] || Casing::Base(other[i]) == lowerWord[i]))
                    ++i;
                if (i == other.size())
                    return true;
            }
            return false;
        }

        // A form of a verb the list has in the infinitive, with or without
        // "sja". With an ending of two letters or more that's certain.
        WordForm VerbForm(const std::wstring &word) const
        {
            std::wstring core = word;
            bool reflexive = false;
            AnyOf(kReflexive, [&](std::wstring_view particle)
            {
                if (word.size() > particle.size() + kMinStem && word.ends_with(particle))
                {
                    core = word.substr(0, word.size() - particle.size());
                    reflexive = true;
                }
                return reflexive;
            });
            if (reflexive && (Has(core) || Has(core + L"\x0441\x044F")))
                return { core.size(), false, true };
            WordForm form;
            for (const Conjugation &conjugation : kConjugations)
            {
                AnyOf(conjugation.endings, [&](std::wstring_view ending)
                {
                    // A one letter ending takes in most typos on a short stem.
                    size_t minStem = ending.size() >= 2 ? kMinStem : kMinNounStem;
                    if (core.size() < ending.size() + minStem || !core.ends_with(ending))
                        return false;
                    std::wstring infinitive = core.substr(0, core.size() - ending.size()) +
                        std::wstring(conjugation.infinitive);
                    if (Has(infinitive) || Has(infinitive + L"\x0441\x044F"))
                        form = { core.size() - ending.size(), false, ending.size() >= 2 };
                    return form.certain;
                });
                if (form.certain)
                    break;
            }
            return form;
        }

        // The same for a noun or adjective: the word is a stem of the list
        // with another case ending.
        WordForm NounForm(const std::wstring &word) const
        {
            WordForm form;
            AnyOf(kCaseEndings, [&](std::wstring_view ending)
            {
                if (word.size() < ending.size() + kMinNounStem || !word.ends_with(ending))
                    return false;
                std::wstring stem = word.substr(0, word.size() - ending.size());
                // Two vowels in a row hardly end a stem and its ending: a
                // letter typed once too often is that. After i they do
                // ("Marii").
                if (kVowels.find(ending[0]) != std::wstring_view::npos && stem.back() != L'\x0456' &&
                    kVowels.find(stem.back()) != std::wstring_view::npos)
                {
                    return false;
                }
                // Of several readings the certain one counts: "bezhluzdij"
                // is "bezhluzd" with "ij" rather than "bezhluzdi" with "j".
                if (Has(stem) || AnyOf(kCaseEndings, [&](std::wstring_view other)
                    { return other != ending && Has(stem + std::wstring(other)); }))
                {
                    bool certain = ending.size() >= 2 && stem.size() > kMinNounStem;
                    if (form.stem == 0 || certain)
                        form = { stem.size(), false, certain };
                }
                // k, h, kh become ts, z, s before this i: "travci" from
                // "travka".
                size_t softened = ending == L"\x0456" ? std::wstring_view(L"\x0446\x0437\x0441").find(stem.back()) : std::wstring_view::npos;
                if (!form.certain && softened != std::wstring_view::npos)
                {
                    std::wstring base = stem.substr(0, stem.size() - 1) + L"\x043A\x0433\x0445"[softened] + L'\x0430';
                    if (Has(base))
                        form = { stem.size() - 1, false, true };
                }
                return form.certain;
            });
            return form;
        }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeUkrainianRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<UkrainianRules>(words);
}
