#include "polish.h"

#include "../casing.h"

#include <algorithm>
#include <string_view>

// Polish. Verbs, nouns and adjectives take so many endings that no list holds
// them all, so a word (examples here are written without their marks)
// that is another form of one the list has is left as typed. Accents are
// shared with every language (casing.h, autocorrect.cpp): a word the list has
// with more marks ("zrobic") is no form, it is that word typed without them.
namespace
{
    // What may follow the stem of an infinitive: the infinitive's ending and
    // the endings of its forms, space separated.
    struct Conjugation
    {
        const wchar_t *infinitive;
        std::wstring_view endings;
    };
    // Letters by code point: 0x0105 a ogonek, 0x0107 c acute, 0x0119 e
    // ogonek, 0x0142 l stroke, 0x0144 n acute, 0x015B s acute.
    constexpr Conjugation kConjugations[] = { { L"a\x0107", L"am asz a amy acie aj\x0105 aj ajcie ajmy aj\x0105" L"c aj\x0105" L"cy aj\x0105" L"ca aj\x0105" L"ce aj\x0105" L"cego aj\x0105" L"cej aj\x0105" L"cemu aj\x0105" L"cym aj\x0105" L"cymi aj\x0105" L"cych a\x0142 a\x0142" L"a a\x0142o ali a\x0142y a\x0142" L"em a\x0142" L"am a\x0142" L"e\x015B a\x0142" L"a\x015B ali\x015Bmy a\x0142y\x015Bmy ali\x015B" L"cie a\x0142y\x015B" L"cie a\x0142" L"by a\x0142" L"aby a\x0142oby aliby a\x0142yby a\x0142" L"bym a\x0142" L"abym a\x0142" L"by\x015B a\x0142" L"aby\x015B aliby\x015Bmy a\x0142yby\x015Bmy aliby\x015B" L"cie a\x0142yby\x015B" L"cie awszy a\x0142szy any ana ane ani anego anej anemu anym anymi anych anie ania aniu aniem a\x0144 aty ata ate atego atej atym atymi atych" }, { L"owa\x0107", L"uj\x0119 ujesz uje ujemy ujecie uj\x0105 uj ujcie ujmy uj\x0105" L"c uj\x0105" L"cy uj\x0105" L"ca uj\x0105" L"ce uj\x0105" L"cego uj\x0105" L"cej uj\x0105" L"cemu uj\x0105" L"cym uj\x0105" L"cymi uj\x0105" L"cych owa\x0142 owa\x0142" L"a owa\x0142o owali owa\x0142y owa\x0142" L"em owa\x0142" L"am owa\x0142" L"e\x015B owa\x0142" L"a\x015B owali\x015Bmy owa\x0142y\x015Bmy owali\x015B" L"cie owa\x0142y\x015B" L"cie owa\x0142" L"by owa\x0142" L"aby owa\x0142oby owaliby owa\x0142yby owa\x0142" L"bym owa\x0142" L"abym owa\x0142" L"by\x015B owa\x0142" L"aby\x015B owaliby\x015Bmy owa\x0142yby\x015Bmy owaliby\x015B" L"cie owa\x0142yby\x015B" L"cie owawszy owa\x0142szy owany owana owane owani owanego owanej owanemu owanym owanymi owanych owanie owania owaniu owaniem owa\x0144 owaty owata owate owatego owatej owatym owatymi owatych" }, { L"i\x0107", L"i\x0119 isz i imy icie i\x0105 ij ijcie ijmy i\x0105" L"c i\x0105" L"cy i\x0105" L"ca i\x0105" L"ce i\x0105" L"cego i\x0105" L"cej i\x0105" L"cemu i\x0105" L"cym i\x0105" L"cymi i\x0105" L"cych i\x0142 i\x0142" L"a i\x0142o ili i\x0142y i\x0142" L"em i\x0142" L"am i\x0142" L"e\x015B i\x0142" L"a\x015B ili\x015Bmy i\x0142y\x015Bmy ili\x015B" L"cie i\x0142y\x015B" L"cie i\x0142" L"by i\x0142" L"aby i\x0142oby iliby i\x0142yby i\x0142" L"bym i\x0142" L"abym i\x0142" L"by\x015B i\x0142" L"aby\x015B iliby\x015Bmy i\x0142yby\x015Bmy iliby\x015B" L"cie i\x0142yby\x015B" L"cie iwszy i\x0142szy iony iona ione ioni ionego ionej ionemu ionym ionymi ionych ionie ionia ioniu ioniem io\x0144 ioty iota iote iotego iotej iotym iotymi iotych eny ena ene eni enego enej enemu enym enymi enych enie enia eniu eniem e\x0144 ety eta ete etego etej etym etymi etych onych eni enia eniu eniem e\x0144" }, { L"y\x0107", L"\x0119 ysz y ymy ycie \x0105 yj yjcie yjmy \x0105" L"c \x0105" L"cy \x0105" L"ca \x0105" L"ce \x0105" L"cego \x0105" L"cej \x0105" L"cemu \x0105" L"cym \x0105" L"cymi \x0105" L"cych y\x0142 y\x0142" L"a y\x0142o yli y\x0142y y\x0142" L"em y\x0142" L"am y\x0142" L"e\x015B y\x0142" L"a\x015B yli\x015Bmy y\x0142y\x015Bmy yli\x015B" L"cie y\x0142y\x015B" L"cie y\x0142" L"by y\x0142" L"aby y\x0142oby yliby y\x0142yby y\x0142" L"bym y\x0142" L"abym y\x0142" L"by\x015B y\x0142" L"aby\x015B yliby\x015Bmy y\x0142yby\x015Bmy yliby\x015B" L"cie y\x0142yby\x015B" L"cie ywszy y\x0142szy ony ona one oni onego onej onemu onym onymi onych onie onia oniu oniem o\x0144 oty ota ote otego otej otym otymi otych yny yna yne yni ynego ynej ynemu ynym ynymi ynych ynie ynia yniu yniem y\x0144 yty yta yte ytego ytej ytym ytymi ytych" }, { L"e\x0107", L"a\x0142 a\x0142" L"a a\x0142o ali a\x0142y a\x0142" L"em a\x0142" L"am a\x0142" L"e\x015B a\x0142" L"a\x015B ali\x015Bmy a\x0142y\x015Bmy ali\x015B" L"cie a\x0142y\x015B" L"cie a\x0142" L"by a\x0142" L"aby a\x0142oby aliby a\x0142yby a\x0142" L"bym a\x0142" L"abym a\x0142" L"by\x015B a\x0142" L"aby\x015B aliby\x015Bmy a\x0142yby\x015Bmy aliby\x015B" L"cie a\x0142yby\x015B" L"cie awszy a\x0142szy eli eli\x015Bmy eli\x015B" L"cie eliby eliby\x015Bmy eny ena ene eni enego enej enemu enym enymi enych enie enia eniu eniem e\x0144 ety eta ete etego etej etym etymi etych i\x0119 isz i imy icie i\x0105 ij ijcie ijmy i\x0105" L"c i\x0105" L"cy i\x0105" L"ca i\x0105" L"ce i\x0105" L"cego i\x0105" L"cej i\x0105" L"cemu i\x0105" L"cym i\x0105" L"cymi i\x0105" L"cych \x0119 ysz y ymy ycie \x0105 yj yjcie yjmy \x0105" L"c \x0105" L"cy \x0105" L"ca \x0105" L"ce \x0105" L"cego \x0105" L"cej \x0105" L"cemu \x0105" L"cym \x0105" L"cymi \x0105" L"cych em esz e emy ecie ej\x0105 ej ejcie ejmy" }, { L"n\x0105\x0107", L"n\x0119 niesz nie niemy niecie n\x0105 nij nijcie nijmy n\x0105\x0142 n\x0119\x0142" L"a n\x0119\x0142o n\x0119li n\x0119\x0142y n\x0105\x0142" L"em n\x0119\x0142" L"am n\x0105\x0142" L"e\x015B n\x0119\x0142" L"a\x015B n\x0119li\x015Bmy n\x0119\x0142y\x015Bmy n\x0119li\x015B" L"cie n\x0119\x0142y\x015B" L"cie n\x0105\x0142" L"by n\x0119\x0142" L"aby n\x0119liby ni\x0119ty ni\x0119ta ni\x0119te ni\x0119tego ni\x0119" L"ciu ni\x0119" L"cie \x0142 \x0142" L"a \x0142o li \x0142y \x0142" L"em \x0142" L"am \x0142" L"e\x015B \x0142" L"a\x015B li\x015Bmy \x0142y\x015Bmy li\x015B" L"cie \x0142y\x015B" L"cie \x0142" L"by \x0142" L"aby \x0142oby liby \x0142yby \x0142" L"bym \x0142" L"abym \x0142" L"by\x015B \x0142" L"aby\x015B liby\x015Bmy \x0142yby\x015Bmy liby\x015B" L"cie \x0142yby\x015B" L"cie wszy \x0142szy" }, { L"iwa\x0107", L"uj\x0119 ujesz uje ujemy ujecie uj\x0105 uj ujcie ujmy uj\x0105" L"c uj\x0105" L"cy uj\x0105" L"ca uj\x0105" L"ce uj\x0105" L"cego uj\x0105" L"cej uj\x0105" L"cemu uj\x0105" L"cym uj\x0105" L"cymi uj\x0105" L"cych iwa\x0142 iwa\x0142" L"a iwa\x0142o iwali iwa\x0142y iwa\x0142" L"em iwa\x0142" L"am iwa\x0142" L"e\x015B iwa\x0142" L"a\x015B iwali\x015Bmy iwa\x0142y\x015Bmy iwali\x015B" L"cie iwa\x0142y\x015B" L"cie iwa\x0142" L"by iwa\x0142" L"aby iwa\x0142oby iwaliby iwa\x0142yby iwa\x0142" L"bym iwa\x0142" L"abym iwa\x0142" L"by\x015B iwa\x0142" L"aby\x015B iwaliby\x015Bmy iwa\x0142yby\x015Bmy iwaliby\x015B" L"cie iwa\x0142yby\x015B" L"cie iwawszy iwa\x0142szy" }, { L"ywa\x0107", L"uj\x0119 ujesz uje ujemy ujecie uj\x0105 uj ujcie ujmy uj\x0105" L"c uj\x0105" L"cy uj\x0105" L"ca uj\x0105" L"ce uj\x0105" L"cego uj\x0105" L"cej uj\x0105" L"cemu uj\x0105" L"cym uj\x0105" L"cymi uj\x0105" L"cych ywa\x0142 ywa\x0142" L"a ywa\x0142o ywali ywa\x0142y ywa\x0142" L"em ywa\x0142" L"am ywa\x0142" L"e\x015B ywa\x0142" L"a\x015B ywali\x015Bmy ywa\x0142y\x015Bmy ywali\x015B" L"cie ywa\x0142y\x015B" L"cie ywa\x0142" L"by ywa\x0142" L"aby ywa\x0142oby ywaliby ywa\x0142yby ywa\x0142" L"bym ywa\x0142" L"abym ywa\x0142" L"by\x015B ywa\x0142" L"aby\x015B ywaliby\x015Bmy ywa\x0142yby\x015Bmy ywaliby\x015B" L"cie ywa\x0142yby\x015B" L"cie ywawszy ywa\x0142szy" }, { L"\x0142", L"\x0142 \x0142" L"a \x0142o li \x0142y \x0142" L"em \x0142" L"am \x0142" L"e\x015B \x0142" L"a\x015B li\x015Bmy \x0142y\x015Bmy li\x015B" L"cie \x0142y\x015B" L"cie \x0142" L"by \x0142" L"aby \x0142oby liby \x0142yby \x0142" L"bym \x0142" L"abym \x0142" L"by\x015B \x0142" L"aby\x015B liby\x015Bmy \x0142yby\x015Bmy liby\x015B" L"cie \x0142yby\x015B" L"cie wszy \x0142szy \x0107" }, { L"\x0142" L"a", L"\x0142 \x0142" L"a \x0142o li \x0142y \x0142" L"em \x0142" L"am \x0142" L"e\x015B \x0142" L"a\x015B li\x015Bmy \x0142y\x015Bmy li\x015B" L"cie \x0142y\x015B" L"cie \x0142" L"by \x0142" L"aby \x0142oby liby \x0142yby \x0142" L"bym \x0142" L"abym \x0142" L"by\x015B \x0142" L"aby\x015B liby\x015Bmy \x0142yby\x015Bmy liby\x015B" L"cie \x0142yby\x015B" L"cie wszy \x0142szy \x0107" }, { L"li", L"\x0142 \x0142" L"a \x0142o li \x0142y \x0142" L"em \x0142" L"am \x0142" L"e\x015B \x0142" L"a\x015B li\x015Bmy \x0142y\x015Bmy li\x015B" L"cie \x0142y\x015B" L"cie \x0142" L"by \x0142" L"aby \x0142oby liby \x0142yby \x0142" L"bym \x0142" L"abym \x0142" L"by\x015B \x0142" L"aby\x015B liby\x015Bmy \x0142yby\x015Bmy liby\x015B" L"cie \x0142yby\x015B" L"cie wszy \x0142szy \x0107" }, { L"anie", L"am asz a amy acie aj\x0105 aj ajcie ajmy aj\x0105" L"c aj\x0105" L"cy aj\x0105" L"ca aj\x0105" L"ce aj\x0105" L"cego aj\x0105" L"cej aj\x0105" L"cemu aj\x0105" L"cym aj\x0105" L"cymi aj\x0105" L"cych a\x0142 a\x0142" L"a a\x0142o ali a\x0142y a\x0142" L"em a\x0142" L"am a\x0142" L"e\x015B a\x0142" L"a\x015B ali\x015Bmy a\x0142y\x015Bmy ali\x015B" L"cie a\x0142y\x015B" L"cie a\x0142" L"by a\x0142" L"aby a\x0142oby aliby a\x0142yby a\x0142" L"bym a\x0142" L"abym a\x0142" L"by\x015B a\x0142" L"aby\x015B aliby\x015Bmy a\x0142yby\x015Bmy aliby\x015B" L"cie a\x0142yby\x015B" L"cie awszy a\x0142szy" } };
    // Case endings of nouns and adjectives.
    constexpr std::wstring_view kCaseEndings = L"a u \x0119 \x0105 y i e o ie om ami ach em \x00F3w owi iem i\x0119 i\x0105 ii ji j\x0119 j\x0105 ego emu ym ymi ych im imi ich ej owie mi ce cy ze rze cie dzie nie le";
    // What hangs on a word that is whole without it: "zrobilby",
    // "zebysmy".
    constexpr std::wstring_view kParticles = L"by bym by\x015B by\x015Bmy by\x015B" L"cie \x015Bmy \x015B" L"cie \x0142" L"by";
    // Verb prefixes, and "nie" (not) and "naj" (most) before adjectives.
    constexpr std::wstring_view kPrefixes = L"za po prze przy wy z ze s u na do od ode roz w we ob pod nad nie naj wsp\x00F3\x0142 przed";

    // a e i o u y and a and e with ogonek, o with acute.
    constexpr std::wstring_view kVowels = L"aeiouy\x0105\x0119\x00F3";
    constexpr size_t kMinStem = 3;
    // A case ending on a short stem would take in most typos.
    constexpr size_t kMinNounStem = 4;
    constexpr size_t kMinBase = 4;
    constexpr size_t kMinGenitive = 6;
    // Past endings are long enough to leave a stem of two ("biles").
    constexpr size_t kMinPastStem = 2;
    // The form the word is derived from has to be one people write.
    constexpr int kMinFrequency = 5;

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

    class PolishRules final : public LanguageRules
    {
    public:
        explicit PolishRules(const Dictionary &words)
            : _words(words)
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            if (lowerWord.size() < kMinStem + 1 || HasMarkedTwin(lowerWord))
                return {};
            // A mark typed where the list's word has none (a final a with
            // ogonek): nobody adds one by accident.
            if (HasPlainerTwin(lowerWord))
                return { lowerWord.size(), false, true };
            if (lowerWord.size() < kMinStem + 2)
                return {};
            // The bare stem: an imperative ("dokup") or the genitive plural
            // ("prefektur").
            if (lowerWord.size() >= kMinBase && (Has(lowerWord + L"i\x0107") || Has(lowerWord + L"y\x0107")))
                return { lowerWord.size() };
            if (lowerWord.size() >= kMinGenitive && (Has(lowerWord + L'a') || Has(lowerWord + L'o')))
                return { lowerWord.size() };
            if (size_t stem = VerbStem(lowerWord))
                return { stem };
            if (size_t stem = NounStem(lowerWord))
                return { stem };
            // "zebysmy", "zrobilby".
            size_t stem = 0;
            AnyOf(kParticles, [&](std::wstring_view particle)
            {
                if (lowerWord.size() >= particle.size() + kMinStem && lowerWord.ends_with(particle) &&
                    Has(lowerWord.substr(0, lowerWord.size() - particle.size())))
                {
                    stem = lowerWord.size() - particle.size();
                }
                return stem != 0;
            });
            return { stem };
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
                return Has(rest) || VerbStem(rest) != 0 || NounStem(rest) != 0;
            });
        }

    private:
        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        // A list word with the same letters, all of the typed marks and more:
        // the word was typed without them.
        bool HasMarkedTwin(const std::wstring &lowerWord) const { return HasTwin(lowerWord, true); }
        // ... or with fewer marks and no other.
        bool HasPlainerTwin(const std::wstring &lowerWord) const { return HasTwin(lowerWord, false); }

        bool HasTwin(const std::wstring &lowerWord, bool more) const
        {
            for (uint32_t index : _words.WordsBucket(lowerWord[0], lowerWord.size()))
            {
                std::wstring_view other = _words.WordAt(index);
                if (other == lowerWord)
                    continue;
                // A final a against a with ogonek is grammar as often as a
                // missing mark ("senna" with a or a with ogonek): the stem rules
                // decide about such a word.
                if (more && lowerWord.back() == L'a' && other.back() == 0x0105 &&
                    other.substr(0, other.size() - 1) == std::wstring_view(lowerWord).substr(0, lowerWord.size() - 1))
                {
                    continue;
                }
                size_t i = 0;
                // Position by position: the same letter, or the one with the
                // marks against the plain one.
                while (i < other.size())
                {
                    wchar_t marked = more ? other[i] : lowerWord[i];
                    wchar_t plain = more ? lowerWord[i] : other[i];
                    if (marked != plain && Casing::Base(marked) != plain)
                        break;
                    ++i;
                }
                if (i == other.size())
                    return true;
            }
            return false;
        }

        // The stem's length if the word is a form of a verb the list has in
        // the infinitive or the past tense, else 0.
        size_t VerbStem(const std::wstring &word) const
        {
            size_t stemLength = 0;
            for (const Conjugation &conjugation : kConjugations)
            {
                AnyOf(conjugation.endings, [&](std::wstring_view ending)
                {
                    size_t minStem = ending.size() >= 3 ? kMinPastStem : kMinStem;
                    if (word.size() < ending.size() + minStem || !word.ends_with(ending))
                        return false;
                    std::wstring stem = word.substr(0, word.size() - ending.size());
                    if (Has(stem + conjugation.infinitive))
                        stemLength = stem.size();
                    return stemLength != 0;
                });
                if (stemLength != 0)
                    break;
            }
            return stemLength;
        }

        // The same for a noun or adjective: the word is a stem of the list
        // with another case ending.
        size_t NounStem(const std::wstring &word) const
        {
            size_t stemLength = 0;
            AnyOf(kCaseEndings, [&](std::wstring_view ending)
            {
                if (word.size() < ending.size() + kMinNounStem || !word.ends_with(ending))
                    return false;
                std::wstring stem = word.substr(0, word.size() - ending.size());
                // Two vowels in a row hardly end a stem and its ending: a
                // letter typed once too often ("tylkoo") is that.
                if (kVowels.find(ending[0]) != std::wstring_view::npos && stem.back() != L'i' &&
                    kVowels.find(stem.back()) != std::wstring_view::npos)
                {
                    return false;
                }
                if (Has(stem) || AnyOf(kCaseEndings, [&](std::wstring_view other)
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

std::unique_ptr<LanguageRules> MakePolishRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<PolishRules>(words);
}
