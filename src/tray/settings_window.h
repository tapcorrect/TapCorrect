#pragma once

#include "../common/app_exclusions.h"
#include "../common/shortcuts.h"

#include <windows.h>
#include <string>
#include <vector>

// The settings window: what used to fill the tray menu, on pages with a
// sidebar (General, Language, Appearance, Keys, Excluded apps, Learned
// words, Updates, and Diagnostics in the build that has it). Simple switches send
// the tray window the same commands as its menu (tray_commands.h), so both
// act alike; the rest goes through the hooks. Native Win32, per-monitor DPI
// aware, German on a German Windows (tray_text.h).
namespace SettingsWindow
{
    struct Hooks
    {
        // Gets the commands; owns every setting.
        HWND tray = nullptr;
        // The learned words, newest first, and forgetting some of them.
        std::vector<std::wstring> (*learnedWords)() = nullptr;
        void (*forgetWords)(const std::vector<std::wstring> &words) = nullptr;
        // Excluding an app, or including it again.
        void (*setExcluded)(const AppExclusions::App &app, bool excluded) = nullptr;
        // Whether a global shortcut could be registered (another app may own
        // it); a new key for an action (false: another app owns it, the old
        // one stays); the global shortcuts off while a key is recorded.
        bool (*shortcutWorks)(Shortcuts::Action action) = nullptr;
        bool (*setShortcut)(Shortcuts::Action action, Shortcuts::Key key) = nullptr;
        void (*pauseHotkeys)(bool pause) = nullptr;
    };

    // Opens the window, or brings it to the front if it's open.
    void Show(HINSTANCE instance, const Hooks &hooks);

    // The setup window of a new user: the languages, then the bar's look,
    // every choice saved at once, so "Skip" and closing it keep what is
    // there. An open settings window stays as it is. again: asked for in the
    // settings, so the languages ticked are the user's own.
    void ShowSetup(HINSTANCE instance, const Hooks &hooks, bool again = false);

    // A setting changed elsewhere (the menu, a shortcut, the learned-words
    // file): the open window follows. Nothing if it isn't open.
    void Refresh();
    // Windows went light or dark, or its accent color changed.
    void SystemLookChanged();

    // For the message loop: Tab, Space, Esc and the like in the window.
    // True if the message was handled.
    bool HandleDialogMessage(MSG *msg);

    // Every page as a PNG in folder (general.png, language.png, ...), from
    // a window placed off screen, then closed - to look at the window
    // without clicking through it (sandbox_inside.ps1, --settings-shots).
    // GDI+ must be started. False if a picture couldn't be saved.
    bool SaveScreenshots(HINSTANCE instance, const Hooks &hooks, const std::wstring &folder, unsigned dpi = 0);
}
