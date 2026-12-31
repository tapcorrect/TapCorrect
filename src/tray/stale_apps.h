#pragma once

#include "../common/app_exclusions.h"

#include <vector>

// Apps that still run an older text service than the one installed.
//
// An app that started with the loader (src/loader) changes over by itself
// after an update and is never one of them. One that started before there was
// a loader has the whole text service in its PredictiveInputTIP.dll and keeps
// it until it restarts. The tray finds those by comparing the PE header of the
// PredictiveInputTIP.dll each app has loaded (read from that app's memory)
// with the header of the registered file on disk: another build has another
// link time stamp / image size / checksum. That works for every version ever
// shipped, and needs nothing from the text service itself.
namespace StaleApps
{
    // Apps with a normal visible window (as in "Excluded apps") whose loaded
    // text service differs from the registered one. Explorer is left out -
    // the shell always holds the DLL and nobody restarts it for an update -
    // and so are excluded apps, where the text service does nothing anyway.
    // Apps we may not read (elevated ones) are skipped. Sorted by name.
    std::vector<AppExclusions::App> Find();

    // False if the registered text service can't be read - then Find() says
    // nothing, and that means "don't know", not "none".
    bool CanCheck();

    // Apps (as above) that were already open when the text service was
    // installed and still don't have it loaded: Windows gives a text service
    // only to apps started after it was registered, so these need a restart
    // before it works there. installedAt is FILETIME ticks (0: don't know,
    // then nothing is named). Apps in an AppContainer are left out - the text
    // service doesn't declare support for them, a restart wouldn't help.
    std::vector<AppExclusions::App> FindNotYetActive(ULONGLONG installedAt);

    // When the registered text service file was created (FILETIME ticks):
    // the moment of the install that put it there. 0 if it can't be read.
    ULONGLONG RegisteredSince();

    // Every app (as above) that has the text service loaded, and whether
    // it's an older one, plus (with installedAt) the apps open since before
    // the install that don't have it - for "--stale-apps" (tray main.cpp).
    struct Checked
    {
        AppExclusions::App app;
        bool older = false;
        bool notYet = false;
        bool current = false;   // some process of it has the current one
    };
    std::vector<Checked> Check(ULONGLONG installedAt = 0);

    // "Chrome", "Chrome and Discord", "Chrome, Discord and Word"; with
    // german, "und" and "weitere".
    std::wstring JoinNames(const std::vector<AppExclusions::App> &apps, bool german = false);
}
