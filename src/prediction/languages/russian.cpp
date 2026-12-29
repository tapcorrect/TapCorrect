#include "russian.h"

#include <algorithm>
#include <string_view>

// Russian. The letter io (U+0451) is normally written as ie (U+0435), which
// the word list has for every io word, so neither spelling is changed. A
// reflexive verb and its plain verb are forms of each other (examples are
// transliterated: "spravlyaete", "spravlyaetes'"), so the one the list lacks
// is left as typed. Wider rules over case and verb endings were measured and
// left out: they took far too many typos at the end of a word for forms.
namespace
{
    constexpr wchar_t kIo = 0x0451;
    constexpr wchar_t kIe = 0x0435;
    // sya and s': the reflexive verb's ending.
    constexpr std::wstring_view kReflexive[] = { L"\x0441\x044F", L"\x0441\x044C" };
    constexpr size_t kMinStem = 3;
    // The listed form has to be one people write.
    constexpr int kMinFrequency = 30;

    class RussianRules final : public LanguageRules
    {
    public:
        explicit RussianRules(const Dictionary &words)
            : _words(words)
        {
        }

        WordForm FormOf(const std::wstring &lowerWord) const override
        {
            // An io typed where the list only has the ie spelling: the key
            // is far from everything, nobody hits it by accident.
            if (lowerWord.find(kIo) != std::wstring::npos)
            {
                std::wstring plain = lowerWord;
                std::replace(plain.begin(), plain.end(), kIo, kIe);
                if (_words.Contains(plain))
                    return { lowerWord.size(), false, true };
            }
            for (std::wstring_view ending : kReflexive)
            {
                if (lowerWord.size() >= ending.size() + kMinStem && lowerWord.ends_with(ending))
                {
                    size_t stem = lowerWord.size() - ending.size();
                    if (Has(lowerWord.substr(0, stem)))
                        return { stem };
                }
                else if (lowerWord.size() >= kMinStem + 1 && Has(lowerWord + std::wstring(ending)))
                {
                    return { lowerWord.size() };
                }
            }
            return {};
        }

    private:
        bool Has(const std::wstring &lowerWord) const { return _words.FrequencyOf(lowerWord) >= kMinFrequency; }

        const Dictionary &_words;
    };
}

std::unique_ptr<LanguageRules> MakeRussianRules(const Dictionary &words, std::shared_ptr<const WordCounts>)
{
    return std::make_unique<RussianRules>(words);
}
