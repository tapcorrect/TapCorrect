#pragma once

#include <windows.h>
#include <optional>
#include <string>

// Automatic updates: every three hours, and when the menu opens (at most every
// quarter of an hour), in the background, the tray reads the signed
// update.txt (common/update_manifest.h). A newer version is offered, and one
// click downloads it, checks it and runs the installer silently, with the
// administrator prompt it needs. Only the file request leaves the PC: no typed
// text, no words, no ID.
namespace Updater
{
    // Off in a build without a version: a dev build never updates itself.
    bool IsAvailableInThisBuild();
    // Fetches the manifest the way the update check does and says what it
    // found: "ok <version>", "bad signature", "other channel", "unreadable"
    // or "unreachable" (for --check-update).
    std::wstring DescribeManifest();
    bool IsCheckingEnabled();
    void SetCheckingEnabled(bool enabled);

    // Posts foundMessage to hwnd when a new version turns up.
    void StartChecking(HWND hwnd, UINT foundMessage);
    // Checks now (the menu was opened), unless the last check is less than
    // a quarter of an hour old. A new version then shows as the notification
    // and in the menu the next time it opens.
    void CheckSoon();
    std::optional<std::wstring> OfferedVersion();
    // Downloads on a thread of its own; posts doneMessage when done (the
    // message carries nothing: TakeDownloadResult says what happened).
    void Download(HWND hwnd, UINT doneMessage);

    // "Update now" (the menu): checks at once, whatever the last check or
    // the "Check for updates" switch, and if there's a newer version
    // downloads it like Download (doneMessage). Otherwise posts
    // resultMessage: wParam UpdateNowResult.
    enum UpdateNowResult : WPARAM { Installing = 0, UpToDate = 1, CheckFailed = 2 };
    void UpdateNow(HWND hwnd, UINT doneMessage, UINT resultMessage);
    // What the last download left (doneMessage): an installer ready to run,
    // a failure (reported once), or nothing - also for a doneMessage some
    // other program posted.
    enum DownloadResult { NothingDownloaded, Downloaded, DownloadFailed };
    DownloadResult TakeDownloadResult();
    // Runs the installer the last download checked, if there is one; never
    // anything else. The installer closes this tray and starts the new one.
    bool RunDownloadedInstaller(HWND hwnd);
}
