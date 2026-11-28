#pragma once

#include "../common/app_exclusions.h"

#include <vector>

// Apps that still run an older text service than the one installed.
//
// The text service is a DLL loaded into every app; an update can only rename
// the file in use, so an app that was already open keeps the old code until
// it restarts - such an app can keep an old version for days across several
// updates. The tray finds them by comparing the PE header of the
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

    // Every app (as above) that has the text service loaded, and whether
    // it's an older one - for "--stale-apps" (tray main.cpp).
    struct Checked
    {
        AppExclusions::App app;
        bool older = false;
    };
    std::vector<Checked> Check();

    // "Chrome", "Chrome and Discord", "Chrome, Discord and Word".
    std::wstring JoinNames(const std::vector<AppExclusions::App> &apps);
}
