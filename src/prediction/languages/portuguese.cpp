#include "portuguese.h"

// Portuguese, for Portugal and Brazil alike: one word list with the
// spellings of both, so neither is corrected into the other. Accents and
// the c with cedilla left out cost little in autocorrect (casing.h,
// autocorrect.cpp), which is shared with every language. Rules only
// Portuguese has go here.
namespace
{
    // The endings of the regular verbs on -ar, -er and -ir that are long or
    // particular enough to tell. Verbs have far more forms than any list
    // from subtitles holds ("reduzas", "enviaram", "cantardes").
    constexpr const wchar_t *kArEndings[] = {
        L"avas", L"ava", L"avam", L"\x00E1vamos", L"\x00E1veis", L"aste", L"astes", L"aram", L"ar\x00E1",
        L"ar\x00E1s", L"ar\x00E3o", L"arei", L"aremos", L"areis", L"aria", L"arias", L"ariam",
        L"ar\x00ED" L"amos", L"arem", L"ares", L"armos", L"ardes", L"asse", L"asses", L"assem",
        L"\x00E1ssemos", L"\x00E1sseis", L"ando", L"as", L"es", L"eis", L"ais" };
    constexpr const wchar_t *kErEndings[] = {
        L"este", L"estes", L"eram", L"er\x00E1", L"er\x00E1s", L"er\x00E3o", L"erei", L"eremos", L"ereis",
        L"eria", L"erias", L"eriam", L"er\x00ED" L"amos", L"erem", L"eres", L"ermos", L"erdes", L"esse",
        L"esses", L"essem", L"\x00EAssemos", L"\x00EAsseis", L"endo", L"ia", L"ias", L"iam",
        L"\x00ED" L"amos", L"\x00ED" L"eis", L"as", L"es", L"eis", L"ais" };
    constexpr const wchar_t *kIrEndings[] = {
        L"imos", L"iste", L"istes", L"iram", L"ir\x00E1", L"ir\x00E1s", L"ir\x00E3o", L"irei", L"iremos",
        L"ireis", L"iria", L"irias", L"iriam", L"ir\x00ED" L"amos", L"irem", L"ires", L"irmos", L"irdes",
        L"isse", L"isses", L"issem", L"\x00EDssemos", L"\x00EDsseis", L"indo", L"ia", L"ias", L"iam",
        L"\x00ED" L"amos", L"\x00ED" L"eis", L"as", L"es", L"ais", L"is" };

    // The least a word needs before an ending, and how common the infinitive
    // has to be.
    constexpr size_t kMinStem = 3;
    constexpr int kMinInfinitiveFrequency = 20;

    class PortugueseRules final : public LanguageRules
    {
    public:
        PortugueseRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
            : _words(words), _counts(std::move(counts))
        {
        }

        bool MarksAreLeftOut() const override { return true; }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            WordForm form;
            if (WritesSilentLetterOut(lowerWord))
                return { lowerWord.size(), false, true };
            auto look = [&](const auto &endings, const wchar_t *infinitive)
            {
                for (std::wstring_view ending : endings)
                {
                    if (lowerWord.size() < kMinStem + ending.size() || !lowerWord.ends_with(ending))
                        continue;
                    size_t stem = lowerWord.size() - ending.size();
                    if (stem > form.stem &&
                        _words.FrequencyOf(lowerWord.substr(0, stem) + infinitive) >= kMinInfinitiveFrequency)
                    {
                        form.stem = stem;
                    }
                }
            };
            look(kArEndings, L"ar");
            look(kErEndings, L"er");
            look(kIrEndings, L"ir");
            return form;
        }

        // "-cao" is "-\u00e7\u00e3o", "-coes" is "-\u00e7\u00f5es": the commonest ending there
        // is, typed without its two accents. As two changes it would lose to
        // any word one letter away ("acao": "acaso", "opcao": "opaco").
        std::wstring WrittenFormOf(const std::wstring &lowerWord) const override
        {
            if (_words.Contains(lowerWord))
                return {};
            static const std::pair<const wchar_t *, const wchar_t *> kEndings[] = {
                { L"cao", L"\x00E7\x00E3o" }, { L"\x00E7" L"ao", L"\x00E7\x00E3o" }, { L"c\x00E3o", L"\x00E7\x00E3o" },
                { L"coes", L"\x00E7\x00F5" L"es" }, { L"\x00E7oes", L"\x00E7\x00F5" L"es" }, { L"c\x00F5" L"es", L"\x00E7\x00F5" L"es" },
            };
            for (const auto &[typed, written] : kEndings)
            {
                std::wstring_view ending = typed;
                if (lowerWord.size() <= ending.size() || !lowerWord.ends_with(ending))
                    continue;
                std::wstring word = lowerWord.substr(0, lowerWord.size() - ending.size()) + written;
                if (_words.Contains(word))
                    return word;
            }
            return {};
        }

    private:
        // Portugal stopped writing the silent c and p ("espetral",
        // "dececionado"), later than most of its film subtitles: a word the
        // list has with one of them in front of t, c or c with cedilla is that
        // spelling, and stays.
        bool WritesSilentLetterOut(const std::wstring &lowerWord) const
        {
            for (size_t at = 1; at < lowerWord.size(); ++at)
            {
                if (lowerWord[at] != L't' && lowerWord[at] != L'c' && lowerWord[at] != 0x00E7)
                    continue;
                for (wchar_t silent : { L'c', L'p' })
                {
                    if (_words.Contains(lowerWord.substr(0, at) + silent + lowerWord.substr(at)))
                        return true;
                }
            }
            return false;
        }

        const Dictionary &_words;
        std::shared_ptr<const WordCounts> _counts;
    };
}

std::unique_ptr<LanguageRules> MakePortugueseRules(const Dictionary &words, std::shared_ptr<const WordCounts> counts)
{
    return std::make_unique<PortugueseRules>(words, std::move(counts));
}
