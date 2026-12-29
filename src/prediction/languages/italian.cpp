#include "italian.h"

#include "../word_set.h"

#include <algorithm>
#include <string_view>
#include <unordered_set>

// Italian. Accents are shared with every language (casing.h,
// autocorrect.cpp); what is Italian is the elision: a short word loses its
// vowel before the next one and is written onto it with an apostrophe
// ("l'amico", "dell'arte", "quest'anno"). The word after the apostrophe is a
// word like any other. The words that elide are in it_IT_elisions.txt.
// And the verb: a regular one has some fifty forms, more than a list holds
// for every verb ("sorseggiai", "cucin\u00f2", "spiegala"), so a form of a
// verb the list has in the infinitive is left as typed.
namespace
{
    // What the endings of the three conjugations are, after the stem. A bare
    // vowel is left out: any word may end in one.
    struct Conjugation
    {
        const wchar_t *infinitive;
        std::wstring_view endings;
    };
    // Space separated; 0x00F2 o grave, 0x00E0 a grave, 0x00EC i grave,
    // 0x00E9 e acute.
    constexpr Conjugation kConjugations[] = {
        { L"are",
            L"iamo ate ano ino avo avi ava avamo avate avano ai asti \x00F2 ammo aste arono "
            L"er\x00F2 erai er\x00E0 eremo erete eranno erei eresti erebbe eremmo ereste erebbero "
            L"ando ato ata ati assi asse assimo assero" },
        { L"ere",
            L"iamo ete ono ano evo evi eva evamo evate evano ei esti \x00E9 emmo este erono "
            L"er\x00F2 erai er\x00E0 eremo erete eranno erei eresti erebbe eremmo ereste erebbero "
            L"endo uto uta uti ute essi esse essimo essero" },
        { L"ire",
            L"iamo ite ono ano ivo ivi iva ivamo ivate ivano ii isti \x00EC immo iste irono "
            L"ir\x00F2 irai ir\x00E0 iremo irete iranno irei iresti irebbe iremmo ireste irebbero "
            L"endo ito ita iti issi isse issimo issero isco isci isce iscono isca" },
    };
    // Pronouns written onto an infinitive ("spiegarlo") or an imperative
    // ("spiegalo").
    constexpr const wchar_t *kClitics[] = { L"mi", L"ti", L"si", L"ci", L"vi", L"lo", L"la", L"li", L"le", L"ne",
        L"gli" };
    constexpr size_t kMinStem = 3;
    // The infinitive has to be a word people write, not the list's noise.
    constexpr int kMinInfinitiveFrequency = 10;

    // a, e, i, o, u, plain or accented (grave, e also acute), and h: an
    // elided word is only written before these.
    bool OpensElision(wchar_t c)
    {
        return std::wstring_view(L"aeiouh\x00E0\x00E8\x00E9\x00EC\x00F2\x00F9").find(c) != std::wstring_view::npos;
    }

    class ItalianRules final : public LanguageRules
    {
    public:
        explicit ItalianRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        void Load(const std::wstring &directory, const std::wstring &code) override
        {
            LoadWordSet(directory + code + L"_elisions.txt", _elided);
        }

        size_t ElidedLength(const std::wstring &lowerWord) const override
        {
            size_t apostrophe = lowerWord.find(L'\'');
            if (apostrophe == std::wstring::npos)
                return 0;
            size_t length = apostrophe + 1;
            // Nothing after it yet ("l'" being typed), or a word that
            // can follow an elision. Not "c'mon".
            if (!_elided.contains(lowerWord.substr(0, length)) ||
                (length < lowerWord.size() && !OpensElision(lowerWord[length])))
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
                    // "cercare", "pagare" keep their hard sound with an h
                    // before e and i ("cercher\u00f2", "paghiamo"): "cercer\u00f2"
                    // is that h left out.
                    if (conjugation.infinitive[0] == L'a' && std::wstring_view(L"ei").find(ending[0]) != std::wstring_view::npos)
                    {
                        if (stem.back() == L'c' || stem.back() == L'g')
                            continue;
                        if (stem.ends_with(L"ch") || stem.ends_with(L"gh"))
                            stem.pop_back();
                    }
                    if (HasInfinitive(stem, conjugation.infinitive))
                        return { lowerWord.size() - ending.size() };
                }
            }
            for (std::wstring_view clitic : kClitics)
            {
                if (lowerWord.size() < clitic.size() + kMinStem + 1 || !lowerWord.ends_with(clitic))
                    continue;
                std::wstring verb = lowerWord.substr(0, lowerWord.size() - clitic.size());
                // "spiegar-lo" (the infinitive without its e), "spiega-lo",
                // "scrivi-lo".
                std::wstring stem = verb.substr(0, verb.size() - 1);
                if ((verb.back() == L'r' && std::wstring_view(L"aei").find(verb[verb.size() - 2]) != std::wstring_view::npos &&
                        _words.FrequencyOf(verb + L'e') >= kMinInfinitiveFrequency) ||
                    (verb.back() == L'a' && HasInfinitive(stem, L"are")) ||
                    (verb.back() == L'i' && (HasInfinitive(stem, L"ere") || HasInfinitive(stem, L"ire"))))
                {
                    return { stem.size() };
                }
            }
            return {};
        }

    private:
        bool HasInfinitive(const std::wstring &stem, const wchar_t *infinitive) const
        {
            return stem.size() >= kMinStem && _words.FrequencyOf(stem + infinitive) >= kMinInfinitiveFrequency;
        }

        const Dictionary &_words;
        std::unordered_set<std::wstring> _elided;
    };
}

std::unique_ptr<LanguageRules> MakeItalianRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<ItalianRules>(words);
}
