#include "arabic.h"

#include "../casing.h"
#include "../letter_mask.h"

#include <algorithm>
#include <string_view>
#include <vector>

// Arabic. Examples are written here in Latin letters. Short words are written
// onto the next one: "wa" and "fa" (and, so), "bi", "ka", "li" (with, like,
// for), "sa" (will, before a verb), the article "al" (after "li" written
// "ll"), in combinations ("wabil..."), and pronouns onto the end ("kitabuhum").
// No list holds them all, so a word that is such parts around a common word
// of the list is left as typed. Correcting only what follows the parts, with
// the parts kept, measured worse than correcting the word as a whole: the
// list has the common built words, and a split guessed wrong loses the typo.
namespace
{
    constexpr wchar_t kAlef = 0x0627, kBeh = 0x0628, kTehMarbuta = 0x0629, kTeh = 0x062A, kSeen = 0x0633,
        kFeh = 0x0641, kKaf = 0x0643, kLam = 0x0644, kMeem = 0x0645, kNoon = 0x0646, kHeh = 0x0647, kWaw = 0x0648,
        kAlefMaksura = 0x0649, kYeh = 0x064A, kHamza = 0x0621, kAlefHamza = 0x0623, kWawHamza = 0x0624,
        kYehHamza = 0x0626;

    // A stem the parts are put around has to be a word people write often,
    // or typos pass as built. Without the article more often than with it.
    constexpr int kMinStem = 150;
    constexpr int kMinArticleStem = 60;
    // Enough to doubt a correction that needs more than one slip.
    constexpr int kMinLooseStem = 30;
    constexpr size_t kMinStemLength = 3;
    constexpr float kKnownCount = 30.0f;

    constexpr std::wstring_view kYouEndings[] = {
        L"\x062A\x0645\x0627", // tuma
        L"\x062A\x0645",       // tum
        L"\x062A\x0646",       // tunna
    };

    // The pronouns written onto a word's end, the longer ones first.
    constexpr std::wstring_view kPronouns[] = {
        L"\x0647\x0645\x0627", // huma
        L"\x0643\x0645\x0627", // kuma
        L"\x0647\x0627",       // ha
        L"\x0647\x0645",       // hum
        L"\x0647\x0646",       // hunna
        L"\x0643\x0645",       // kum
        L"\x0643\x0646",       // kunna
        L"\x0646\x0627",       // na
        L"\x0646\x064A",       // ni
        L"\x0647",             // hu
        L"\x0643",             // ka
        L"\x064A",             // i
    };

    // What may stand in front of a word.
    struct Split
    {
        size_t length;
        bool article;
        bool future; // "sa": only a verb follows
    };

    std::vector<Split> SplitsOf(std::wstring_view word)
    {
        std::vector<Split> splits;
        auto at = [&](size_t i) { return i < word.size() ? word[i] : wchar_t(0); };
        for (size_t joined : { size_t(0), size_t(1) })
        {
            if (joined == 1 && at(0) != kWaw && at(0) != kFeh)
                continue;
            wchar_t c = at(joined);
            if (c == kAlef && at(joined + 1) == kLam)
                splits.push_back({ joined + 2, true, false });
            if ((c == kBeh || c == kKaf) && at(joined + 1) == kAlef && at(joined + 2) == kLam)
                splits.push_back({ joined + 3, true, false });
            if (c == kLam && at(joined + 1) == kLam)
                splits.push_back({ joined + 2, true, false });
            if (c == kBeh || c == kKaf || c == kLam)
                splits.push_back({ joined + 1, false, false });
            if (c == kSeen)
                splits.push_back({ joined + 1, false, true });
            if (joined == 1)
                splits.push_back({ 1, false, false });
        }
        return splits;
    }

    // Verbs that are to come start with the letter of their person.
    bool StartsImperfect(std::wstring_view verb)
    {
        return !verb.empty() && (verb[0] == kYeh || verb[0] == kTeh || verb[0] == kNoon || verb[0] == kAlefHamza);
    }

    class ArabicRules final : public LanguageRules
    {
    public:
        ArabicRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words)
            , _counts(std::move(counts))
        {
        }

        // Hamza, teh marbuta and alef maksura are typed as the plain letter.
        bool MarksAreLeftOut() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < kMinStemLength + 1)
                return {};
            if (IsKnownPronounForm(lowerWord))
                return { lowerWord.size(), false, true };
            if (HasTwin(lowerWord))
                return {};
            if (IsBuilt(lowerWord, kMinStem, kMinArticleStem))
                return { lowerWord.size(), false, true };
            return {};
        }

        bool CouldBeBuilt(const std::wstring &lowerWord) const override
        {
            return !HasTwin(lowerWord) && IsBuilt(lowerWord, kMinLooseStem, kMinLooseStem);
        }

        bool IsDerived(const std::wstring &lowerWord) const override { return IsBuilt(lowerWord, kMinStem, kMinArticleStem); }

        // A left-out hamza, heh for teh marbuta or yeh for alef maksura: the
        // commonest word of the list with the same letters wins outright, and
        // nothing has to be measured against the whole list.
        std::wstring WrittenFormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < 2 || _words.Contains(lowerWord) || IsKnownPronounForm(lowerWord))
                return {};
            return TwinOf(lowerWord).first;
        }

    private:
        bool Has(const std::wstring &word, int minFrequency) const { return _words.FrequencyOf(word) >= minFrequency; }

        // The commonest list word that is this one with its marks.
        std::pair<std::wstring, int> TwinOf(const std::wstring &word) const
        {
            std::pair<std::wstring, int> best{ L"", 0 };
            if (word.empty())
                return best;
            // The same letters without marks are the same letter mask: that
            // rules out nearly all of a bucket of thousands at once.
            const uint32_t letters = LetterMask(word);
            for (uint32_t index : _words.WordsBucket(Casing::Base(word[0]), word.size()))
            {
                if (_words.LettersAt(index) != letters)
                    continue;
                std::wstring_view other = _words.WordAt(index);
                if (other != word && _words.FrequencyAt(index) > best.second &&
                    std::equal(other.begin(), other.end(), word.begin(), word.end(),
                        [](wchar_t a, wchar_t b) { return Casing::Base(a) == Casing::Base(b); }))
                {
                    best = { std::wstring(other), _words.FrequencyAt(index) };
                }
            }
            return best;
        }

        bool HasTwin(const std::wstring &word) const { return TwinOf(word).second != 0; }

        // "his ..." that edited text writes, though the list has the same
        // letters as a word in teh marbuta.
        bool IsKnownPronounForm(const std::wstring &word) const
        {
            return word.size() > kMinStemLength && word.back() == kHeh && !_words.Contains(word) &&
                _counts->CountOf(word) >= kKnownCount && HasPronoun(word, kMinStem);
        }

        // Verb and noun endings the list has for some words and not others:
        // the plural "you" ("-tum", "-tunna", "-tuma") beside "-ta", and the
        // alef of an indefinite object.
        bool HasEnding(const std::wstring &word, int minStem) const
        {
            for (std::wstring_view ending : kYouEndings)
            {
                if (word.size() < ending.size() + kMinStemLength || !word.ends_with(ending))
                    continue;
                std::wstring stem = word.substr(0, word.size() - ending.size());
                if (Has(stem + kTeh, minStem))
                    return true;
            }
            return word.back() == kAlef && word.size() > kMinStemLength + 1 && Has(word.substr(0, word.size() - 1), minStem);
        }

        // Whether rest is a word of the list with a pronoun on it. The word
        // changes its last letter in front of one: teh marbuta becomes teh,
        // alef maksura alef or yeh, a final hamza gets a seat, and the alef
        // after the waw of a plural verb goes.
        bool HasPronoun(const std::wstring &rest, int minFrequency) const
        {
            for (std::wstring_view pronoun : kPronouns)
            {
                if (rest.size() < pronoun.size() + kMinStemLength || !rest.ends_with(pronoun))
                    continue;
                std::wstring stem = rest.substr(0, rest.size() - pronoun.size());
                wchar_t last = stem.back();
                std::wstring changed = stem;
                if (last == kTeh)
                    changed.back() = kTehMarbuta;
                else if (last == kAlef || last == kYeh)
                    changed.back() = kAlefMaksura;
                else if (last == kWawHamza || last == kYehHamza)
                    changed.back() = kHamza;
                else if (last == kWaw)
                    changed += kAlef;
                // A stem of the list that ends in a letter that changes is
                // not the form in front of a pronoun.
                if (last != kTehMarbuta && last != kAlefMaksura && Has(stem, minFrequency))
                    return true;
                if (changed != stem && Has(changed, minFrequency))
                    return true;
            }
            return false;
        }

        bool IsBuilt(const std::wstring &word, int minStem, int minArticleStem) const
        {
            for (const Split &split : SplitsOf(word))
            {
                if (word.size() < split.length + (split.article ? 2 : kMinStemLength))
                    continue;
                std::wstring rest = word.substr(split.length);
                if (split.article)
                {
                    if (Has(rest, minArticleStem) || Has(std::wstring{ kAlef, kLam } + rest, minArticleStem))
                        return true;
                }
                else if (!split.future || StartsImperfect(rest))
                {
                    if (Has(rest, minStem) || HasPronoun(rest, minStem))
                        return true;
                }
            }
            // "ha" for a word in teh marbuta is how that one is typed lazily:
            // the pronoun on the whole word is only taken where it isn't.
            if (word.back() == kHeh)
            {
                std::wstring marbuta = word;
                marbuta.back() = kTehMarbuta;
                if (_words.Contains(marbuta))
                    return false;
            }
            return HasPronoun(word, minStem) || HasEnding(word, minStem);
        }

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakeArabicRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<ArabicRules>(words, std::move(counts));
}
