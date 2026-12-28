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

    // The alphabet a language is written in. Other: every script no
    // language in the table uses yet (a new one gets its own value and its
    // letters in ScriptOf).
    enum class Script
    {
        Latin,
        Other,
    };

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
        Script script;
    };

    constexpr std::array<Info, kCount> kTable = { {
        { Language::English, L"en_US", L"en", L"English", L"Englisch", 0x09, true, true, std::nullopt, Script::Latin },
        { Language::German, L"de_DE", L"de", L"German", L"Deutsch", 0x07, true, true, Language::English, Script::Latin },
        { Language::Spanish, L"es_ES", L"es", L"Spanish", L"Spanisch", 0x0A, false, false, Language::English, Script::Latin },
    } };

    constexpr const Info &InfoOf(Language language) { return kTable[static_cast<int>(language)]; }

    // The script of a letter (call it for letters only): the Latin blocks,
    // accented and extended letters included, else Other.
    constexpr Script ScriptOf(wchar_t letter)
    {
        unsigned c = static_cast<unsigned>(letter);
        bool latin = c < 0x0250 || (c >= 0x1D00 && c < 0x1DC0) || (c >= 0x1E00 && c < 0x1F00) ||
            (c >= 0x2C60 && c < 0x2C80) || (c >= 0xA720 && c < 0xA800) || (c >= 0xAB30 && c < 0xAB70) ||
            (c >= 0xFB00 && c < 0xFB07) || (c >= 0xFF21 && c < 0xFF3B) || (c >= 0xFF41 && c < 0xFF5B);
        return latin ? Script::Latin : Script::Other;
    }

    // Whether every letter of a word is in a script one of the languages
    // (Bit each) is written in. A word in another alphabet (Cyrillic,
    // Greek, Arabic, ...) is none of their business: no suggestion, no
    // learning. isLetter: the caller's letter test (CharClasses).
    template <typename IsLetter> bool WrittenIn(std::wstring_view word, unsigned languages, IsLetter isLetter)
    {
        for (wchar_t c : word)
        {
            if (!isLetter(c))
                continue;
            Script script = ScriptOf(c);
            bool used = false;
            for (const Info &info : kTable)
                used = used || ((languages & Bit(info.language)) != 0 && info.script == script);
            if (!used)
                return false;
        }
        return true;
    }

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

    // Hindi in Latin letters ("Hinglish") is no language of the table: it has
    // no fixed spelling to correct to. Its words are left as typed
    // (hi_Latn.txt, SuggestionEngine::SetKeptWords) where this is ticked, by
    // default on a system set to India (region: its two-letter code).
    inline bool KeepsHinglishByDefault(std::wstring_view region) { return region == L"IN"; }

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
