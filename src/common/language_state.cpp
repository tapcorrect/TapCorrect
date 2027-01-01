#include "language_state.h"
#include "app_exclusions.h"
#include "highlight_colors.h"
#include "process_security.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace
{
    constexpr wchar_t kSharedMemoryName[] = L"Local\\PredictiveInputLanguageState";
    constexpr wchar_t kRegistryKeyPath[] = L"Software\\PredictiveInput";
    constexpr wchar_t kRegistryValueName[] = L"Language";
    constexpr wchar_t kRegistryEnabledValueName[] = L"Enabled";
    constexpr wchar_t kRegistryShowPopupValueName[] = L"ShowPopup";
    constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr wchar_t kRunValueName[] = L"PredictiveInputTray";
    // 1: this user switched off the entry for all users.
    constexpr wchar_t kAutoStartOffValueName[] = L"AutoStartOff";

    // Shared-memory layout. Only the tray app ever creates this; kept open
    // for its whole lifetime so the mapping stays alive for TIP instances
    // to read from. Fields are only ever appended: a TIP built before a
    // field existed maps fewer bytes and keeps working. (The other way
    // round - a newer TIP while an older tray still runs - can't map the
    // larger size, so the feature stays off until the tray restarts.)
    struct SharedState
    {
        LONG language;
        LONG enabled;
        LONG showPopup;
        // Another number whenever the exclusion list changes
        // (app_exclusions.h), the tray starts or is switched on.
        LONG exclusionsVersion;
        // Highlight color: preset index (highlight_colors.h) and soft/strong.
        LONG highlightColor;
        LONG highlightStrong;
        // Bumped whenever the learned-words file changes (the tray watches
        // it - learned_words_file.h); the text service re-reads it then.
        LONG learnedWordsVersion;
        // The diagnostics switch (common/diagnostics.h).
        LONG diagnostics;
        // Always 0 now: text services of older versions named the bar's
        // keys in tiny letters under the words when this was 1.
        LONG keyHints;
        // 1: language detection off, the selected language always
        // (IsAutoDetectOn) - 0, a new section's value, is on.
        LONG autoDetectOff;
        // The bar's keys (Shortcuts::Pack; 0 is the default).
        LONG takeRightKey;
        LONG keepKey;
        // 1: shortcuts are written out (IsShortcutsOn) - off by default, and
        // under a tray built before the field.
        LONG expandShortcuts;
        // The languages the user writes in (LanguageState::Bit); 0, a tray
        // built before the field, means English and German.
        LONG languages;
        // 1: words of Hindi in Latin letters are left as typed
        // (IsHinglishOn).
        LONG hinglish;
        // Languages::Spelling (ReadSpelling).
        LONG spelling;
        // The bar's design (BarLook::Design).
        LONG barDesign;
        // 1: the small bar.
        LONG barIsCompact;
        // How much of its background is missing, in percent: 0, what a new
        // section starts with, is the solid bar.
        LONG barClear;
        // The colors of the user's own (0xRRGGBB): the highlight while
        // highlightColor says so, and the three of the own design
        // (barOwnHighlight -1: the accent color).
        LONG highlightOwnColor;
        LONG barOwnBackground;
        LONG barOwnText;
        LONG barOwnHighlight;
        // As barClear, for the words and the highlight.
        LONG barWordsClear;
        // The installed text service (TextServiceNumber).
        LONG textService;
        // 1: sentence starts stay as typed (IsSentenceStartsOn) - 0, a new
        // section's value, capitalizes them.
        LONG sentenceStartsOff;
        // 1: the bar's highlight keeps a margin instead of filling its segment.
        LONG barHighlightMargin;
        // The own design's frame (0xRRGGBB) plus one: 0, a new section's
        // value, makes it from the background and the text.
        LONG barOwnFrame;
    };

    HANDLE g_mappingHandle = nullptr;
    volatile SharedState *g_mappedState = nullptr;

    // The own highlight's number while it follows the accent color.
    constexpr long kFollowsAccent = -1;

    BarLook::Choice MakeChoice(long design, long highlight, long strong, long highlightColor, long background, long text,
        long ownHighlight, long ownFrame)
    {
        BarLook::Choice choice;
        choice.design = BarLook::ToDesign(design);
        choice.highlight = static_cast<int>(highlight);
        choice.strong = strong != 0;
        choice.highlightColor = BarLook::FromNumber(highlightColor);
        choice.ownBackground = BarLook::FromNumber(background);
        choice.ownText = BarLook::FromNumber(text);
        if (ownHighlight != kFollowsAccent)
            choice.ownHighlight = BarLook::FromNumber(ownHighlight);
        if (ownFrame > 0)
            choice.ownFrame = BarLook::FromNumber(ownFrame - 1);
        return choice;
    }

    long OwnFrameNumber(const BarLook::Choice &choice) { return choice.ownFrame ? BarLook::ToNumber(*choice.ownFrame) + 1 : 0; }

    long OwnHighlightNumber(const BarLook::Choice &choice)
    {
        return choice.ownHighlight ? BarLook::ToNumber(*choice.ownHighlight) : kFollowsAccent;
    }

    void PublishBarStyle(volatile SharedState *state, const LanguageState::BarStyle &style)
    {
        const BarLook::Choice &choice = style.colors;
        state->barIsCompact = style.compact ? 1 : 0;
        state->barHighlightMargin = style.highlightMargin ? 1 : 0;
        state->barClear = 100 - style.opacity.background;
        state->barWordsClear = 100 - style.opacity.words;
        state->highlightColor = choice.highlight;
        state->highlightStrong = choice.strong ? 1 : 0;
        state->highlightOwnColor = BarLook::ToNumber(choice.highlightColor);
        state->barOwnBackground = BarLook::ToNumber(choice.ownBackground);
        state->barOwnText = BarLook::ToNumber(choice.ownText);
        state->barOwnHighlight = OwnHighlightNumber(choice);
        state->barOwnFrame = OwnFrameNumber(choice);
        // Last: an app reading meanwhile has the own colors before the
        // design that needs them.
        state->barDesign = static_cast<LONG>(choice.design);
    }

    unsigned short WindowsLanguage()
    {
        return static_cast<unsigned short>(PRIMARYLANGID(GetUserDefaultUILanguage()));
    }

    LanguageState::Language FromValue(long value)
    {
        return Languages::FromValue(value);
    }

    LanguageState::Language ReadFromRegistry()
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, kRegistryValueName,
            RRF_RT_REG_DWORD, nullptr, &value, &size);
        // Nothing chosen yet (Languages::DefaultSelected).
        if (status != ERROR_SUCCESS)
            return Languages::DefaultSelected(WindowsLanguage());
        return FromValue(static_cast<long>(value));
    }

    // Only the languages there are, at least one.
    unsigned ValidLanguages(unsigned languages)
    {
        languages &= (1u << LanguageState::kLanguageCount) - 1;
        return languages != 0 ? languages : Languages::TickedForEveryone();
    }

    void WriteToRegistry(LanguageState::Language language)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKeyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        DWORD value = static_cast<DWORD>(language);
        RegSetValueExW(key, kRegistryValueName, 0, REG_DWORD,
            reinterpret_cast<const BYTE *>(&value), sizeof(value));
        RegCloseKey(key);
    }

    bool ReadEnabledFromRegistry()
    {
        DWORD value = 1; // default: enabled
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, kRegistryEnabledValueName,
            RRF_RT_REG_DWORD, nullptr, &value, &size);
        return value != 0;
    }

    void WriteEnabledToRegistry(bool enabled)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKeyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        DWORD value = enabled ? 1 : 0;
        RegSetValueExW(key, kRegistryEnabledValueName, 0, REG_DWORD,
            reinterpret_cast<const BYTE *>(&value), sizeof(value));
        RegCloseKey(key);
    }

    bool ReadShowPopupFromRegistry()
    {
        DWORD value = 1; // default: visible
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, kRegistryShowPopupValueName,
            RRF_RT_REG_DWORD, nullptr, &value, &size);
        return value != 0;
    }

    void WriteShowPopupToRegistry(bool visible)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKeyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        DWORD value = visible ? 1 : 0;
        RegSetValueExW(key, kRegistryShowPopupValueName, 0, REG_DWORD,
            reinterpret_cast<const BYTE *>(&value), sizeof(value));
        RegCloseKey(key);
    }

    DWORD ReadDwordFromRegistry(const wchar_t *name, DWORD fallback)
    {
        DWORD value = fallback;
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, name, RRF_RT_REG_DWORD, nullptr, &value, &size);
        return value;
    }

    void WriteDwordToRegistry(const wchar_t *name, DWORD value)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistryKeyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
        RegCloseKey(key);
    }

    bool HasRunEntry(HKEY root)
    {
        return RegGetValueW(root, kRunKeyPath, kRunValueName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }

    // Ensures g_mappingHandle/g_mappedState are open, creating the section
    // (initialized from the persisted registry values) on first call.
    // Tray-app-only - the TIP only ever opens the mapping read-only.
    void EnsureMappingOpenForWrite()
    {
        if (g_mappingHandle != nullptr)
            return;

        // Not one someone else created first (process_security.h).
        bool creating = false;
        g_mappingHandle = ProcessSecurity::CreateMapping(kSharedMemoryName, sizeof(SharedState), &creating);
        if (g_mappingHandle == nullptr)
            return;

        g_mappedState = static_cast<volatile SharedState *>(
            MapViewOfFile(g_mappingHandle, FILE_MAP_WRITE, 0, 0, sizeof(SharedState)));
        if (g_mappedState != nullptr && creating)
        {
            g_mappedState->language = static_cast<LONG>(ReadFromRegistry());
            g_mappedState->enabled = ReadEnabledFromRegistry() ? 1 : 0;
            g_mappedState->showPopup = ReadShowPopupFromRegistry() ? 1 : 0;
            // Not the number the tray before this one had.
            g_mappedState->exclusionsVersion = static_cast<LONG>(GetTickCount64() & 0x3FFFFFFF) + 1;
            g_mappedState->learnedWordsVersion = 1;
            g_mappedState->diagnostics = static_cast<LONG>(ReadDwordFromRegistry(L"Diagnostics", 0));
            g_mappedState->autoDetectOff = ReadDwordFromRegistry(L"AutoDetectLanguage", 1) == 0 ? 1 : 0;
            g_mappedState->sentenceStartsOff = LanguageState::IsSentenceStartsSetting() ? 0 : 1;
            g_mappedState->expandShortcuts = ReadDwordFromRegistry(L"ExpandShortcuts", 0) != 0 ? 1 : 0;
            g_mappedState->languages = static_cast<LONG>(LanguageState::LanguagesSetting());
            g_mappedState->hinglish = LanguageState::IsHinglishSetting() ? 1 : 0;
            g_mappedState->spelling = static_cast<LONG>(LanguageState::SpellingSetting());
            PublishBarStyle(g_mappedState, LanguageState::BarStyleSetting());
        }
    }

    // Whether this process is on the exclusion list. IsActive() runs on
    // every keystroke, so the list the tray app published is only read
    // when it has published a change since the last check (or on the first
    // one).
    bool IsCurrentProcessExcluded(LONG exclusionsVersion)
    {
        static std::atomic<LONG> s_checkedVersion{ -1 };
        static std::atomic<bool> s_excluded{ false };
        if (s_checkedVersion.load() != exclusionsVersion)
        {
            static const std::wstring s_exe = AppExclusions::CurrentExe();
            // The tray's own windows have nothing to type in, and a key the
            // text service claimed there reaches its key fields as
            // VK_PROCESSKEY instead of the key pressed.
            s_excluded = s_exe == L"predictiveinputtray.exe" || AppExclusions::IsPublishedExcluded(s_exe);
            s_checkedVersion = exclusionsVersion;
        }
        return s_excluded;
    }
}

namespace LanguageState
{
    Language Read()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return ReadFromRegistry(); // tray app not running yet

        Language result = Language::English;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = FromValue(static_cast<const SharedState *>(view)->language);
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    void Write(Language language)
    {
        WriteToRegistry(language);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->language = static_cast<LONG>(language);
    }

    bool IsActive()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return false; // tray app not running - no fallback, deliberately

        bool enabled = false;
        LONG exclusionsVersion = 0;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            const SharedState *state = static_cast<const SharedState *>(view);
            enabled = state->enabled != 0;
            exclusionsVersion = state->exclusionsVersion;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return enabled && !IsCurrentProcessExcluded(exclusionsVersion);
    }

    long LearnedWordsVersion()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return 0;
        LONG version = 0;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            version = static_cast<const SharedState *>(view)->learnedWordsVersion;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return version;
    }

    void PublishLearnedWordsChanged()
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            InterlockedIncrement(&g_mappedState->learnedWordsVersion);
    }

    long ExclusionsVersion()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return 0;
        LONG version = 0;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            version = static_cast<const SharedState *>(view)->exclusionsVersion;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return version;
    }

    void PublishExclusionsChanged()
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            InterlockedIncrement(&g_mappedState->exclusionsVersion);
    }

    bool IsEnabledSetting()
    {
        return ReadEnabledFromRegistry();
    }

    void WriteEnabled(bool enabled)
    {
        WriteEnabledToRegistry(enabled);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->enabled = enabled ? 1 : 0;
        if (enabled)
            PublishExclusionsChanged();
    }

    bool IsPopupVisible()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return ReadShowPopupFromRegistry(); // tray app not running yet

        bool result = true;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = static_cast<const SharedState *>(view)->showPopup != 0;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    bool IsShowPopupSetting()
    {
        return ReadShowPopupFromRegistry();
    }

    void WriteShowPopup(bool visible)
    {
        WriteShowPopupToRegistry(visible);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->showPopup = visible ? 1 : 0;
    }

    bool IsAutoDetectOn()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return IsAutoDetectSetting();
        bool result = true;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = static_cast<const SharedState *>(view)->autoDetectOff != 1;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    bool IsSentenceStartsOn()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return true;
        bool result = true;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = static_cast<const SharedState *>(view)->sentenceStartsOff != 1;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    bool IsShortcutsOn()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return false;
        bool result = false;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = static_cast<const SharedState *>(view)->expandShortcuts == 1;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    bool IsShortcutsSetting()
    {
        return ReadDwordFromRegistry(L"ExpandShortcuts", 0) != 0;
    }

    void WriteShortcuts(bool on)
    {
        WriteDwordToRegistry(L"ExpandShortcuts", on ? 1 : 0);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->expandShortcuts = on ? 1 : 0;
    }

    unsigned ReadLanguages()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return LanguagesSetting();
        unsigned result = Languages::TickedForEveryone();
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = ValidLanguages(static_cast<unsigned>(static_cast<const SharedState *>(view)->languages));
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    unsigned LanguagesSetting()
    {
        unsigned fallback = Languages::DefaultTicked(WindowsLanguage());
        return ValidLanguages(ReadDwordFromRegistry(L"Languages", fallback));
    }

    bool IsNewUser()
    {
        for (const wchar_t *name : { kRegistryValueName, L"Languages" })
        {
            if (RegGetValueW(HKEY_CURRENT_USER, kRegistryKeyPath, name, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
                return false;
        }
        return true;
    }

    unsigned DetectedLanguages()
    {
        std::vector<HKL> layouts(static_cast<size_t>((std::max)(GetKeyboardLayoutList(0, nullptr), 0)));
        layouts.resize(static_cast<size_t>(GetKeyboardLayoutList(static_cast<int>(layouts.size()), layouts.data())));
        std::vector<unsigned short> keyboards;
        for (HKL layout : layouts)
            keyboards.push_back(static_cast<unsigned short>(PRIMARYLANGID(LOWORD(reinterpret_cast<UINT_PTR>(layout)))));
        return Languages::DetectedOn(WindowsLanguage(), keyboards);
    }

    void WriteLanguages(unsigned languages)
    {
        languages = ValidLanguages(languages);
        WriteDwordToRegistry(L"Languages", languages);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->languages = static_cast<LONG>(languages);
    }

    bool IsHinglishOn()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return false;
        bool result = false;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            result = static_cast<const SharedState *>(view)->hinglish == 1;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return result;
    }

    bool IsHinglishSetting()
    {
        wchar_t region[LOCALE_NAME_MAX_LENGTH] = {};
        GetUserDefaultGeoName(region, LOCALE_NAME_MAX_LENGTH);
        return ReadDwordFromRegistry(L"Hinglish", Languages::KeepsHinglishByDefault(region) ? 1 : 0) != 0;
    }

    void WriteHinglish(bool on)
    {
        WriteDwordToRegistry(L"Hinglish", on ? 1 : 0);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->hinglish = on ? 1 : 0;
    }

    Languages::Spelling ReadSpelling()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return Languages::Spelling::Both;
        LONG value = 0;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            value = static_cast<const SharedState *>(view)->spelling;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return Languages::SpellingFromValue(value);
    }

    Languages::Spelling SpellingSetting()
    {
        wchar_t region[LOCALE_NAME_MAX_LENGTH] = {};
        GetUserDefaultGeoName(region, LOCALE_NAME_MAX_LENGTH);
        return Languages::SpellingFromValue(static_cast<long>(
            ReadDwordFromRegistry(L"EnglishSpelling", static_cast<DWORD>(Languages::DefaultSpelling(region)))));
    }

    void WriteSpelling(Languages::Spelling spelling)
    {
        WriteDwordToRegistry(L"EnglishSpelling", static_cast<DWORD>(spelling));
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->spelling = static_cast<LONG>(spelling);
    }

    bool IsAutoDetectSetting()
    {
        return ReadDwordFromRegistry(L"AutoDetectLanguage", 1) != 0;
    }

    void WriteAutoDetect(bool on)
    {
        WriteDwordToRegistry(L"AutoDetectLanguage", on ? 1 : 0);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->autoDetectOff = on ? 0 : 1;
    }

    bool IsSentenceStartsSetting()
    {
        return ReadDwordFromRegistry(L"CapitalizeSentenceStarts", 1) != 0;
    }

    void WriteSentenceStarts(bool on)
    {
        WriteDwordToRegistry(L"CapitalizeSentenceStarts", on ? 1 : 0);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->sentenceStartsOff = on ? 0 : 1;
    }

    bool IsAutoStartEnabled()
    {
        if (HasRunEntry(HKEY_LOCAL_MACHINE))
            return ReadDwordFromRegistry(kAutoStartOffValueName, 0) == 0;
        return HasRunEntry(HKEY_CURRENT_USER);
    }

    void RemoveDoubleAutoStart()
    {
        if (HasRunEntry(HKEY_LOCAL_MACHINE) && HasRunEntry(HKEY_CURRENT_USER))
            RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKeyPath, kRunValueName);
    }

    void SetAutoStartEnabled(bool enabled)
    {
        if (HasRunEntry(HKEY_LOCAL_MACHINE))
        {
            WriteDwordToRegistry(kAutoStartOffValueName, enabled ? 0 : 1);
            return;
        }

        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }

        if (enabled)
        {
            wchar_t path[MAX_PATH];
            GetModuleFileNameW(nullptr, path, MAX_PATH);
            std::wstring quoted = L"\"" + std::wstring(path) + L"\"";
            RegSetValueExW(key, kRunValueName, 0, REG_SZ,
                reinterpret_cast<const BYTE *>(quoted.c_str()),
                static_cast<DWORD>((quoted.size() + 1) * sizeof(wchar_t)));
        }
        else
        {
            RegDeleteValueW(key, kRunValueName);
        }
        RegCloseKey(key);
    }
}

namespace LanguageState
{
    BarStyle BarStyleSetting()
    {
        const BarLook::Choice none;
        auto read = [](const wchar_t *name, long fallback)
        { return static_cast<long>(ReadDwordFromRegistry(name, static_cast<DWORD>(fallback))); };
        BarStyle style;
        style.colors = MakeChoice(read(L"BarDesign", none.design), read(L"HighlightColor", none.highlight),
            read(L"HighlightStrong", none.strong), read(L"HighlightOwnColor", BarLook::ToNumber(none.highlightColor)),
            read(L"BarOwnBackground", BarLook::ToNumber(none.ownBackground)), read(L"BarOwnText", BarLook::ToNumber(none.ownText)),
            read(L"BarOwnHighlight", kFollowsAccent), read(L"BarOwnFrame", 0));
        style.compact = read(L"BarCompact", 0) != 0;
        style.highlightMargin = read(L"BarHighlightMargin", 0) != 0;
        style.opacity = BarLook::Limited(read(L"BarOpacityPercent", 100), read(L"BarWordsOpacityPercent", 100));
        return style;
    }

    void WriteBarStyle(const BarStyle &style)
    {
        const BarLook::Choice &choice = style.colors;
        auto write = [](const wchar_t *name, long value) { WriteDwordToRegistry(name, static_cast<DWORD>(value)); };
        write(L"HighlightColor", choice.highlight);
        write(L"HighlightStrong", choice.strong ? 1 : 0);
        write(L"HighlightOwnColor", BarLook::ToNumber(choice.highlightColor));
        write(L"BarOwnBackground", BarLook::ToNumber(choice.ownBackground));
        write(L"BarOwnText", BarLook::ToNumber(choice.ownText));
        write(L"BarOwnHighlight", OwnHighlightNumber(choice));
        write(L"BarOwnFrame", OwnFrameNumber(choice));
        write(L"BarDesign", choice.design);
        write(L"BarCompact", style.compact ? 1 : 0);
        write(L"BarHighlightMargin", style.highlightMargin ? 1 : 0);
        write(L"BarOpacityPercent", style.opacity.background);
        write(L"BarWordsOpacityPercent", style.opacity.words);
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            PublishBarStyle(g_mappedState, style);
    }

    BarStyle ReadBarStyle()
    {
        // The registry only while there is no tray to ask: this runs on
        // every key that shows the bar.
        HANDLE section = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        const void *view = section != nullptr ? MapViewOfFile(section, FILE_MAP_READ, 0, 0, sizeof(SharedState)) : nullptr;
        if (section != nullptr)
            CloseHandle(section);
        if (view == nullptr)
            return BarStyleSetting();
        const SharedState now = *static_cast<const SharedState *>(view);
        UnmapViewOfFile(view);
        BarStyle style;
        style.colors = MakeChoice(now.barDesign, now.highlightColor, now.highlightStrong, now.highlightOwnColor,
            now.barOwnBackground, now.barOwnText, now.barOwnHighlight, now.barOwnFrame);
        style.compact = now.barIsCompact != 0;
        style.highlightMargin = now.barHighlightMargin != 0;
        style.opacity = BarLook::Limited(100 - now.barClear, 100 - now.barWordsClear);
        return style;
    }
}

namespace LanguageState
{
    bool IsDiagnosticsOn()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return false; // tray app not running - nothing is recorded, deliberately
        bool on = false;
        // Fails under a tray built before the field existed: off then.
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            on = static_cast<const SharedState *>(view)->diagnostics == 1;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return on;
    }

    bool IsDiagnosticsSetting()
    {
        return ReadDwordFromRegistry(L"Diagnostics", 0) != 0;
    }

    void WriteDiagnostics(bool on)
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->diagnostics = on ? 1 : 0;
    }

    void MarkDiagnosticsUnavailable()
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->diagnostics = -1;
    }

    BarKeys ReadBarKeys()
    {
        BarKeys keys;
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return keys;
        // Fails under a tray built before the fields existed: the defaults.
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            const SharedState *state = static_cast<const SharedState *>(view);
            keys.takeRight = Shortcuts::Unpack(static_cast<DWORD>(state->takeRightKey), Shortcuts::Action::TakeRight);
            keys.keep = Shortcuts::Unpack(static_cast<DWORD>(state->keepKey), Shortcuts::Action::Keep);
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return keys;
    }

    void PublishBarKeys()
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState == nullptr)
            return;
        g_mappedState->keyHints = 0;
        g_mappedState->takeRightKey = static_cast<LONG>(Shortcuts::Pack(Shortcuts::Read(Shortcuts::Action::TakeRight)));
        g_mappedState->keepKey = static_cast<LONG>(Shortcuts::Pack(Shortcuts::Read(Shortcuts::Action::Keep)));
    }

    long TextServiceNumber()
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kSharedMemoryName);
        if (mapping == nullptr)
            return 0;
        LONG number = 0;
        LPVOID view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedState));
        if (view != nullptr)
        {
            number = static_cast<const SharedState *>(view)->textService;
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return number;
    }

    void PublishTextServiceNumber(long number)
    {
        EnsureMappingOpenForWrite();
        if (g_mappedState != nullptr)
            g_mappedState->textService = number;
    }
}
