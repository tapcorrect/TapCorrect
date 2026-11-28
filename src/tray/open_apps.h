#pragma once

#include "../common/app_exclusions.h"

#include <windows.h>
#include <optional>
#include <utility>
#include <vector>

// Which apps the user has open, for the tray's "Excluded apps" menu.
namespace OpenApps
{
    // The app a top-level window belongs to, named for the menu. Nothing
    // for the shell's own windows (taskbar, desktop, Start, task switcher)
    // and for this process. Classic console windows (cmd, PowerShell) all
    // map to conhost.exe, which is where the text service runs for them.
    std::optional<AppExclusions::App> ForWindow(HWND hwnd);

    // Every app with a normal visible window, one entry per executable,
    // sorted by name.
    std::vector<AppExclusions::App> List();

    // Every normal visible window's app, with the process that owns the
    // window (one entry per window, not per app).
    std::vector<std::pair<AppExclusions::App, DWORD>> Windows();

    void SortByName(std::vector<AppExclusions::App> &apps);

    // Remembers the last app that was in the foreground - opening the tray
    // menu moves the foreground to the taskbar and then to us, so the app
    // the user was just typing in has to be tracked as it happens. Needs a
    // message loop on the calling thread.
    void StartTrackingLastApp();
    std::optional<AppExclusions::App> LastApp();
}
