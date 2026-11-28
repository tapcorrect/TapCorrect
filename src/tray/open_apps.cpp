#include "open_apps.h"

#include <dwmapi.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <string>

namespace
{
    std::optional<AppExclusions::App> g_lastApp;

    // Window classes of the shell itself - never "an app the user was
    // typing in".
    const wchar_t *const kShellWindowClasses[] = {
        L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW",
        L"NotifyIconOverflowWindow", L"TopLevelWindowForOverflowXamlIsland",
        L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow",
        L"MultitaskingViewFrame", L"TaskListThumbnailWnd", L"ForegroundStaging",
        L"#32768", // menus
    };

    std::wstring ToLower(std::wstring text)
    {
        for (auto &c : text)
            c = static_cast<wchar_t>(std::towlower(c));
        return text;
    }

    // The "File description" from the executable's version resource, e.g.
    // "Google Chrome" for chrome.exe. Empty if there is none.
    std::wstring FileDescription(const std::wstring &path)
    {
        DWORD handle = 0;
        DWORD size = GetFileVersionInfoSizeW(path.c_str(), &handle);
        if (size == 0)
            return L"";
        std::vector<BYTE> data(size);
        if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
            return L"";

        struct LanguageAndCodePage
        {
            WORD language;
            WORD codePage;
        } *translations = nullptr;
        UINT length = 0;
        if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation",
                reinterpret_cast<void **>(&translations), &length) ||
            length < sizeof(LanguageAndCodePage))
        {
            return L"";
        }

        wchar_t query[64];
        swprintf_s(query, L"\\StringFileInfo\\%04x%04x\\FileDescription",
            translations[0].language, translations[0].codePage);
        wchar_t *description = nullptr;
        if (!VerQueryValueW(data.data(), query, reinterpret_cast<void **>(&description), &length) ||
            description == nullptr || length == 0)
        {
            return L"";
        }
        std::wstring result(description);
        while (!result.empty() && std::iswspace(result.back()))
            result.pop_back();
        return result;
    }

    void CALLBACK OnForegroundChanged(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD)
    {
        if (idObject != OBJID_WINDOW)
            return;
        if (auto app = OpenApps::ForWindow(hwnd))
            g_lastApp = std::move(app);
    }
}

namespace OpenApps
{
    std::optional<AppExclusions::App> ForWindow(HWND hwnd)
    {
        if (hwnd == nullptr)
            return std::nullopt;

        wchar_t windowClass[256] = {};
        GetClassNameW(hwnd, windowClass, 256);
        if (std::wcscmp(windowClass, L"ConsoleWindowClass") == 0)
            return AppExclusions::App{ L"conhost.exe", AppExclusions::DefaultDisplayName(L"conhost.exe") };
        for (const wchar_t *shellClass : kShellWindowClasses)
        {
            if (std::wcscmp(windowClass, shellClass) == 0)
                return std::nullopt;
        }

        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid == 0 || pid == GetCurrentProcessId())
            return std::nullopt;

        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (process == nullptr)
            return std::nullopt;
        wchar_t path[1024];
        DWORD pathLength = 1024;
        BOOL gotPath = QueryFullProcessImageNameW(process, 0, path, &pathLength);
        CloseHandle(process);
        if (!gotPath)
            return std::nullopt;

        AppExclusions::App app;
        app.exe = AppExclusions::ExeFromPath(std::wstring(path, pathLength));
        // The frame around Store (UWP) apps - the text service can't run in
        // those yet anyway.
        if (app.exe == L"applicationframehost.exe")
            return std::nullopt;

        app.displayName = AppExclusions::DefaultDisplayName(app.exe);
        if (app.displayName.empty())
            app.displayName = FileDescription(std::wstring(path, pathLength));
        if (app.displayName.empty())
        {
            app.displayName = app.exe;
            if (app.displayName.size() > 4 && app.displayName.compare(app.displayName.size() - 4, 4, L".exe") == 0)
                app.displayName.resize(app.displayName.size() - 4);
        }
        return app;
    }

    std::vector<std::pair<AppExclusions::App, DWORD>> Windows()
    {
        std::vector<std::pair<AppExclusions::App, DWORD>> windows;
        EnumWindows([](HWND hwnd, LPARAM param) -> BOOL
        {
            auto &found = *reinterpret_cast<std::vector<std::pair<AppExclusions::App, DWORD>> *>(param);
            if (!IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr ||
                (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0 ||
                GetWindowTextLengthW(hwnd) == 0)
            {
                return TRUE;
            }
            // Cloaked: "visible" but not actually shown (suspended Store
            // apps, windows on other virtual desktops' bookkeeping, ...).
            BOOL cloaked = FALSE;
            if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
                return TRUE;

            if (auto app = ForWindow(hwnd))
            {
                DWORD pid = 0;
                GetWindowThreadProcessId(hwnd, &pid);
                found.emplace_back(std::move(*app), pid);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&windows));
        return windows;
    }

    std::vector<AppExclusions::App> List()
    {
        std::vector<AppExclusions::App> apps;
        for (auto &[app, pid] : Windows())
        {
            if (std::none_of(apps.begin(), apps.end(),
                    [&](const AppExclusions::App &existing) { return existing.exe == app.exe; }))
            {
                apps.push_back(std::move(app));
            }
        }
        SortByName(apps);
        return apps;
    }

    void SortByName(std::vector<AppExclusions::App> &apps)
    {
        std::sort(apps.begin(), apps.end(), [](const AppExclusions::App &a, const AppExclusions::App &b)
        {
            return ToLower(a.displayName) < ToLower(b.displayName);
        });
    }

    void StartTrackingLastApp()
    {
        g_lastApp = ForWindow(GetForegroundWindow());
        SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            OnForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }

    std::optional<AppExclusions::App> LastApp()
    {
        return g_lastApp;
    }
}
