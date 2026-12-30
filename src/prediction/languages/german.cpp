#include "german.h"

#include "../casing.h"
#include "../word_set.h"

#include <algorithm>
#include <iterator>
#include <cwchar>
#include <unordered_set>
#include <vector>

// German: words built from words, regular forms of listed words, the
// spoken 's ("wenn's"), nouns after "aus"/"beim", and English stems with
// German endings ("switchen"). Data: <code>_noun_markers.txt and
// <code>_s_stems.txt next to the word list.
namespace
{
    // Noun endings with one plural.
    struct Plural { const wchar_t *singular; const wchar_t *plural; };
    constexpr Plural kPlurals[] = { { L"ion", L"ionen" }, { L"t\x00E4t", L"t\x00E4ten" }, { L"ung", L"ungen" },
        { L"heit", L"heiten" }, { L"keit", L"keiten" }, { L"schaft", L"schaften" } };

    bool HasNounEnding(const std::wstring &lowerWord)
    {
        return std::any_of(std::begin(kPlurals), std::end(kPlurals), [&](const Plural &plural)
            { return lowerWord.ends_with(plural.singular) || lowerWord.ends_with(plural.plural); });
    }

    std::wstring Capitalize(std::wstring word)
    {
        if (!word.empty())
            word[0] = static_cast<wchar_t>(Casing::Upper(word[0]));
        return word;
    }

    class GermanRules final : public LanguageRules
    {
    public:
        GermanRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        void Load(const std::wstring &directory, const std::wstring &code) override
        {
            LoadWordSet(directory + code + L"_noun_markers.txt", _nounMarkers);
            LoadWordSet(directory + code + L"_s_stems.txt", _spokenSStems);
            LoadWordSet(directory + code + L"_subject_endings.txt", _subjectEndings);
            LoadWordSet(directory + code + L"_verb_prefixes.txt", _verbPrefixes);
        }

        WordForm FormOf(const std::wstring &lowerWord) const override;
        bool IsCompound(const std::wstring &lowerWord) const override;
        bool CouldBeBuilt(const std::wstring &lowerWord) const override;
        bool IsNounByEnding(const std::wstring &lowerWord) const override { return HasNounEnding(lowerWord); }
        bool CapitalizesNouns() const override { return true; }
        bool HasSpokenS() const override { return !_spokenSStems.empty(); }
        bool TakesSpokenS(const std::wstring &lowerStem, const Dictionary *other) const override;
        bool IsNounMarker(const std::wstring &lowerWord) const override { return _nounMarkers.contains(lowerWord); }
        bool IsVerbAfterSubject(const std::wstring &lowerBefore, const std::wstring &lowerWord) const override;
        bool CouldBeVerbForm(const std::wstring &lowerWord) const override;
        bool IsDerived(const std::wstring &lowerWord) const override
        {
            return PrefixedVerbStemOf(lowerWord) > 0 || FormOf(lowerWord).stem > 0 || IsCompound(lowerWord);
        }
        bool FinishesShortWords() const override { return true; }
        // "ITler", "PCler", "SPDlerin": a person named after an
        // abbreviation. With "-ler" only: other endings after two capitals
        // are rare, and a word starting with "ler" after them hardly exists.
        bool IsEndingAfterAbbreviation(const std::wstring &lowerRest) const override
        {
            return lowerRest == L"ler" || lowerRest == L"lerin" || lowerRest == L"lerinnen" ||
                lowerRest == L"lern" || lowerRest == L"lers";
        }
        float BorrowedStemCount(const std::wstring &lowerWord, const Dictionary &other, const WordCounts &otherCounts) const override;
        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const override;
        std::wstring WrittenFormOf(const std::wstring &lowerWord) const override;

    private:
        // How much more common the spelling with the sharp s has to be. The
        // list has plenty of "gross" and "weiss", all far rarer; real pairs
        // ("Masse", "Busse", "schoss") are about as common as each other.
        static constexpr int kSharpSRatio = 4;
        // A capital the list doesn't have with ss may be a name or a town
        // ("Strauss", "Assen"): the counts have to prefer the sharp s.
        static constexpr float kSharpSNameRatio = 2.0f;
        // How much more common the form with the e has to be: the spoken
        // ones are 25 to 700 times rarer, real words ("neun" and "neuen",
        // "zehn" and "Zehen") at most three times.
        static constexpr int kWrittenFormRatio = 20;
        static constexpr size_t kWrittenFormMinLength = 4;
        // A word only the counts know.
        static constexpr float kSharpSMinCount = 50.0f;
        bool IsKnownSmall(const std::wstring &lowerWord) const;
        bool IsInfinitive(const std::wstring &lowerWord) const;
        bool IsParticiple(const std::wstring &lowerWord) const;
        // The infinitive of a prefixed verb the list has in another form.
        bool IsKnownPrefixedInfinitive(const std::wstring &lowerWord) const;
        bool IsCompoundNoun(const std::wstring &lowerWord) const;
        bool IsCompoundHead(const std::wstring &lowerHead) const;
        // The stem of a form of a prefixed verb that exists, or 0
        // ("durchstreichst", "runterlaedt", "durchzustreichen").
        size_t PrefixedVerbStemOf(const std::wstring &lowerWord) const;
        size_t StemAfterPrefix(const std::wstring &prefix, const std::wstring &tail) const;

        static constexpr int kSpokenSMinFrequency = 300;
        static constexpr size_t kSpokenSMinStemLength = 3;
        static constexpr float kSpokenSAdjectiveCount = 100.0f;
        static constexpr int kCompoundMinFrequency = 50;
        // A noun of three letters at the end of a compound: only one of the
        // commonest ("Art", "Tag", "Ort"), and one that is nothing but a noun.
        static constexpr size_t kShortTailLength = 3;
        static constexpr int kShortTailMinFrequency = 20000;
        // The shortest part a built word is judged by ("find", "zeil").
        static constexpr size_t kBuiltMinPart = 4;
        static constexpr int kFormMinFrequency = 10;
        static constexpr int kRegularVerbMinFrequency = 10;
        static constexpr int kShortVerbMinFrequency = 100;
        static constexpr size_t kSubjectVerbMinStem = 3;
        static constexpr int kGenitiveMinFrequency = 20;
        static constexpr size_t kOtherStemMinLength = 4;
        // The stem before a doubled last consonant after ge- ("pin" in "gepinnt").
        static constexpr size_t kDoubledStemMinLength = 3;

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
        // Words that go before nouns ("aus", "beim"), see IsNounMarker.
        std::unordered_set<std::wstring> _nounMarkers;
        // See TakesSpokenS.
        std::unordered_set<std::wstring> _spokenSStems;
        // "subject ending" pairs ("ich e", "du st"), see IsVerbAfterSubject.
        std::unordered_set<std::wstring> _subjectEndings;
        // Verb prefixes ("durch", "auf"), see CouldBeVerbForm.
        std::unordered_set<std::wstring> _verbPrefixes;
        static constexpr size_t kPrefixedVerbMinTail = 4;
    };

    bool GermanRules::IsVerbAfterSubject(const std::wstring &lowerBefore, const std::wstring &lowerWord) const
    {
        if (lowerBefore.empty() || _subjectEndings.empty())
            return false;
        // Longest ending first: "arbeit-et" before "arbeite-t".
        for (const wchar_t *ending : { L"est", L"et", L"st", L"t", L"e" })
        {
            std::wstring_view tail = ending;
            if (!lowerWord.ends_with(tail) || lowerWord.size() < tail.size() + kSubjectVerbMinStem)
                continue;
            if (!_subjectEndings.contains(lowerBefore + L" " + std::wstring(tail)))
                continue;
            std::wstring stem = lowerWord.substr(0, lowerWord.size() - tail.size());
            // A stem on t or d takes the e before t ("arbeit-et", "red-est");
            // without it the ending is a slip, the e-form is checked on its own.
            bool tOrD = stem.back() == L't' || stem.back() == L'd';
            bool eBeforeT = tail == L"et" || tail == L"est";
            if ((tail == L"t" || tail == L"st") && tOrD)
                continue;
            if (eBeforeT && !tOrD)
                continue;
            // A verb the list knows small and fairly often.
            std::wstring infinitive = stem + L"en";
            if (_words.IsValidCasing(infinitive) && _words.FrequencyOf(infinitive) >= kShortVerbMinFrequency)
                return true;
        }
        return false;
    }

    bool GermanRules::IsKnownSmall(const std::wstring &lowerWord) const
    {
        return _words.IsValidCasing(lowerWord) && _words.FrequencyOf(lowerWord) >= kRegularVerbMinFrequency;
    }

    bool GermanRules::IsInfinitive(const std::wstring &lowerWord) const
    {
        // Its verb is in the list small, as the infinitive or by another
        // form ("rauchen": "raucht", "rauchte").
        size_t cut = lowerWord.ends_with(L"ern") || lowerWord.ends_with(L"eln") ? 1 : lowerWord.ends_with(L"en") ? 2 : 0;
        if (cut == 0 || lowerWord.size() < cut + 3)
            return false;
        std::wstring stem = lowerWord.substr(0, lowerWord.size() - cut);
        return IsKnownSmall(lowerWord) || IsKnownSmall(stem + L"t") || IsKnownSmall(stem + L"te") || IsKnownSmall(stem + L"et");
    }

    bool GermanRules::IsParticiple(const std::wstring &lowerWord) const
    {
        // A weak one from a verb the list knows small ("gemacht", "machen";
        // "gebot" in "Angebot" isn't one), or a strong one the list knows
        // small ("gestrichen").
        if (!lowerWord.starts_with(L"ge") || lowerWord.size() < 5)
            return false;
        // A stem on t or d puts an e before the t: "geleitet", "geredet".
        if (lowerWord.size() >= 7 && (lowerWord.ends_with(L"tet") || lowerWord.ends_with(L"det")) &&
            IsKnownSmall(lowerWord.substr(2, lowerWord.size() - 4) + L"en"))
        {
            return true;
        }
        if (lowerWord.ends_with(L"t"))
            return IsKnownSmall(lowerWord.substr(2, lowerWord.size() - 3) + L"en");
        return lowerWord.ends_with(L"en") && IsKnownSmall(lowerWord);
    }

    size_t GermanRules::PrefixedVerbStemOf(const std::wstring &lowerWord) const
    {
        for (const std::wstring &prefix : _verbPrefixes)
        {
            if (!lowerWord.starts_with(prefix) || lowerWord.size() < prefix.size() + kPrefixedVerbMinTail)
                continue;
            if (size_t stem = StemAfterPrefix(prefix, lowerWord.substr(prefix.size())))
                return prefix.size() + stem;
        }
        return 0;
    }

    size_t GermanRules::StemAfterPrefix(const std::wstring &prefix, const std::wstring &tail) const
    {
        // Only a verb that exists: the list has "durchstreichen", so
        // "durchstreichst" is a word; it has no "ueberhauen", so "ueberhaut"
        // is a typo. The verb without the prefix has to be there too:
        // "einfachen" is an adjective, there is no "fachen".
        auto exists = [&](const std::wstring &infinitive)
        { return _words.Contains(prefix + infinitive) && _words.Contains(infinitive); };
        auto isParticiple = [&](const std::wstring &word)
        {
            if (!word.starts_with(L"ge") || word.size() < 5)
                return false;
            if (word.ends_with(L"t"))
                return exists(word.substr(2, word.size() - 3) + L"en");
            // A strong one doesn't show its verb ("rein-geflossen"): the
            // list knowing the participle has to do. With a form on -t next
            // to it it's an infinitive ("gehoeren", "gehoert").
            std::wstring stem = word.substr(0, word.size() - (std::min)(word.size(), size_t{ 2 }));
            return word.ends_with(L"en") && IsKnownSmall(word) && !IsKnownSmall(stem + L"t") && !IsKnownSmall(stem + L"te");
        };
        auto endsLikeInfinitive = [](const std::wstring &word)
        { return word.ends_with(L"en") || word.ends_with(L"ern") || word.ends_with(L"eln"); };

        if (isParticiple(tail) || (endsLikeInfinitive(tail) && exists(tail)))
            return tail.size() - (tail.ends_with(L"en") ? 2 : 1);
        // "durch-zu-streichen".
        if (tail.starts_with(L"zu") && tail.size() >= kPrefixedVerbMinTail + 2 && endsLikeInfinitive(tail) && exists(tail.substr(2)))
            return tail.size() - 2;
        // A participle with an adjective's ending: "aufgehangene".
        for (const wchar_t *ending : { L"en", L"em", L"er", L"es", L"e" })
        {
            std::wstring_view end = ending;
            if (tail.ends_with(end) && isParticiple(tail.substr(0, tail.size() - end.size())))
                return tail.size() - end.size();
        }
        for (const wchar_t *ending : { L"test", L"ten", L"tet", L"est", L"te", L"st", L"et", L"t", L"e" })
        {
            std::wstring_view end = ending;
            if (!tail.ends_with(end) || tail.size() < end.size() + 3)
                continue;
            std::wstring stem = tail.substr(0, tail.size() - end.size());
            // A stem on t or d puts an e before the t endings, see FormOf.
            bool missesE = (stem.back() == L't' || stem.back() == L'd') && end.front() != L'e';
            if (!missesE && exists(stem + L"en"))
                return stem.size();
            // Strong verbs change their vowel after "du" and "er": "laedt"
            // is "laden", "sieht" "sehen", "gibt" "geben". Only a form the
            // list has itself.
            if ((end == L"st" || end == L"t") && IsKnownSmall(tail))
            {
                for (const auto &[changed, base] : { std::pair{ L"\x00E4", L"a" }, std::pair{ L"ie", L"e" }, std::pair{ L"i", L"e" } })
                {
                    size_t at = stem.find(changed);
                    if (at == std::wstring::npos)
                        continue;
                    std::wstring infinitive = stem;
                    infinitive.replace(at, wcslen(changed), base);
                    if (exists(infinitive + L"en"))
                        return stem.size();
                }
            }
        }
        return 0;
    }

    bool GermanRules::CouldBeVerbForm(const std::wstring &lowerWord) const
    {
        // Only a word the list has, with a capital: one it lacks altogether
        // may well be a typo ("wiederrufen"). The plural of a noun the list
        // has is a noun ("Nachricht-en", "Aufgabe-n") - unless the list has
        // the verb with that prefix as well, by its participle or its
        // infinitive with "zu" ("aufrufen": "aufgerufen", "aufzurufen").
        if (!_words.Contains(lowerWord))
            return false;
        if (IsKnownPrefixedInfinitive(lowerWord))
            return true;
        // A verb on -ieren, its participle having no "ge" to tell it by
        // ("ausspionieren", "ausspioniere": "ausspioniert"). Before the
        // plurals: the list may have the e-form with a capital, too. Not where
        // the rest is a noun ("Kurier-e", "Rentier-e").
        for (const wchar_t *ending : { L"en", L"e" })
        {
            size_t cut = wcslen(ending);
            if (!lowerWord.ends_with(std::wstring(L"ier") + ending))
                continue;
            std::wstring stem = lowerWord.substr(0, lowerWord.size() - cut);
            if (IsKnownSmall(stem + L"t") && !_words.IsValidCasing(Capitalize(stem)))
                return true;
        }
        for (const wchar_t *plural : { L"en", L"n" })
        {
            if (lowerWord.ends_with(plural) && _words.Contains(lowerWord.substr(0, lowerWord.size() - wcslen(plural))))
                return false;
        }
        if (IsInfinitive(lowerWord) || IsParticiple(lowerWord))
            return true;
        // The same after a verb prefix ("durch-streichen", "durch-gestrichen").
        for (const std::wstring &prefix : _verbPrefixes)
        {
            if (!lowerWord.starts_with(prefix) || lowerWord.size() < prefix.size() + kPrefixedVerbMinTail)
                continue;
            std::wstring tail = lowerWord.substr(prefix.size());
            if (IsInfinitive(tail) || IsParticiple(tail))
                return true;
        }
        return false;
    }

    bool GermanRules::IsKnownPrefixedInfinitive(const std::wstring &lowerWord) const
    {
        for (const std::wstring &prefix : _verbPrefixes)
        {
            if (!lowerWord.starts_with(prefix) || lowerWord.size() < prefix.size() + kPrefixedVerbMinTail)
                continue;
            std::wstring tail = lowerWord.substr(prefix.size());
            if (!IsInfinitive(tail))
                continue;
            size_t cut = tail.ends_with(L"ern") || tail.ends_with(L"eln") ? 1 : 2;
            std::wstring stem = tail.substr(0, tail.size() - cut);
            std::wstring participle = prefix + L"ge" + stem;
            // A participle on -en says it only for a verb in the present
            // tense ("angefallen", "fallt"): "eingegriffen" belongs to
            // "eingreifen", so "Eingriffen" is a noun.
            bool strongParticiple = IsKnownSmall(prefix + L"ge" + tail) && (IsKnownSmall(stem + L"t") || IsKnownSmall(stem + L"et"));
            if (IsKnownSmall(prefix + L"zu" + tail) || strongParticiple ||
                IsKnownSmall(participle + L"t") || IsKnownSmall(participle + L"et"))
            {
                return true;
            }
        }
        return false;
    }

    WordForm GermanRules::FormOf(const std::wstring &lowerWord) const
    {
        const Dictionary &dictionary = _words;
        auto isNoun = [&](const std::wstring &word, int minFrequency)
        {
            return word.size() >= 4 && dictionary.FrequencyOf(word) >= minFrequency && dictionary.IsValidCasing(Capitalize(word));
        };

        // Noun endings with one plural, in either direction: "Lotionen" in the
        // list gives "Lotion", "Mitgliedschaft" gives "Mitgliedschaften".
        // These endings make it a noun whatever casing the list has: rare words
        // it guessed ("lotionen").
        auto hasEnding = [&](const std::wstring &word) { return dictionary.FrequencyOf(word) >= kFormMinFrequency; };
        for (const Plural &plural : kPlurals)
        {
            std::wstring_view one = plural.singular, many = plural.plural;
            if (lowerWord.ends_with(many) && hasEnding(lowerWord.substr(0, lowerWord.size() - many.size()) + plural.singular))
                return { lowerWord.size() - many.size(), true, true };
            if (lowerWord.ends_with(one) && hasEnding(lowerWord.substr(0, lowerWord.size() - one.size()) + plural.plural))
                return { lowerWord.size() - one.size(), true, true };
        }

        // Verbs: the endings of a regular verb on its stem, the infinitive being
        // in the list. Every verb on -ieren is regular; others may not be
        // ("gehte"), so those need a longer word. A slip to another word doesn't
        // beat these: "verlinke" is one from "versinke", both real.
        for (const wchar_t *ending : { L"enden", L"endem", L"ender", L"endes", L"ende", L"end", L"test", L"ten", L"tet", L"te", L"st", L"t", L"e" })
        {
            std::wstring_view tail = ending;
            if (!lowerWord.ends_with(tail) || lowerWord.size() < tail.size() + 3)
                continue;
            std::wstring stem = lowerWord.substr(0, lowerWord.size() - tail.size());
            // The infinitive, or for rare verbs the form the list happens to have.
            std::wstring infinitive = stem + L"en";
            // A verb stem on t or d puts an e before the t endings ("bearbeit-et",
            // "red-ete"), so "bearbeit-tet", "bearbeit-te", "bearbeit-st" are a
            // doubled letter, not a form. Irregular forms ("hältst") are in the
            // list themselves. A participle the list has instead ("gewandt")
            // still takes its endings: "gewandt-en".
            bool eBeforeT = (tail.front() == L't' || tail == L"st") && (stem.back() == L't' || stem.back() == L'd');
            if (eBeforeT && dictionary.IsValidCasing(infinitive))
                continue;
            if (!dictionary.IsValidCasing(infinitive))
                infinitive = stem + L"t";
            if (!dictionary.IsValidCasing(infinitive))
                continue;
            int frequency = dictionary.FrequencyOf(infinitive);
            if (stem.ends_with(L"ier") && frequency >= kFormMinFrequency)
                return { stem.size(), false, true };
            // Stem plus -e is a word for every verb (first person, or the
            // subjunctive: "ich zocke", "er gehe"), however short: "Zocke" isn't
            // "Zicke". Only for a verb the list knows small and fairly often, and
            // as a regular one (a participle "ge-...-t", or a past "-te"): "kamen"
            // and "gegen" end in -en too, but "Kame" and "Gege" are no words.
            if (tail == L"e" && infinitive == stem + L"en" && frequency >= kShortVerbMinFrequency &&
                (dictionary.Contains(L"ge" + stem + L"t") || dictionary.Contains(L"ge" + stem + L"et") || dictionary.Contains(stem + L"te")))
            {
                return { stem.size(), false, true };
            }
            if (lowerWord.size() >= 8 && frequency >= kRegularVerbMinFrequency)
                return { stem.size(), false, true };
        }

        // A genitive: "Kantons", "Stadtzentrums".
        if (lowerWord.size() >= 5 && lowerWord.back() == L's' && lowerWord[lowerWord.size() - 2] != L's' &&
            isNoun(lowerWord.substr(0, lowerWord.size() - 1), kGenitiveMinFrequency))
        {
            // An adjective used as a noun ("das Gelernte") is in the list both
            // ways; with its small forms on -e and -er next to it, -es is the
            // adjective's ending ("gelerntes Wissen"), so it stays small.
            std::wstring stem = lowerWord.substr(0, lowerWord.size() - 1);
            if (stem.back() == L'e' && dictionary.IsValidCasing(stem) && dictionary.IsValidCasing(stem + L"r"))
                return { stem.size(), false, true };
            return { lowerWord.size() - 1, true, false };
        }
        // A form of a prefixed verb ("durchstreichst", "runterlaedt"): the
        // list has the verb, but only its commonest forms.
        if (size_t stem = PrefixedVerbStemOf(lowerWord))
            return { stem, false, true };
        return {};
    }

    bool GermanRules::IsCompoundNoun(const std::wstring &lowerWord) const
    {
        return lowerWord.size() >= 4 && _words.FrequencyOf(lowerWord) >= kCompoundMinFrequency && _words.IsValidCasing(Capitalize(lowerWord));
    }

    bool GermanRules::IsCompoundHead(const std::wstring &lowerHead) const
    {
        const Dictionary &dictionary = _words;
        const std::wstring &head = lowerHead;
        // As it is or with its linking letters: "Gruppe-n-chat",
        // "Zahlung-s-art", "Kind-er-garten", "Hund-e-leine".
        if (IsCompoundNoun(head) || IsCompoundNoun(head + L"e"))
            return true;
        // A verb's stem in front: "Lade-kreis", "Schreib-tisch", "Wohn-zimmer".
        // The list may have the infinitive only as a noun ("Laden"), so a
        // stem on -e counts if the list has it small ("lade") as a form.
        auto isSmallWord = [&](const std::wstring &w)
        {
            return dictionary.IsValidCasing(w) && dictionary.FrequencyOf(w) >= kCompoundMinFrequency;
        };
        // Not a participle ("gebor-en" in "geborgenen" isn't a stem).
        // A verb on -ern or -eln keeps its e: "Liefer-preis", "Sammel-mappe".
        bool keepsE = head.ends_with(L"er") || head.ends_with(L"el");
        if (!head.starts_with(L"ge") && (isSmallWord(head + L"en") || (keepsE && isSmallWord(head + L"n")) ||
            (head.back() == L'e' && isSmallWord(head) && dictionary.FrequencyOf(head + L"n") >= kCompoundMinFrequency)))
        {
            return true;
        }
        for (const wchar_t *link : { L"s", L"n", L"en", L"er", L"e" })
        {
            std::wstring_view ending = link;
            if (head.size() > ending.size() && head.ends_with(ending) &&
                IsCompoundNoun(head.substr(0, head.size() - ending.size())))
            {
                return true;
            }
        }
        return false;
    }

    bool GermanRules::IsCompound(const std::wstring &lowerWord) const
    {
        if (lowerWord.size() < 8)
            return false;
        for (size_t split = 4; split + 4 <= lowerWord.size(); ++split)
        {
            if (IsCompoundNoun(lowerWord.substr(split)) && IsCompoundHead(lowerWord.substr(0, split)))
                return true;
        }
        return false;
    }

    bool GermanRules::CouldBeBuilt(const std::wstring &lowerWord) const
    {
        // A verb prefix on an infinitive or participle of a verb the list
        // has, whether or not it has the two together: "raus-gemacht",
        // "rein-nehmen", "hin-geleitet". An infinitive only with another
        // form of its verb next to it: "morgen" and "gegen" end like one.
        auto isVerb = [&](const std::wstring &infinitive)
        {
            size_t cut = infinitive.ends_with(L"ern") || infinitive.ends_with(L"eln") ? 1 : 2;
            std::wstring stem = infinitive.substr(0, infinitive.size() - cut);
            return IsInfinitive(infinitive) && (IsKnownSmall(stem + L"t") || IsKnownSmall(stem + L"et") || IsKnownSmall(stem + L"te"));
        };
        for (const std::wstring &prefix : _verbPrefixes)
        {
            if (!lowerWord.starts_with(prefix) || lowerWord.size() < prefix.size() + kPrefixedVerbMinTail)
                continue;
            std::wstring tail = lowerWord.substr(prefix.size());
            if (isVerb(tail) || IsParticiple(tail))
                return true;
        }
        const Dictionary &dictionary = _words;
        // "un-" on a word the list has small: "un-betroffen", "un-findbar".
        if (lowerWord.starts_with(L"un") && lowerWord.size() >= 2 + kBuiltMinPart)
        {
            std::wstring tail = lowerWord.substr(2);
            if (IsKnownSmall(tail) || CouldBeBuilt(tail))
                return true;
        }
        // An adjective on "-bar" or "-ig", with or without its ending: a verb
        // stem before "-bar" ("find-bar"), a noun before "-ig", also after a
        // number or another word ("ein-zeil-ig", "stell-ige").
        std::wstring base = lowerWord;
        for (std::wstring_view ending : { L"en", L"er", L"es", L"em", L"e" })
        {
            if (base.ends_with(ending) && base.size() > ending.size() + kBuiltMinPart)
            {
                base.resize(base.size() - ending.size());
                break;
            }
        }
        if (base.ends_with(L"bar") && base.size() >= 3 + kBuiltMinPart)
        {
            std::wstring stem = base.substr(0, base.size() - 3);
            if (isVerb(stem + L"en") || isVerb(stem + L"n"))
                return true;
        }
        if (base.ends_with(L"ig") && base.size() >= 2 + kBuiltMinPart)
        {
            std::wstring stem = base.substr(0, base.size() - 2);
            for (size_t start = 0; start + kBuiltMinPart <= stem.size(); ++start)
            {
                if (start > 0 && !(IsKnownSmall(stem.substr(0, start)) || dictionary.IsValidCasing(Capitalize(stem.substr(0, start)))))
                    continue;
                std::wstring noun = Capitalize(stem.substr(start));
                if ((dictionary.IsValidCasing(noun) && !dictionary.IsValidCasing(stem.substr(start))) ||
                    dictionary.IsValidCasing(noun + L"e"))
                    return true;
            }
        }
        // A compound with a short noun at its end: "Zahl-art", "Sonder-tag".
        if (lowerWord.size() < 4 + kShortTailLength)
            return false;
        std::wstring tail = lowerWord.substr(lowerWord.size() - kShortTailLength);
        return dictionary.FrequencyOf(tail) >= kShortTailMinFrequency && dictionary.IsValidCasing(Capitalize(tail)) &&
            !dictionary.IsValidCasing(tail) && IsCompoundHead(lowerWord.substr(0, lowerWord.size() - kShortTailLength));
    }

    bool GermanRules::TakesSpokenS(const std::wstring &lowerStem, const Dictionary *other) const
    {
        // No list, no rule.
        if (_spokenSStems.empty() || lowerStem.size() < 2)
            return false;
        if (_spokenSStems.contains(lowerStem))
            return true;
        if (_spokenSStems.contains(L"-" + lowerStem))
            return false;
        // A common word written small in the list - so not a noun ("Konzepts"
        // is a genitive) and not a name. First only verb forms on -t and the
        // listed words; now it covers far more ("trags" becomes
        // "trage"): any such word of three letters or more - a verb form
        // ("trag's", "sind's", "hab's"), a conjunction ("weil's"), a pronoun
        // ("man's") - except one that stands before nouns, whose s-form is a
        // word of its own without apostrophe ("ums", "hinters"; those are in
        // the list and never get here, the markers list catches the rest). Two
        // letters only from the list above: "ers" is a typo, not "er's".
        const Dictionary &dictionary = _words;
        if (!dictionary.IsValidCasing(lowerStem) || dictionary.FrequencyOf(lowerStem) < kSpokenSMinFrequency)
            return false;
        // An English word with its own s is a plural ("bots", "captains"),
        // although the list has the stem small, as a verb form ("er bot") or
        // left over from English text. Not when German has the verb in the
        // present tense ("bring's", "find's", "sing's") or declines it as an
        // adjective ("tot's", "warm's", "cool's").
        if (other != nullptr && other->Contains(lowerStem) && other->Contains(lowerStem + L"s"))
        {
            std::wstring verb = lowerStem.back() == L'e' ? lowerStem.substr(0, lowerStem.size() - 1) : lowerStem;
            bool isVerb = IsKnownSmall(verb + L"en") && (IsKnownSmall(verb + L"t") || IsKnownSmall(verb + L"et"));
            bool isAdjective = IsKnownSmall(lowerStem + L"e") && IsKnownSmall(lowerStem + L"er") && IsKnownSmall(lowerStem + L"es");
            if (!isVerb && !isAdjective)
                return false;
        }
        // "selbe" + s is "selbes", a form of its own with "selber" next to it:
        // a stem on -e that also takes -r is a declined word, not "selbe's".
        if (lowerStem.back() == L'e' && dictionary.IsValidCasing(lowerStem + L"r"))
            return false;
        // A stem on -e whose s-form Wikipedia knows is an adjective's -es
        // ("grosses", "bewegtes"), not "grosse's"; "hättes", "wäres" it hardly has.
        if (lowerStem.back() == L'e' && _counts->CountOf(lowerStem + L"s") >= kSpokenSAdjectiveCount)
            return false;
        if (lowerStem.back() == L't')
            return true;
        return lowerStem.size() >= kSpokenSMinStemLength && !dictionary.IsValidCasing(Capitalize(lowerStem)) &&
            !_nounMarkers.contains(lowerStem);
    }

    std::wstring GermanRules::StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const
    {
        std::wstring best;
        int bestFrequency = -1;
        for (size_t at = lowerWord.find(L"ss", 1); at != std::wstring::npos; at = lowerWord.find(L"ss", at + 1))
        {
            std::wstring sharp = lowerWord.substr(0, at) + wchar_t(0x00DF) + lowerWord.substr(at + 2);
            int frequency = _words.FrequencyOf(sharp);
            int typed = _words.FrequencyOf(lowerWord);
            float count = _counts ? _counts->CountOf(sharp) : 0.0f;
            float typedCount = _counts ? _counts->CountOf(lowerWord) : 0.0f;
            bool better = typed > 0 ? frequency >= typed * kSharpSRatio
                : frequency > 0 ? !capitalized || count >= typedCount * kSharpSNameRatio
                : count >= kSharpSMinCount && count >= typedCount * kSharpSRatio;
            if (better && frequency > bestFrequency)
            {
                best = sharp;
                bestFrequency = frequency;
            }
        }
        return best;
    }

    std::wstring GermanRules::WrittenFormOf(const std::wstring &lowerWord) const
    {
        // Spoken German drops the e of -en after an h or a vowel ("gehn",
        // "gesehn", "schaun", "freun"), and film subtitles write it that way.
        // Only a word the list has small: "Schrein" is no "schreien".
        size_t n = lowerWord.size();
        if (n < kWrittenFormMinLength || lowerWord[n - 1] != L'n')
            return {};
        bool dropsE = lowerWord[n - 2] == L'h' ||
            (lowerWord[n - 2] == L'u' && (lowerWord[n - 3] == L'a' || lowerWord[n - 3] == L'e'));
        if (!dropsE || !IsKnownSmall(lowerWord))
            return {};
        std::wstring written = lowerWord.substr(0, n - 1) + L"en";
        return IsKnownSmall(written) && _words.FrequencyOf(written) >= _words.FrequencyOf(lowerWord) * kWrittenFormRatio
            ? written : std::wstring();
    }

    float GermanRules::BorrowedStemCount(const std::wstring &lowerWord, const Dictionary &other, const WordCounts &otherCounts) const
    {
        // The word itself ("Footer", "nested", "Bots"), else a stem of it with a
        // German ending: "switch-en", "scan-st", "cache-n", "slide-n",
        // "ge-merged", "un-ge-list-et" (not a doubled last letter: "suchh-en"
        // is a typo of "suchen", not English "such"). A stem has to be
        // a word of the other language's own list too, not just something its
        // counts have seen (German words and names are all over English
        // Wikipedia: "geburt"), and 4 letters at least ("more-n" is "morgen").
        auto count = [&](const std::wstring &word) { return otherCounts.CountOf(word); };
        auto stemCount = [&](const std::wstring &stem)
        {
            return stem.size() >= kOtherStemMinLength && other.IsValidCasing(stem) ? count(stem) : 0.0f;
        };
        // German doubles the last consonant of a stem with a short vowel:
        // "spam-m-en", "submit-t-en", "ge-pin-n-t". Only after one vowel
        // that follows a consonant ("such-h-en" stays a typo). After ge- the
        // stem may have three letters ("pin"); without it a three-letter
        // stem is rather a slip ("setten" is "setzen", "hitten" "bitten").
        auto isVowel = [](wchar_t c) { return c == L'a' || c == L'e' || c == L'i' || c == L'o' || c == L'u'; };
        auto doubledStemCount = [&](const std::wstring &stem, size_t minLength)
        {
            size_t n = stem.size();
            if (n < minLength + 1 || stem[n - 1] != stem[n - 2] || isVowel(stem[n - 1]) ||
                !isVowel(stem[n - 3]) || (n > 3 && isVowel(stem[n - 4])))
            {
                return 0.0f;
            }
            std::wstring single = stem.substr(0, n - 1);
            return other.IsValidCasing(single) ? count(single) : 0.0f;
        };
        float best = 0.0f;
        std::wstring word = lowerWord;
        if (word.starts_with(L"un") && word.size() > 6)
            word.erase(0, 2);
        bool participle = word.starts_with(L"ge") && word.size() > 6;
        std::vector<std::wstring> forms{ word };
        if (participle)
        {
            std::wstring rest = word.substr(2);
            forms.push_back(rest);
            // The participle as an adjective: "ge-pinnt-en", "ge-merged-e".
            for (const wchar_t *ending : { L"en", L"em", L"er", L"es", L"e" })
            {
                std::wstring_view tail = ending;
                if (rest.size() > tail.size() + kOtherStemMinLength && rest.ends_with(tail))
                {
                    std::wstring bare = rest.substr(0, rest.size() - tail.size());
                    if (bare.ends_with(L"t") || bare.ends_with(L"ed"))
                        forms.push_back(bare);
                }
            }
        }
        for (const std::wstring &form : forms)
        {
            size_t doubledMinLength = form != word ? kDoubledStemMinLength : kOtherStemMinLength;
            // "spamm-e", "submitt-e": the bare -e only on a doubled stem
            // ("mor-e" and the like are words of their own).
            if (form == word && form.ends_with(L"e"))
                best = (std::max)(best, doubledStemCount(form.substr(0, form.size() - 1), doubledMinLength));
            // "ge-merged" as it is; "ge-trunk" isn't a participle.
            if (form != lowerWord && (form.ends_with(L"ed") || form.ends_with(L"t")))
                best = (std::max)(best, stemCount(form));
            for (const wchar_t *ending : { L"en", L"n", L"est", L"st", L"et", L"t", L"ed" })
            {
                std::wstring_view tail = ending;
                if (!form.ends_with(tail))
                    continue;
                // After ge- only a participle's ending: "ge-bias-en" is no form.
                bool participleEnding = tail == L"t" || tail == L"et" || tail == L"ed";
                if (form != word && !participleEnding)
                    continue;
                std::wstring stem = form.substr(0, form.size() - tail.size());
                if (tail == L"n")
                {
                    // Only after an e that is the stem's own: "cache-n", "slide-n".
                    if (stem.size() > kOtherStemMinLength && stem.back() == L'e')
                        best = (std::max)(best, stemCount(stem));
                    continue;
                }
                // "gig-s-t" isn't "gigs": an s before the t is the -st ending.
                if (tail == L"t" && stem.back() == L's')
                    continue;
                // After t or d the ending is -et: "ge-start-t-e" is a slip
                // of "gestartet", not a form.
                if (tail == L"t" && (stem.back() == L't' || stem.back() == L'd'))
                    continue;
                best = (std::max)(best, stemCount(stem));
                best = (std::max)(best, doubledStemCount(stem, doubledMinLength));
                // "ge-merg-t" is "merge"; "mor-en" isn't "more" (the -n above),
                // "wid-st" isn't "wide".
                if (participle && form != word && tail != L"en" && stem.size() >= kOtherStemMinLength)
                    best = (std::max)(best, stemCount(stem + L"e"));
            }
        }
        return best;
    }
}

std::unique_ptr<LanguageRules> MakeGermanRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<GermanRules>(words, std::move(counts));
}
