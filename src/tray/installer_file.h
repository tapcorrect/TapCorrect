#pragma once

#include <windows.h>
#include <optional>
#include <string>

// The downloaded installer on disk, between its check and its start.
//
// It's saved in the user's data folder, which every program running as the
// user can write to, and the installer then runs with the administrator
// rights the user grants it. So the checked file must not change before it
// starts: it's saved into a new folder of its own, opened again shared for
// reading only and hashed through that handle, and the handle stays open
// until the installer is done. While it's open nobody can write, delete or
// rename the file, nor rename a folder above it, and Windows can still run
// it. StillMatches hashes it again through the same handle right before the
// start.
namespace InstallerFile
{
    struct Locked
    {
        HANDLE file = INVALID_HANDLE_VALUE;
        std::wstring path;
        std::string sha256;
    };

    // Saves bytes into a new folder with a random name ("update-...") inside
    // parent, opens the file locked and checks it against sha256 (lowercase
    // hex) through that handle. Nothing if any step fails.
    std::optional<Locked> SaveAndLock(const std::wstring &parent, const std::string &bytes, const std::string &sha256,
        size_t maxBytes);
    // Hashes the file through the locked handle again.
    bool StillMatches(const Locked &locked, size_t maxBytes);
    void Close(Locked &locked);
    // Earlier downloads in parent: their folders (what isn't in use) and
    // the single file an earlier version kept there.
    void DeleteOld(const std::wstring &parent);
}
