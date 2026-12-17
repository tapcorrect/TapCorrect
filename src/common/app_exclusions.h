#pragma once

#include <windows.h>
#include <string>
#include <vector>

// Apps the user has turned the feature off in (code editors, terminals,
// password managers, ...), identified by executable name. Stored in the
// registry under HKCU\Software\PredictiveInput\ExcludedApps: one value per
// app, named by its lowercase file name ("code.exe"), holding a display
// name for the tray menu (so an excluded app that isn't running can still
// be listed by name). The tray app is the only writer, and the only reader
// of the registry: it publishes the list in shared memory (Publish), and
// every text service instance checks its own process against that,
// re-reading it only when the tray says it changed - see
// LanguageState::IsActive(). Not the registry, because a packaged app
// (MSIX, e.g. Windows 11 Notepad) can see a stale private copy of this
// HKCU key instead of the real one.
namespace AppExclusions
{
    struct App
    {
        std::wstring exe;          // lowercase file name, e.g. L"code.exe"
        std::wstring displayName;  // e.g. L"Visual Studio Code"
    };

    // If the list has never been written, fills it with the defaults
    // (terminals, code editors/IDEs, password managers). After that only a
    // default added in a later version is written, once; an app the user
    // turned back on stays on.
    void EnsureDefaults();

    // The display name the defaults use for this exe, or empty if it isn't
    // one of them - so a default app is named the same whether or not it's
    // running.
    std::wstring DefaultDisplayName(const std::wstring &exe);

    // Sorted by display name.
    std::vector<App> List();
    bool IsExcluded(const std::wstring &exe);

    // Tray-app-only. Also publishes the new list (Publish), and notes when
    // the app was excluded (ExcludedSince).
    void SetExcluded(const App &app, bool excluded);

    // Tray-app-only: when the app was excluded, as a FILETIME, or 0 if that
    // isn't known (a default, or excluded before this was noted). Kept in a
    // key of its own, ExcludedAppsSince, so the list's key holds only apps.
    ULONGLONG ExcludedSince(const std::wstring &exe);

    // Tray-app-only: writes the list as the registry has it to shared
    // memory, then tells every running text service instance to re-check
    // (LanguageState::PublishExclusionsChanged).
    void Publish();

    // Tray-app-only: signals `event` at the next change to the list in the
    // registry, by anyone - the tray, regedit, e2e_typing.ps1. One signal
    // per call, so call it again after each; from a thread that lives as
    // long as the watch (the tray's UI thread).
    bool NotifyOnChange(HANDLE event);

    // The text service's check: whether `exe` is on the list the tray
    // published. Only if there is none (a tray built before it published
    // one) the registry is read instead.
    bool IsPublishedExcluded(const std::wstring &exe);

    // This process's lowercase executable file name.
    std::wstring CurrentExe();

    // Lowercase file name from a full path.
    std::wstring ExeFromPath(const std::wstring &path);
}
