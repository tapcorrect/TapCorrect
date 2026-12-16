#pragma once

#include "../common/language_state.h"
#include "tray_text.h"

#include <array>
#include <vector>

// The languages (prediction/languages.h) as the tray shows them: named in
// the tray's own language, the one of this Windows first, and only those the
// user writes in where a choice is offered.
namespace TrayLanguages
{
    using Language = LanguageState::Language;

    inline const wchar_t *Name(Language language)
    {
        const Languages::Info &info = Languages::InfoOf(language);
        return TrayText::Pick(info.englishName, info.germanName);
    }

    inline std::array<Language, LanguageState::kLanguageCount> InOrder()
    {
        return Languages::InDisplayOrder(static_cast<unsigned short>(PRIMARYLANGID(GetUserDefaultUILanguage())));
    }

    // The languages the user writes in, in that order.
    inline std::vector<Language> Written()
    {
        unsigned written = LanguageState::LanguagesSetting();
        std::vector<Language> result;
        for (Language language : InOrder())
        {
            if ((written & LanguageState::Bit(language)) != 0)
                result.push_back(language);
        }
        return result;
    }

    // The language after current among those written, for the language
    // shortcut: round and round.
    inline Language Next(Language current)
    {
        std::vector<Language> written = Written();
        for (size_t i = 0; i < written.size(); ++i)
        {
            if (written[i] == current)
                return written[(i + 1) % written.size()];
        }
        return written.empty() ? current : written.front();
    }
}
