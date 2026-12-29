#include "turkish.h"

#include "../casing.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// Turkish. Words are built by chains of suffixes ("ev-ler-imiz-de-ki",
// "yap-ami-yor-sunuz"), far more than any list holds, so a word that is a
// word of the list with a valid chain is left as typed. A chain is valid if
// the suffixes follow each other as Turkish allows and each takes the vowel
// and consonant its neighbours ask for (vowel harmony, d or t, the buffer
// consonants): a typo rarely passes that.
//
// Turkish is also often typed without its marks ("sicak" for sicak with a
// dotless i, "gorusuruz"): a word the list lacks is read with them put back.
namespace
{
    constexpr std::wstring_view kVowels = L"aei\x0131o\x00F6u\x00FC\x00E2\x00EE\x00FB";
    // Consonants a following d or c turns into t or c-cedilla.
    constexpr std::wstring_view kVoiceless = L"p\x00E7tkfhs\x015F";

    bool IsVowel(wchar_t c) { return kVowels.find(c) != std::wstring_view::npos; }

    // The last vowel before position end, or 0.
    wchar_t LastVowel(std::wstring_view word, size_t end)
    {
        while (end > 0)
        {
            if (IsVowel(word[--end]))
                return word[end];
        }
        return 0;
    }

    // Whether a vowel takes the front forms (e i o-umlaut u-umlaut).
    bool IsFront(wchar_t v)
    {
        return v == L'e' || v == L'i' || v == 0x00F6 || v == 0x00FC || v == 0x00EE;
    }

    // The two-way vowel (a or e) and the four-way one (dotless i, i, u,
    // u umlaut) after a vowel.
    wchar_t TwoWay(wchar_t v) { return IsFront(v) ? L'e' : L'a'; }
    wchar_t FourWay(wchar_t v)
    {
        if (v == L'o' || v == L'u' || v == 0x00FB)
            return L'u';
        if (v == 0x00F6 || v == 0x00FC)
            return 0x00FC;
        return IsFront(v) ? L'i' : 0x0131;
    }

    // What has been built so far decides what may follow.
    enum State : unsigned
    {
        // A noun or adjective: bare, plural, with a possessive (my, your),
        // with the third person possessive (which takes n before a case),
        // with a case, with -ki, with a predicate ending.
        Noun = 1u << 0,
        Plural = 1u << 1,
        Possessive = 1u << 2,
        Third = 1u << 3,
        Case = 1u << 4,
        Genitive = 1u << 5,
        Predicate = 1u << 6,
        // A verb: bare stem, negated, and after each tense.
        Verb = 1u << 7,
        Negated = 1u << 8,
        Past = 1u << 9,
        Perfect = 1u << 10,
        Progressive = 1u << 11,
        Future = 1u << 12,
        Aorist = 1u << 13,
        Conditional = 1u << 14,
        Optative = 1u << 15,
        Necessity = 1u << 16,
        // Verbal nouns that need a possessive ("yaptigim").
        Participle = 1u << 17,
        Done = 1u << 18,
    };
    constexpr unsigned kNominal = Noun | Plural | Possessive | Third;
    constexpr unsigned kTenses = Past | Perfect | Progressive | Future | Aorist | Necessity | Conditional;

    // Pattern letters: A = a or e, I = the four-way vowel, D = d or t, C = c
    // or c-cedilla, K = k or g-breve (before a vowel); (y) (n) (s) only
    // after a vowel, (I) (A) only after a consonant; other letters as is.
    struct Suffix
    {
        const wchar_t *pattern;
        unsigned from;
        unsigned to;
    };

    constexpr Suffix kSuffixes[] = {
        // Derivation.
        { L"lIK", Noun, Noun }, { L"lI", Noun, Noun }, { L"sIz", Noun, Noun }, { L"CI", Noun, Noun },
        { L"CA", Noun, Noun }, { L"CIK", Noun, Noun }, { L"lA\x015F", Noun, Verb }, { L"lA", Noun, Verb },
        { L"lAn", Noun, Verb },
        // Number, possessives, cases.
        { L"lAr", Noun, Plural },
        { L"(I)m", Noun | Plural, Possessive }, { L"(I)n", Noun | Plural, Possessive },
        { L"(I)mIz", Noun | Plural, Possessive }, { L"(I)nIz", Noun | Plural, Possessive },
        { L"(s)I", Noun, Third }, { L"I", Plural, Third }, { L"lArI", Noun, Third },
        { L"(y)I", Noun | Plural | Possessive, Case }, { L"nI", Third, Case },
        { L"(y)A", Noun | Plural | Possessive, Case }, { L"nA", Third, Case },
        { L"DA", Noun | Plural | Possessive, Case }, { L"ndA", Third, Case },
        { L"DAn", Noun | Plural | Possessive, Case }, { L"ndAn", Third, Case },
        { L"(n)In", Noun | Plural | Possessive, Genitive }, { L"nIn", Third, Genitive },
        { L"(y)lA", Noun | Plural | Possessive | Third, Case },
        { L"(n)CA", Noun | Plural | Possessive | Third, Case },
        { L"ki", Case | Genitive, Noun },
        // Predicates: "-dir", "-dim", "-mis", "-se", "-im", "-ken".
        { L"DIr", kNominal | Case | Genitive | Perfect | Progressive | Future | Necessity | Predicate, Predicate },
        { L"DIrlAr", kNominal | Case | Genitive, Done },
        { L"(y)DI", kNominal | Case | Genitive | Perfect | Progressive | Future | Aorist | Necessity | Conditional, Past },
        { L"(y)mI\x015F", kNominal | Case | Genitive | Progressive | Future | Aorist | Necessity | Past, Perfect },
        { L"(y)sA", kNominal | Case | Genitive | Progressive | Future | Aorist | Necessity | Past | Perfect, Conditional },
        { L"(y)ken", kNominal | Case | Perfect | Progressive | Future | Aorist | Necessity, Done },
        { L"(y)Im", kNominal | Case | Perfect | Progressive | Future | Aorist | Necessity, Done },
        { L"sIn", kNominal | Case | Perfect | Progressive | Future | Aorist | Necessity, Done },
        { L"(y)Iz", kNominal | Case | Perfect | Progressive | Future | Aorist | Necessity, Done },
        { L"sInIz", kNominal | Case | Perfect | Progressive | Future | Aorist | Necessity, Done },
        { L"lAr", Perfect | Progressive | Future | Aorist | Necessity | Past | Conditional, Predicate },
        { L"m", Past | Conditional, Done }, { L"n", Past | Conditional, Done },
        { L"k", Past | Conditional, Done }, { L"nIz", Past | Conditional, Done },
        // Voice and ability.
        { L"(I)l", Verb, Verb }, { L"In", Verb, Verb }, { L"n", Verb, Verb }, { L"DIr", Verb, Verb },
        { L"t", Verb, Verb }, { L"(I)\x015F", Verb, Verb }, { L"Ir", Verb, Verb }, { L"Il", Verb, Verb },
        { L"(y)Abil", Verb | Negated, Verb }, { L"(y)Iver", Verb, Verb }, { L"(y)Adur", Verb, Verb },
        // Negation and impossibility.
        { L"mA", Verb, Negated }, { L"(y)AmA", Verb, Negated },
        // Tenses and moods.
        { L"DI", Verb | Negated, Past }, { L"mI\x015F", Verb | Negated, Perfect },
        { L"Iyor", Verb, Progressive },
        // The vowel of "-ma" closes before "-yor" ("gel-mi-yor").
        { L"mIyor", Verb, Progressive }, { L"(y)AmIyor", Verb, Progressive },
        { L"(y)AcAK", Verb | Negated, Future }, { L"Ar", Verb, Aorist }, { L"(I)r", Verb, Aorist },
        { L"mAz", Verb, Aorist }, { L"mAm", Verb, Done }, { L"mAyIz", Verb, Done },
        { L"(y)AmAz", Verb, Aorist }, { L"(y)AmAm", Verb, Done },
        { L"mAlI", Verb | Negated, Necessity }, { L"sA", Verb | Negated, Conditional },
        { L"(y)A", Verb | Negated, Optative }, { L"mAktA", Verb | Negated, Progressive },
        { L"(y)AyIm", Verb | Negated, Done }, { L"(y)AlIm", Verb | Negated, Done },
        { L"(y)AsIn", Verb | Negated, Done },
        { L"sIn", Verb | Negated, Done }, { L"sInlAr", Verb | Negated, Done },
        { L"(y)In", Verb | Negated, Done }, { L"(y)InIz", Verb | Negated, Done },
        // Verbal nouns and converbs.
        { L"mAK", Verb | Negated, Noun }, { L"mA", Verb, Noun }, { L"(y)I\x015F", Verb | Negated, Noun },
        { L"(y)IcI", Verb | Negated, Noun }, { L"(y)An", Verb | Negated, Noun }, { L"(y)AcAK", Verb | Negated, Participle },
        { L"DIK", Verb | Negated, Participle }, { L"mI\x015F", Verb | Negated, Noun },
        { L"(y)ArAk", Verb | Negated, Done }, { L"(y)Ip", Verb | Negated, Done },
        { L"(y)IncA", Verb | Negated, Done }, { L"(y)AlI", Verb | Negated, Done },
        { L"mAdAn", Verb, Done }, { L"DIkCA", Verb | Negated, Done },
        { L"(I)m", Participle, Possessive }, { L"(I)n", Participle, Possessive }, { L"(s)I", Participle, Third },
        { L"(I)mIz", Participle, Possessive }, { L"(I)nIz", Participle, Possessive }, { L"lArI", Participle, Third },
    };
    constexpr unsigned kEnds = Noun | Plural | Possessive | Third | Case | Genitive | Predicate | Verb | Negated | Past |
        Perfect | Progressive | Future | Aorist | Conditional | Optative | Necessity | Done;
    // Suffixes chained at most ("yap-tir-a-bil-ecek-ler-mis").
    constexpr int kMaxSuffixes = 6;

    // Where the chain from `at` on may end the word. harmonyFrom: the vowel
    // that decides the first suffix (0: the word's own letters).
    struct Chain
    {
        std::wstring_view word;
        bool looseHarmony = false; // foreign names after an apostrophe

        bool Parse(size_t at, unsigned state, int depth, int &suffixes, wchar_t harmony) const
        {
            if (at == word.size())
                return (state & kEnds) != 0;
            if (depth >= kMaxSuffixes)
                return false;
            for (const Suffix &suffix : kSuffixes)
            {
                if ((suffix.from & state) == 0)
                    continue;
                size_t end = Match(suffix.pattern, at, harmony);
                if (end == std::wstring_view::npos || end == at)
                    continue;
                wchar_t next = LastVowel(word, end);
                if (Parse(end, suffix.to, depth + 1, suffixes, next != 0 ? next : harmony))
                {
                    ++suffixes;
                    return true;
                }
            }
            return false;
        }

        // The end of the suffix if the word has it at `at`, else npos.
        size_t Match(const wchar_t *pattern, size_t at, wchar_t harmony) const
        {
            size_t i = at;
            const bool afterVowel = at > 0 && IsVowel(word[at - 1]);
            for (const wchar_t *p = pattern; *p != L'\0'; ++p)
            {
                if (*p == L'(')
                {
                    const wchar_t optional = p[1];
                    p += 2;
                    const bool buffer = optional == L'y' || optional == L'n' || optional == L's';
                    if (buffer != afterVowel)
                        continue;
                    if (i >= word.size())
                        return std::wstring_view::npos;
                    if (buffer ? word[i] != optional : !IsSuffixVowel(optional, word[i], harmony))
                        return std::wstring_view::npos;
                    if (!buffer)
                        harmony = word[i];
                    ++i;
                    continue;
                }
                if (i >= word.size())
                    return std::wstring_view::npos;
                const wchar_t c = word[i];
                const bool afterVoiceless = i > 0 && kVoiceless.find(word[i - 1]) != std::wstring_view::npos;
                switch (*p)
                {
                case L'A':
                case L'I':
                    if (!IsSuffixVowel(*p, c, harmony))
                        return std::wstring_view::npos;
                    harmony = c;
                    break;
                case L'D':
                    if (c != (afterVoiceless ? L't' : L'd'))
                        return std::wstring_view::npos;
                    break;
                case L'C':
                    if (c != (afterVoiceless ? wchar_t(0x00E7) : L'c'))
                        return std::wstring_view::npos;
                    break;
                case L'K':
                {
                    // k stays at the end and before a consonant, g-breve
                    // before a vowel.
                    const bool beforeVowel = i + 1 < word.size() && IsVowel(word[i + 1]);
                    if (c != (beforeVowel ? wchar_t(0x011F) : L'k'))
                        return std::wstring_view::npos;
                    break;
                }
                default:
                    if (c != *p)
                        return std::wstring_view::npos;
                    if (IsVowel(c))
                        harmony = c;
                    break;
                }
                ++i;
            }
            return i;
        }

        bool IsSuffixVowel(wchar_t kind, wchar_t c, wchar_t harmony) const
        {
            if (looseHarmony)
                return kind == L'A' ? (c == L'a' || c == L'e') : (c == L'i' || c == 0x0131 || c == L'u' || c == 0x00FC);
            return c == (kind == L'A' ? TwoWay(harmony) : FourWay(harmony));
        }
    };

    // The softened consonant before a vowel back to the one of the stem.
    wchar_t Hardened(wchar_t c)
    {
        switch (c)
        {
        case L'b': return L'p';
        case L'c': return 0x00E7;
        case L'd': return L't';
        case 0x011F: return L'k';
        case L'g': return L'k';
        default: return 0;
        }
    }

    // The word is a list word with marks left out if it has these letters
    // where the list has marked ones.
    bool IsPlainOf(wchar_t plain, wchar_t marked)
    {
        return plain != marked && Casing::BaseWithoutUmlauts(marked) == plain;
    }

    constexpr size_t kMinWord = 4;
    constexpr size_t kMinStem = 2;
    // A stem the list has at least this often; a two-letter one much more.
    constexpr int kMinFrequency = 20;
    constexpr int kMinShortFrequency = 2000;
    // Marks are put back into at most this many letters.
    constexpr size_t kMaxMarkable = 10;
    constexpr size_t kMaxMarkableForForms = 7;

    class TurkishRules final : public LanguageRules
    {
    public:
        TurkishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool MarksAreLeftOut() const override { return true; }
        bool TypedWithoutMarks() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            // A circumflex is typed on purpose and lists mostly lack it
            // ("kutuphanesine" with one): known without it, known with it.
            std::wstring plain = lowerWord;
            for (wchar_t &c : plain)
                c = c == 0x00E2 ? L'a' : c == 0x00EE ? L'i' : c == 0x00FB ? L'u' : c;
            if (plain != lowerWord && (_words.Contains(plain) || FormOf(plain).stem > 0))
                return { plain.size(), false, true };

            size_t apostrophe = lowerWord.find(L'\'');
            if (apostrophe != std::wstring::npos)
                return AfterApostrophe(lowerWord, apostrophe);
            if (lowerWord.size() < kMinWord || HasMarkedTwin(lowerWord))
                return {};
            int suffixes = 0;
            size_t stem = StemOf(lowerWord, suffixes);
            if (stem == 0 || (suffixes == 1 && IsSwapOfCommonWord(lowerWord)))
                return {};
            // A long stem, or two suffixes or more on a shorter one: no typo
            // of another word looks like that.
            return { stem, false, (suffixes >= 2 && stem >= 3) || stem >= 5 };
        }

        bool IsDerived(const std::wstring &lowerWord) const override { return FormOf(lowerWord).stem > 0; }

        std::wstring StandardSpellingOf(const std::wstring &lowerWord, bool capitalized) const override
        {
            if (lowerWord.size() < 3 || _words.Contains(lowerWord))
                return {};
            std::vector<size_t> at;
            bool marked = false;
            for (size_t i = 0; i < lowerWord.size(); ++i)
            {
                wchar_t c = lowerWord[i];
                // A capital I without its dot, typed on a keyboard that has
                // no dotted one ("Istanbul").
                if ((i == 0 && capitalized && c == 0x0131) || c == L'c' || c == L'g' || c == L'i' || c == L'o' ||
                    c == L's' || c == L'u')
                {
                    at.push_back(i);
                }
                else if (c > L'z')
                    marked = true;
            }
            // Typed with marks: the keyboard has them.
            if (marked || at.empty() || at.size() > kMaxMarkable)
                return {};
            // "Instagram'da": the name as typed is one the list has.
            const size_t apostrophe = lowerWord.find(L'\'');
            if (apostrophe != std::wstring::npos && _words.Contains(lowerWord.substr(0, apostrophe)))
                return {};
            std::wstring best;
            float bestWeight = 0.0f;
            std::vector<std::wstring> forms;
            std::wstring variant = lowerWord;
            const size_t combinations = size_t(1) << at.size();
            for (size_t mask = 1; mask < combinations; ++mask)
            {
                for (size_t k = 0; k < at.size(); ++k)
                    variant[at[k]] = (mask >> k) & 1 ? Marked(lowerWord[at[k]]) : lowerWord[at[k]];
                std::wstring_view stem = std::wstring_view(variant).substr(0, apostrophe);
                float weight = static_cast<float>(_words.FrequencyOf(variant));
                if (apostrophe != std::wstring::npos && weight == 0.0f && AfterApostrophe(variant, apostrophe).stem > 0)
                    weight = static_cast<float>(_words.FrequencyOf(std::wstring(stem)));
                if (weight == 0.0f && _counts->CountOf(variant) >= kMinVariantCount)
                    weight = _counts->CountOf(variant);
                if (weight > bestWeight)
                {
                    best = variant;
                    bestWeight = weight;
                }
                else if (weight == 0.0f && best.empty() && at.size() <= kMaxMarkableForForms)
                {
                    int suffixes = 0;
                    if (apostrophe == std::wstring::npos && variant.size() >= kMinWord && StemOf(variant, suffixes) != 0)
                        forms.push_back(variant);
                }
            }
            // A word nothing lists, read as a built one: only if there is
            // one reading and the word as typed is none itself.
            if (best.empty())
            {
                int suffixes = 0;
                if (forms.size() == 1 && StemOf(lowerWord, suffixes) == 0 && _counts->CountOf(lowerWord) == 0.0f)
                    return forms[0];
                return {};
            }
            // A word the counts know about as well is that word.
            if (_counts->CountOf(lowerWord) * kOwnRatio > (std::max)(_counts->CountOf(best), bestWeight))
                return {};
            return best;
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override { return FormOf(lowerWord).stem > 0; }

    private:
        static constexpr float kOwnRatio = 10.0f;
        // A spelling only the counts know has to be one people write.
        static constexpr float kMinVariantCount = 50.0f;
        static constexpr int kSwapMinFrequency = 10000;
        static constexpr float kSwapRatio = 1000.0f;

        // Two letters typed the wrong way round: "guzle" is "guzel" far
        // sooner than a form of "guz" (autumn).
        bool IsSwapOfCommonWord(const std::wstring &lowerWord) const
        {
            // A form somebody does write is counted now and then; one written
            // far less often than the swapped word is still the slip.
            const float own = _counts->CountOf(lowerWord);
            std::wstring swapped = lowerWord;
            for (size_t i = 0; i + 1 < swapped.size(); ++i)
            {
                std::swap(swapped[i], swapped[i + 1]);
                const int frequency = swapped != lowerWord ? _words.FrequencyOf(swapped) : 0;
                const bool common = frequency >= kSwapMinFrequency && own * kSwapRatio < static_cast<float>(frequency);
                std::swap(swapped[i], swapped[i + 1]);
                if (common)
                    return true;
            }
            return false;
        }

        static wchar_t Marked(wchar_t c)
        {
            switch (c)
            {
            case L'c': return 0x00E7;
            case L'g': return 0x011F;
            case L'i': return 0x0131;
            case L'o': return 0x00F6;
            case L's': return 0x015F;
            case L'u': return 0x00FC;
            case 0x0131: return L'i';
            default: return c;
            }
        }

        // A word with all of the typed marks and more in the list: the typed
        // one is that word without them, no form.
        bool HasMarkedTwin(const std::wstring &lowerWord) const
        {
            auto scan = [&](wchar_t first)
            {
                for (uint32_t index : _words.WordsBucket(first, lowerWord.size()))
                {
                    std::wstring_view other = _words.WordAt(index);
                    size_t i = 0;
                    bool differs = false;
                    for (; i < other.size(); ++i)
                    {
                        if (other[i] == lowerWord[i])
                            continue;
                        if (!IsPlainOf(lowerWord[i], other[i]))
                            break;
                        differs = true;
                    }
                    if (i == other.size() && differs)
                        return true;
                }
                return false;
            };
            return scan(lowerWord[0]) || (Casing::UmlautOf(lowerWord[0]) != 0 && scan(Casing::UmlautOf(lowerWord[0])));
        }

        int FrequencyNeeded(size_t stemLength) const
        {
            return stemLength <= kMinStem ? kMinShortFrequency : kMinFrequency;
        }

        bool IsNounStem(const std::wstring &stem) const { return _words.FrequencyOf(stem) >= FrequencyNeeded(stem.size()); }

        // A verb stem: the list has its infinitive or past tense.
        bool IsVerbStem(const std::wstring &stem) const
        {
            wchar_t vowel = LastVowel(stem, stem.size());
            if (vowel == 0)
                return false;
            const int needed = stem.size() <= kMinStem ? kMinFrequency : 5;
            std::wstring infinitive = stem + L'm' + TwoWay(vowel) + L'k';
            if (_words.FrequencyOf(infinitive) >= needed)
                return true;
            const bool voiceless = kVoiceless.find(stem.back()) != std::wstring_view::npos;
            std::wstring past = stem + (voiceless ? L't' : L'd') + FourWay(vowel);
            return _words.FrequencyOf(past) >= (stem.size() <= kMinStem ? kMinShortFrequency : kMinFrequency);
        }

        // The length of the stem in the word if it is a list word with a
        // chain of suffixes, else 0; suffixes is set to the chain's length.
        size_t StemOf(const std::wstring &word, int &suffixes) const
        {
            Chain chain{ word };
            for (size_t length = word.size() - 1; length >= kMinStem; --length)
            {
                std::wstring surface = word.substr(0, length);
                const wchar_t vowel = LastVowel(surface, surface.size());
                if (vowel == 0)
                    continue;
                suffixes = 0;
                const bool vowelNext = IsVowel(word[length]);
                if (IsNounStem(surface) && Fits(chain, surface, Noun, suffixes, vowel))
                    return length;
                if (IsVerbStem(surface) && Fits(chain, surface, Verb, suffixes, vowel))
                    return length;
                if (vowelNext)
                {
                    // "kitab-i" from "kitap", "gid-er" from "git".
                    if (wchar_t hard = Hardened(surface.back()))
                    {
                        std::wstring stem = surface;
                        stem.back() = hard;
                        if ((IsNounStem(stem) && Fits(chain, surface, Noun, suffixes, vowel)) ||
                            (IsVerbStem(stem) && Fits(chain, surface, Verb, suffixes, vowel)))
                        {
                            return length;
                        }
                    }
                    // "sehr-i" from "sehir", "hakk-i" from "hak".
                    if (length >= 3 && !IsVowel(surface.back()) && !IsVowel(surface[length - 2]))
                    {
                        std::wstring stem = surface;
                        stem.insert(length - 1, 1, FourWay(vowel));
                        if (IsNounStem(stem) && Fits(chain, surface, Noun, suffixes, FourWay(vowel)))
                            return length;
                        if (surface.back() == surface[length - 2] && IsNounStem(surface.substr(0, length - 1)) &&
                            Fits(chain, surface, Noun, suffixes, vowel))
                        {
                            return length;
                        }
                    }
                }
                // "bekli-yor" is "bekle", "ari-yor" is "ara".
                if (word.compare(length, 4, std::wstring(1, FourWay(vowel)) + L"yor") == 0)
                {
                    for (wchar_t final : { L'a', L'e' })
                    {
                        std::wstring stem = surface + final;
                        if (TwoWay(vowel) == final && IsVerbStem(stem) && Fits(chain, surface, Verb, suffixes, vowel))
                            return length;
                    }
                }
            }
            return 0;
        }

        bool Fits(const Chain &chain, const std::wstring &surface, unsigned state, int &suffixes, wchar_t vowel) const
        {
            suffixes = 0;
            if (chain.Parse(surface.size(), state, 0, suffixes, vowel))
                return true;
            // Loan words ending in l or t after a back vowel take front
            // suffixes ("saat-ler", "rol-u" with a u umlaut).
            if (!IsFront(vowel) && (surface.back() == L'l' || surface.back() == L't'))
            {
                suffixes = 0;
                return chain.Parse(surface.size(), state, 0, suffixes, vowel == L'o' || vowel == L'u' ? wchar_t(0x00FC) : L'e');
            }
            return false;
        }

        // "Istanbul'da": a name the lists or counts know, with suffixes after
        // the apostrophe. A name is written with a capital.
        WordForm AfterApostrophe(const std::wstring &lowerWord, size_t apostrophe) const
        {
            if (apostrophe < 2 || apostrophe + 1 >= lowerWord.size())
                return {};
            std::wstring stem = lowerWord.substr(0, apostrophe);
            const bool listed = _words.Contains(stem);
            if (!listed && _counts->CountOf(stem) == 0.0f)
                return {};
            std::wstring joined = stem + lowerWord.substr(apostrophe + 1);
            Chain chain{ joined };
            // Foreign names are spoken as they are, not as written: any
            // vowel.
            chain.looseHarmony = true;
            int suffixes = 0;
            wchar_t vowel = LastVowel(stem, stem.size());
            if (!chain.Parse(stem.size(), Noun, 0, suffixes, vowel != 0 ? vowel : L'e'))
                return {};
            const bool proper = listed && !_words.IsValidCasing(stem);
            return { apostrophe, proper, true };
        }

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakeTurkishRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<TurkishRules>(words, std::move(counts));
}
