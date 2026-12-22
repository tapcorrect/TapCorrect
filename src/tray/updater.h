#pragma once

#include <windows.h>
#include <string>

// Automatic updates, silent: every three hours, and when the menu opens (at
// most every quarter of an hour), the tray reads the signed update.txt
// (common/update_manifest.h). A newer version isn't offered: the tray starts
// the update task (update_task.h), which reads the manifest again itself,
// downloads and checks the installer and runs it silently as the local
// system account - no prompt, no notification. The installer leaves the
// user's apps alone (files in use are renamed); the tray sees the new
// version installed and restarts itself on it. A failure is tried again at
// a later check, quietly. Only the file requests leave the PC: no typed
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

    // The tray's checks, on a thread of their own. Posts checkedMessage to
    // hwnd after each one (LastChecked).
    void StartChecking(HWND hwnd, UINT checkedMessage);
    // Checks now (the menu was opened), unless the last check is less than
    // a quarter of an hour old.
    void CheckSoon();

    // "Update now" (the settings window): checks at once, whatever the last
    // check or the switch, and starts the update task if there's a newer
    // version. Posts doneMessage to hwnd when it knows (UpdateNowState).
    void UpdateNow(HWND hwnd, UINT doneMessage);
    // What "Update now" last found - shown as a gray line next to the
    // button, never as a notification.
    enum class NowState { Idle, Checking, Installing, UpToDate, CheckFailed, CantInstall };
    NowState UpdateNowState();
    // When a check last got an answer (local time), "Update now" included;
    // kept across restarts. A failed one (offline) doesn't count. A year of
    // 0: never.
    SYSTEMTIME LastChecked();

    // The update task's work ("--install-update"): if the signed manifest
    // names a newer version of this build's channel, downloads it, checks
    // its hash, and runs the installer silently, the file locked and hashed
    // again right before the start. Only with administrator rights (the
    // task runs as the local system account), so it never brings up a
    // prompt. Returns the process exit code: 0 nothing to do or installed.
    int InstallAsSystem();

    // A newer version than this one is installed at this program's own
    // path (the update task ran): the tray then restarts itself on it.
    bool NewerVersionInstalled();
    // Posts message to hwnd whenever the installed version may have changed
    // (the installer's entry in "Installed apps" was written).
    void WatchInstalledVersion(HWND hwnd, UINT message);
}
