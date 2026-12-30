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
        Italian = 3,
        Portuguese = 4,
        Dutch = 5,
        French = 6,
        Polish = 7,
        Swedish = 8,
        Ukrainian = 9,
        Russian = 10,
        Indonesian = 11,
        Turkish = 12,
        Czech = 13,
        Greek = 14,
        Norwegian = 15,
        Danish = 16,
        Romanian = 17,
        Arabic = 18,
        Hebrew = 19,
    };
    constexpr int kCount = 20;
    constexpr unsigned Bit(Language language) { return 1u << static_cast<int>(language); }
    constexpr unsigned kAll = (1u << kCount) - 1;

    // The alphabet a language is written in. Other: every script no
    // language in the table uses yet (a new one gets its own value and its
    // letters in ScriptOf).
    enum class Script
    {
        Latin,
        Cyrillic,
        Greek,
        Hebrew,
        Arabic,
        Other,
    };

    // Which spelling is offered where the two sides of a language differ
    // (Info::hasSpellings; SuggestionEngine::SetSpelling). The numbers are
    // stored like those of the languages.
    enum class Spelling : long
    {
        Both = 0,
        American = 1,
        British = 2,
    };
    constexpr Spelling SpellingFromValue(long value)
    {
        return value == 1 ? Spelling::American : value == 2 ? Spelling::British : Spelling::Both;
    }
    // Before anything is picked: by the system's region (its two-letter
    // code). Where English is no everyday language, or both spellings are
    // in use (Canada), both.
    inline Spelling DefaultSpelling(std::wstring_view region)
    {
        if (region == L"US")
            return Spelling::American;
        for (std::wstring_view british : { L"GB", L"IE", L"IN", L"AU", L"NZ", L"ZA" })
        {
            if (region == british)
                return Spelling::British;
        }
        return Spelling::Both;
    }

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
        // As its own speakers call it, for the search in the settings.
        const wchar_t *nativeName;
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
        // Has words spelt differently on two sides (<code>_spellings.txt,
        // SuggestionEngine::SetSpelling): American and British English.
        bool hasSpellings;
        // I is the capital of the i without a dot (Casing::DottedIScope).
        bool dottedI = false;
        // Small letters of its script that no word of it has, but another
        // language's do: one of them says the text isn't in this language.
        std::wstring_view foreignLetters = {};
    };

    constexpr std::array<Info, kCount> kTable = { {
        { Language::English, L"en_US", L"en", L"English", L"Englisch", L"English", 0x09, true, true, std::nullopt, Script::Latin, true },
        { Language::German, L"de_DE", L"de", L"German", L"Deutsch", L"Deutsch", 0x07, true, true, Language::English, Script::Latin, false },
        { Language::Spanish, L"es_ES", L"es", L"Spanish", L"Spanisch", L"Espa\x00F1ol", 0x0A, false, false, Language::English, Script::Latin, false },
        { Language::Italian, L"it_IT", L"it", L"Italian", L"Italienisch", L"Italiano", 0x10, false, false, Language::English, Script::Latin, false },
        { Language::Portuguese, L"pt_PT", L"pt", L"Portuguese", L"Portugiesisch", L"Portugu\x00EAs", 0x16, false, false, Language::English, Script::Latin, false },
        { Language::Dutch, L"nl_NL", L"nl", L"Dutch", L"Niederl\x00E4ndisch", L"Nederlands", 0x13, false, false, Language::English, Script::Latin, false },
        { Language::French, L"fr_FR", L"fr", L"French", L"Franz\x00F6sisch", L"Fran\x00E7" L"ais", 0x0C, false, false, Language::English, Script::Latin, false },
        { Language::Polish, L"pl_PL", L"pl", L"Polish", L"Polnisch", L"Polski", 0x15, false, false, Language::English, Script::Latin, false },
        { Language::Swedish, L"sv_SE", L"sv", L"Swedish", L"Schwedisch", L"Svenska", 0x1D, false, false, Language::English, Script::Latin, false },
        { Language::Ukrainian, L"uk_UA", L"uk", L"Ukrainian", L"Ukrainisch", L"\x0423\x043A\x0440\x0430\x0457\x043D\x0441\x044C\x043A\x0430", 0x22, false, false, std::nullopt, Script::Cyrillic, false, false,
            L"\x044B\x044D\x044A\x0451" }, // yeru, e, the hard sign, io
        { Language::Russian, L"ru_RU", L"ru", L"Russian", L"Russisch", L"\x0420\x0443\x0441\x0441\x043A\x0438\x0439", 0x19, false, false, std::nullopt, Script::Cyrillic, false, false,
            L"\x0456\x0457\x0454\x0491" }, // i, yi, ie, ghe with upturn
        { Language::Indonesian, L"id_ID", L"id", L"Indonesian", L"Indonesisch", L"Bahasa Indonesia", 0x21, false, false, Language::English, Script::Latin, false },
        { Language::Turkish, L"tr_TR", L"tr", L"Turkish", L"T\x00FCrkisch", L"T\x00FCrk\x00E7" L"e", 0x1F, false, false, Language::English, Script::Latin, false, true },
        { Language::Czech, L"cs_CZ", L"cs", L"Czech", L"Tschechisch", L"\x010C" L"e\x0161tina", 0x05, false, false, Language::English, Script::Latin, false },
        { Language::Greek, L"el_GR", L"el", L"Greek", L"Griechisch", L"\x0395\x03BB\x03BB\x03B7\x03BD\x03B9\x03BA\x03AC", 0x08, false, false, std::nullopt, Script::Greek, false },
        { Language::Norwegian, L"nb_NO", L"nb", L"Norwegian", L"Norwegisch", L"Norsk", 0x14, false, false, Language::English, Script::Latin, false },
        { Language::Danish, L"da_DK", L"da", L"Danish", L"D\x00E4nisch", L"Dansk", 0x06, false, false, Language::English, Script::Latin, false },
        { Language::Romanian, L"ro_RO", L"ro", L"Romanian", L"Rum\x00E4nisch", L"Rom\x00E2n\x0103", 0x18, false, false, Language::English, Script::Latin, false },
        { Language::Arabic, L"ar_SA", L"ar", L"Arabic", L"Arabisch", L"\x0627\x0644\x0639\x0631\x0628\x064A\x0629", 0x01, false, false, std::nullopt, Script::Arabic, false },
        { Language::Hebrew, L"he_IL", L"he", L"Hebrew", L"Hebr\x00E4isch", L"\x05E2\x05D1\x05E8\x05D9\x05EA", 0x0D, false, false, std::nullopt, Script::Hebrew, false },
    } };

    constexpr const Info &InfoOf(Language language) { return kTable[static_cast<int>(language)]; }

    // Whether other is a language whose words may turn up in text of info's
    // language because both are written (Bit each) - in the same alphabet,
    // and not the borrowed one, whose words are left alone anyway.
    constexpr bool IsWrittenBeside(const Info &info, const Info &other, unsigned written)
    {
        return (written & Bit(other.language)) != 0 && other.language != info.language && other.script == info.script &&
            info.borrowsFrom != other.language;
    }

    // The script of a letter (call it for letters only): the Latin blocks,
    // accented and extended letters included, Cyrillic, Greek, else Other.
    constexpr Script ScriptOf(wchar_t letter)
    {
        unsigned c = static_cast<unsigned>(letter);
        bool latin = c < 0x0250 || (c >= 0x1D00 && c < 0x1DC0) || (c >= 0x1E00 && c < 0x1F00) ||
            (c >= 0x2C60 && c < 0x2C80) || (c >= 0xA720 && c < 0xA800) || (c >= 0xAB30 && c < 0xAB70) ||
            (c >= 0xFB00 && c < 0xFB07) || (c >= 0xFF21 && c < 0xFF3B) || (c >= 0xFF41 && c < 0xFF5B);
        return latin ? Script::Latin : c >= 0x0400 && c < 0x0530 ? Script::Cyrillic
            : (c >= 0x0370 && c < 0x0400) || (c >= 0x1F00 && c < 0x2000) ? Script::Greek
            : (c >= 0x0590 && c < 0x0600) || (c >= 0xFB1D && c < 0xFB50) ? Script::Hebrew
            : (c >= 0x0600 && c < 0x0700) || (c >= 0x0750 && c < 0x0780) || (c >= 0xFB50 && c < 0xFE00) || (c >= 0xFE70 && c < 0xFEFF)
                ? Script::Arabic : Script::Other;
    }

    // Whether a word is written from right to left: its first letter says so
    // (the caller passes the word, which begins with one).
    constexpr bool IsRightToLeft(std::wstring_view word)
    {
        if (word.empty())
            return false;
        Script script = ScriptOf(word.front());
        return script == Script::Hebrew || script == Script::Arabic;
    }

    // Those of the languages (Bit each) written in the script of the word's
    // first letter; none if there is no letter.
    template <typename IsLetter> unsigned InScriptOf(std::wstring_view word, unsigned languages, IsLetter isLetter)
    {
        for (wchar_t c : word)
        {
            if (!isLetter(c))
                continue;
            unsigned in = 0;
            for (const Info &info : kTable)
                in |= info.script == ScriptOf(c) ? languages & Bit(info.language) : 0;
            return in;
        }
        return 0;
    }

    // Whether every letter of a word is in a script one of the languages
    // (Bit each) is written in. A word in another alphabet (Cyrillic,
    // Arabic, ...) is none of their business: no suggestion, no
    // learning. isLetter: the caller's letter test (CharClasses).
    template <typename IsLetter> bool WrittenIn(std::wstring_view word, unsigned languages, IsLetter isLetter)
    {
        for (wchar_t c : word)
        {
            // U+02BC, the letter apostrophe, belongs to no script.
            if (!isLetter(c) || c == 0x02BC)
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

    // The languages a new user writes in, as far as the system tells: its
    // display language and those of the keyboard layouts (primary language
    // ids); English if none of them is in the table.
    template <typename Ids>
    unsigned DetectedOn(unsigned short windowsLanguage, const Ids &keyboards)
    {
        unsigned ticked = 0;
        for (const Info &info : kTable)
        {
            bool found = info.windowsLanguage == windowsLanguage;
            for (unsigned short keyboard : keyboards)
                found = found || info.windowsLanguage == keyboard;
            if (found)
                ticked |= Bit(info.language);
        }
        return ticked != 0 ? ticked : Bit(Language::English);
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
