#include "app_exclusions.h"
#include "language_state.h"
#include "process_security.h"

#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <string_view>

namespace
{
    constexpr wchar_t kKeyPath[] = L"Software\\PredictiveInput\\ExcludedApps";
    constexpr wchar_t kSinceKeyPath[] = L"Software\\PredictiveInput\\ExcludedAppsSince";

    // Excluded out of the box: terminals, code
    // editors/IDEs and password managers. Each can be turned back on from
    // the tray menu. Classic console windows (cmd, PowerShell) all run in
    // conhost.exe, which is where the text service is loaded, so that's
    // the one entry for all of them; PowerShell in Windows Terminal is
    // WindowsTerminal.exe.
    // `added`: the revision of this list that brought the entry. A list
    // written by an older tray gets the entries added since, once
    // (EnsureDefaults); one taken out by the user is never put back.
    struct DefaultApp
    {
        const wchar_t *exe;
        const wchar_t *displayName;
        DWORD added;
    };
    constexpr DWORD kDefaultsRevision = 1;
    const DefaultApp kDefaults[] = {
        { L"windowsterminal.exe", L"Windows Terminal", 0 },
        { L"conhost.exe", L"Console windows (cmd, PowerShell)", 0 },
        { L"powershell_ise.exe", L"Windows PowerShell ISE", 0 },
        { L"code.exe", L"Visual Studio Code", 0 },
        { L"code - insiders.exe", L"Visual Studio Code - Insiders", 0 },
        { L"cursor.exe", L"Cursor", 0 },
        { L"devenv.exe", L"Visual Studio", 0 },
        { L"rider64.exe", L"JetBrains Rider", 0 },
        { L"idea64.exe", L"IntelliJ IDEA", 0 },
        { L"pycharm64.exe", L"PyCharm", 0 },
        { L"webstorm64.exe", L"WebStorm", 0 },
        { L"clion64.exe", L"CLion", 0 },
        { L"goland64.exe", L"GoLand", 0 },
        { L"phpstorm64.exe", L"PhpStorm", 0 },
        { L"rubymine64.exe", L"RubyMine", 0 },
        { L"datagrip64.exe", L"DataGrip", 0 },
        { L"rustrover64.exe", L"RustRover", 0 },
        { L"studio64.exe", L"Android Studio", 0 },
        { L"keepass.exe", L"KeePass", 0 },
        { L"keepassxc.exe", L"KeePassXC", 0 },
        { L"1password.exe", L"1Password", 0 },
        { L"bitwarden.exe", L"Bitwarden", 0 },
        { L"enpass.exe", L"Enpass", 0 },
        { L"keeperpasswordmanager.exe", L"Keeper", 1 },
        { L"dashlane.exe", L"Dashlane", 1 },
        { L"nordpass.exe", L"NordPass", 1 },
        { L"proton pass.exe", L"Proton Pass", 1 },
        { L"pwsafe.exe", L"Password Safe", 1 },
        { L"keeweb.exe", L"KeeWeb", 1 },
    };
    constexpr wchar_t kSettingsKeyPath[] = L"Software\\PredictiveInput";
    constexpr wchar_t kDefaultsRevisionValue[] = L"ExcludedAppsDefaults";

    // The list as published for the text service (Publish): each exe name
    // NUL-terminated, then an empty one - "code.exe\0conhost.exe\0\0".
    constexpr wchar_t kPublishedName[] = L"Local\\PredictiveInputExcludedApps";
    constexpr size_t kPublishedChars = 16384; // hundreds of names
    struct PublishedList
    {
        // Odd while the tray rewrites `names`. A reader that sees it odd, or
        // changed after copying them, copies again.
        LONG sequence;
        wchar_t names[kPublishedChars];
    };

    // Tray-app-only, kept open for its whole lifetime (like LanguageState's
    // section) so the mapping stays alive for text service instances.
    HANDLE g_publishedMapping = nullptr;
    PublishedList *g_published = nullptr;
    // Tray-app-only: the key NotifyOnChange watches.
    HKEY g_watchedKey = nullptr;

    std::wstring ToLower(std::wstring text)
    {
        for (auto &c : text)
            c = static_cast<wchar_t>(std::towlower(c));
        return text;
    }

    void WriteValue(HKEY key, const AppExclusions::App &app)
    {
        RegSetValueExW(key, app.exe.c_str(), 0, REG_SZ,
            reinterpret_cast<const BYTE *>(app.displayName.c_str()),
            static_cast<DWORD>((app.displayName.size() + 1) * sizeof(wchar_t)));
    }
}

namespace AppExclusions
{
    void EnsureDefaults()
    {
        HKEY key = nullptr;
        DWORD disposition = 0;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_WRITE, nullptr, &key, &disposition) != ERROR_SUCCESS)
        {
            return;
        }
        // A key that didn't exist yet gets every default; one an older tray
        // wrote gets those added since its revision.
        DWORD revision = 0;
        DWORD size = sizeof(revision);
        if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKeyPath, kDefaultsRevisionValue, RRF_RT_REG_DWORD, nullptr,
            &revision, &size) != ERROR_SUCCESS)
        {
            revision = 0;
        }
        bool created = disposition == REG_CREATED_NEW_KEY;
        if (created || revision < kDefaultsRevision)
        {
            for (const DefaultApp &app : kDefaults)
            {
                if (created || app.added > revision)
                    WriteValue(key, App{ app.exe, app.displayName });
            }
            DWORD current = kDefaultsRevision;
            RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKeyPath, kDefaultsRevisionValue, REG_DWORD, &current,
                sizeof(current));
        }
        RegCloseKey(key);
    }

    std::wstring DefaultDisplayName(const std::wstring &exe)
    {
        for (const DefaultApp &app : kDefaults)
        {
            if (exe == app.exe)
                return app.displayName;
        }
        return L"";
    }

    std::vector<App> List()
    {
        std::vector<App> apps;
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, KEY_READ, &key) != ERROR_SUCCESS)
            return apps;

        for (DWORD index = 0;; ++index)
        {
            wchar_t name[MAX_PATH];
            DWORD nameLength = MAX_PATH;
            wchar_t data[256] = {};
            DWORD dataSize = sizeof(data) - sizeof(wchar_t); // keep a terminator
            DWORD type = 0;
            LSTATUS status = RegEnumValueW(key, index, name, &nameLength, nullptr, &type,
                reinterpret_cast<BYTE *>(data), &dataSize);
            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS)
                continue;
            App app{ ToLower(name), type == REG_SZ ? data : L"" };
            if (app.displayName.empty())
                app.displayName = app.exe;
            apps.push_back(std::move(app));
        }
        RegCloseKey(key);

        std::sort(apps.begin(), apps.end(), [](const App &a, const App &b)
        {
            return ToLower(a.displayName) < ToLower(b.displayName);
        });
        return apps;
    }

    bool IsExcluded(const std::wstring &exe)
    {
        return RegGetValueW(HKEY_CURRENT_USER, kKeyPath, exe.c_str(), RRF_RT_ANY,
            nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }

    void SetExcluded(const App &app, bool excluded)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        if (excluded)
            WriteValue(key, app);
        else
            RegDeleteValueW(key, app.exe.c_str());
        RegCloseKey(key);

        HKEY since = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kSinceKeyPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
            KEY_WRITE, nullptr, &since, nullptr) == ERROR_SUCCESS)
        {
            if (excluded)
            {
                FILETIME now{};
                GetSystemTimeAsFileTime(&now);
                ULONGLONG value = (static_cast<ULONGLONG>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
                RegSetValueExW(since, app.exe.c_str(), 0, REG_QWORD, reinterpret_cast<const BYTE *>(&value), sizeof(value));
            }
            else
                RegDeleteValueW(since, app.exe.c_str());
            RegCloseKey(since);
        }
        Publish();
    }

    ULONGLONG ExcludedSince(const std::wstring &exe)
    {
        ULONGLONG value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, kSinceKeyPath, exe.c_str(), RRF_RT_REG_QWORD, nullptr, &value, &size) != ERROR_SUCCESS)
            return 0;
        return value;
    }

    void Publish()
    {
        if (g_publishedMapping == nullptr)
        {
            g_publishedMapping = ProcessSecurity::CreateMapping(kPublishedName, sizeof(PublishedList), nullptr);
            if (g_publishedMapping != nullptr)
            {
                g_published = static_cast<PublishedList *>(
                    MapViewOfFile(g_publishedMapping, FILE_MAP_WRITE, 0, 0, sizeof(PublishedList)));
            }
        }
        if (g_published != nullptr)
        {
            std::wstring names;
            for (const App &app : List())
            {
                if (names.size() + app.exe.size() + 2 > kPublishedChars)
                    break;
                names += app.exe;
                names += L'\0';
            }
            names.resize(kPublishedChars, L'\0'); // the end, and no leftovers of a longer list
            InterlockedIncrement(&g_published->sequence); // odd: being rewritten
            std::copy(names.begin(), names.end(), g_published->names);
            InterlockedIncrement(&g_published->sequence); // even: complete
        }
        LanguageState::PublishExclusionsChanged();
    }

    bool NotifyOnChange(HANDLE event)
    {
        if (g_watchedKey == nullptr &&
            RegOpenKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, KEY_NOTIFY, &g_watchedKey) != ERROR_SUCCESS)
        {
            g_watchedKey = nullptr;
            return false;
        }
        return RegNotifyChangeKeyValue(g_watchedKey, FALSE, REG_NOTIFY_CHANGE_LAST_SET, event, TRUE) == ERROR_SUCCESS;
    }

    bool IsPublishedExcluded(const std::wstring &exe)
    {
        HANDLE mapping = ProcessSecurity::OpenMappingForRead(kPublishedName);
        if (mapping == nullptr)
            return IsExcluded(exe);

        std::vector<wchar_t> names(kPublishedChars, L'\0');
        auto published = static_cast<const volatile PublishedList *>(
            MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(PublishedList)));
        if (published != nullptr)
        {
            // A copy taken while the tray wasn't rewriting it (see sequence).
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                LONG before = published->sequence;
                MemoryBarrier();
                for (size_t i = 0; i < kPublishedChars; ++i)
                    names[i] = published->names[i];
                MemoryBarrier();
                if (before % 2 == 0 && published->sequence == before)
                    break;
                Sleep(0);
            }
            UnmapViewOfFile(const_cast<const PublishedList *>(published));
        }
        CloseHandle(mapping);

        names.back() = L'\0';
        for (size_t at = 0; at < names.size() && names[at] != L'\0';)
        {
            std::wstring_view name(&names[at]);
            if (name == exe)
                return true;
            at += name.size() + 1;
        }
        return false;
    }

    std::wstring CurrentExe()
    {
        wchar_t path[MAX_PATH];
        DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        return ExeFromPath(std::wstring(path, length));
    }

    std::wstring ExeFromPath(const std::wstring &path)
    {
        size_t slash = path.find_last_of(L"\\/");
        return ToLower(slash == std::wstring::npos ? path : path.substr(slash + 1));
    }
}
