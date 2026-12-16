#pragma once

#include <array>
#include <optional>
#include <string_view>

// The languages TapCorrect types in, in one place: the text service, the
// tray, the detector and the tests all go by this table. Adding a language
// means a row here, its rules (languages/), its word lists
// (resources/dictionaries/<code>_*.txt) and its test cases - no other
// list of languages to extend.
namespace Languages
{
    // The number is stored in the registry and in shared memory: never
    // renumber, only append.
    enum class Language : long
    {
        English = 0,
        German = 1,
        Spanish = 2,
    };
    constexpr int kCount = 3;
    constexpr unsigned Bit(Language language) { return 1u << static_cast<int>(language); }
    constexpr unsigned kAll = (1u << kCount) - 1;

    struct Info
    {
        Language language;
        // Word list file names (<code>.txt, <code>_names.txt, ...).
        const wchar_t *code;
        // Case files, measurements, diagnostics lines.
        const wchar_t *shortCode;
        // In the tray, whose own texts are English or German.
        const wchar_t *englishName;
        const wchar_t *germanName;
        // Windows' primary language id (PRIMARYLANGID) of the language.
        unsigned short windowsLanguage;
        // Ticked for everyone by default; otherwise only on a Windows in
        // that language.
        bool tickedByDefault;
        // Loaded when the text service starts; otherwise once it's ticked.
        bool loadedAtStart;
        // Text in this language borrows the other one's words ("nice",
        // "online"): common ones are left alone, not corrected.
        std::optional<Language> borrowsFrom;
    };

    constexpr std::array<Info, kCount> kTable = { {
        { Language::English, L"en_US", L"en", L"English", L"Englisch", 0x09, true, true, std::nullopt },
        { Language::German, L"de_DE", L"de", L"German", L"Deutsch", 0x07, true, true, Language::English },
        { Language::Spanish, L"es_ES", L"es", L"Spanish", L"Spanisch", 0x0A, false, false, Language::English },
    } };

    constexpr const Info &InfoOf(Language language) { return kTable[static_cast<int>(language)]; }

    // A stored number back to a language; anything unknown is English.
    constexpr Language FromValue(long value)
    {
        return value >= 0 && value < kCount ? static_cast<Language>(value) : Language::English;
    }

    inline std::optional<Language> FromCode(std::wstring_view code)
    {
        for (const Info &info : kTable)
        {
            if (code == info.code)
                return info.language;
        }
        return std::nullopt;
    }

    inline std::optional<Language> FromShortCode(std::wstring_view shortCode)
    {
        for (const Info &info : kTable)
        {
            if (shortCode == info.shortCode)
                return info.language;
        }
        return std::nullopt;
    }

    inline std::optional<Language> FromWindowsLanguage(unsigned short primaryLanguage)
    {
        for (const Info &info : kTable)
        {
            if (primaryLanguage == info.windowsLanguage)
                return info.language;
        }
        return std::nullopt;
    }

    // The languages ticked for everyone (what a tray from before the choice
    // stands for).
    inline unsigned TickedForEveryone()
    {
        unsigned ticked = 0;
        for (const Info &info : kTable)
        {
            if (info.tickedByDefault)
                ticked |= Bit(info.language);
        }
        return ticked;
    }

    // The languages ticked before the user chose any: those ticked for
    // everyone, and the Windows language.
    inline unsigned DefaultTicked(unsigned short windowsLanguage)
    {
        unsigned ticked = 0;
        for (const Info &info : kTable)
        {
            if (info.tickedByDefault || info.windowsLanguage == windowsLanguage)
                ticked |= Bit(info.language);
        }
        return ticked;
    }

    // The language selected before the user chose one: a language ticked
    // only on its own Windows starts selected there; everyone else starts
    // on English, as from the beginning.
    inline Language DefaultSelected(unsigned short windowsLanguage)
    {
        for (const Info &info : kTable)
        {
            if (!info.tickedByDefault && info.windowsLanguage == windowsLanguage)
                return info.language;
        }
        return Language::English;
    }

    // Menus and lists: the Windows language first, then English, then the
    // rest in table order.
    inline std::array<Language, kCount> InDisplayOrder(unsigned short windowsLanguage)
    {
        std::array<Language, kCount> order{};
        int n = 0;
        auto add = [&](Language language)
        {
            for (int i = 0; i < n; ++i)
            {
                if (order[i] == language)
                    return;
            }
            order[n++] = language;
        };
        if (auto own = FromWindowsLanguage(windowsLanguage))
            add(*own);
        add(Language::English);
        for (const Info &info : kTable)
            add(info.language);
        return order;
    }
}
