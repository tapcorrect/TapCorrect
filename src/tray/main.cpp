// PredictiveInputTray.exe - the settings of the text service.
// Deliberately not part of PredictiveInputTIP.dll:
// the DLL has no independent lifetime of its own (it's loaded reactively
// into whichever host process currently has focus), so it can't own a
// persistent taskbar icon. This is a small standalone process whose only
// job is showing that icon, its short right-click menu, the settings window
// (settings_window.h) and the global shortcuts (Ctrl+Shift+Q on/off,
// Ctrl+Shift+W language), and publishing the choices via
// LanguageState/AppExclusions for every TIP instance to read.
#include "../common/app_exclusions.h"
#include "../common/language_state.h"
#include "tray_languages.h"
#include "../common/product.h"
#include "../common/star_hint.h"
#include "../common/highlight_colors.h"
#include "../ui/bar_geometry.h"
#include "../common/learned_words_file.h"
#include "../common/diagnostics.h"
#include "../common/process_security.h"
#include "../prediction/learned_words.h"
#include "../prediction/utf8.h"
#include "open_apps.h"
#include "osd.h"
#include "settings_window.h"
#include "stale_apps.h"
#include "star_hint_store.h"
#include "tray_commands.h"
#include "tray_icon.h"
#include "tray_text.h"
#include "update_task.h"
#include "updater.h"

#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr UINT kTrayCallbackMessage = WM_APP + 1;
    // The "Excluded apps" list changed in the registry (WatchExclusions).
    constexpr UINT kExclusionsChangedMessage = WM_APP + 2;
    // The learned-words file changed (WatchLearnedWords).
    constexpr UINT kLearnedWordsChangedMessage = WM_APP + 3;
    // The installed version may have changed (Updater::WatchInstalledVersion).
    constexpr UINT kInstalledVersionMessage = WM_APP + 4;
    // An update check is done, the regular one or "Update now"
    // (Updater::LastChecked, UpdateNowState).
    constexpr UINT kUpdateCheckedMessage = WM_APP + 6;
    constexpr UINT kIconId = 1;
    // A newer version was installed (the update task ran): a few quiet
    // seconds for the installer to finish, then the tray restarts on it.
    constexpr UINT_PTR kTimerRestartAfterUpdate = 1;
    constexpr UINT kRestartAfterUpdateDelayMs = 5000;
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    // When the text service was first installed for this user (FILETIME
    // ticks, REG_QWORD); 0 for a user from before it was kept, who then
    // isn't told about apps open since before the install.
    constexpr wchar_t kInstalledAtValue[] = L"InstalledAt";

    using namespace TrayCommands;
    using TrayText::Pick;

    // Global shortcuts (Shortcuts::Action::ToggleEnabled and
    // SwitchLanguage), Ctrl+Shift+Q and Ctrl+Shift+W unless the user changed
    // them. RegisterHotKey makes them take precedence over every app:
    // Ctrl+Shift+W otherwise closes the window in Chrome, Edge and VS Code,
    // and Ctrl+Shift+Q quits Firefox (accepted trade-off).
    constexpr int kHotkeyIdToggleEnabled = 1;
    constexpr int kHotkeyIdSwitchLanguage = 2;

    // "Ctrl+Shift+Q", or "Strg+Umschalt+Q" as a German keyboard says it.
    std::wstring ShortcutLabel(Shortcuts::Action action)
    {
        return Shortcuts::Name(Shortcuts::Read(action), TrayText::German());
    }

    NOTIFYICONDATAW g_notifyIconData{};
    HICON g_icon = nullptr;
    // Sent to every top-level window when Explorer (re)creates the taskbar,
    // e.g. after Explorer restarts - the icon has to be added again.
    UINT g_taskbarCreatedMessage = 0;
    // The text service stepped aside in an app (Product::kPauseMessage).
    UINT g_pauseMessage = 0;
    Osd g_osd;
    // Whether RegisterHotKey succeeded - another app may already own a
    // combination, in which case the menu says so instead of advertising
    // a shortcut that doesn't work.
    bool g_toggleEnabledHotkeyRegistered = false;
    bool g_switchLanguageHotkeyRegistered = false;
    HWND g_trayWindow = nullptr;
    // A newer version is installed: start it once this one has exited.
    bool g_restartAfterExit = false;

    // (Re)registers both global shortcuts as saved. Off while the settings
    // window records a new key (pause), so pressing one there records it.
    void RegisterHotkeys(bool pause = false)
    {
        UnregisterHotKey(g_trayWindow, kHotkeyIdToggleEnabled);
        UnregisterHotKey(g_trayWindow, kHotkeyIdSwitchLanguage);
        if (pause)
            return;
        Shortcuts::Key toggle = Shortcuts::Read(Shortcuts::Action::ToggleEnabled);
        Shortcuts::Key language = Shortcuts::Read(Shortcuts::Action::SwitchLanguage);
        g_toggleEnabledHotkeyRegistered = RegisterHotKey(g_trayWindow, kHotkeyIdToggleEnabled,
            Shortcuts::HotkeyModifiers(toggle), toggle.vk) != FALSE;
        g_switchLanguageHotkeyRegistered = RegisterHotKey(g_trayWindow, kHotkeyIdSwitchLanguage,
            Shortcuts::HotkeyModifiers(language), language.vk) != FALSE;
    }

    bool ShortcutWorks(Shortcuts::Action action)
    {
        if (action == Shortcuts::Action::ToggleEnabled)
            return g_toggleEnabledHotkeyRegistered;
        if (action == Shortcuts::Action::SwitchLanguage)
            return g_switchLanguageHotkeyRegistered;
        return true;
    }

    // From the settings window: a new key for action. A global one another
    // app already owns isn't kept (the old one comes back): false then.
    bool SetShortcut(Shortcuts::Action action, Shortcuts::Key key)
    {
        Shortcuts::Key before = Shortcuts::Read(action);
        Shortcuts::Write(action, key);
        if (action == Shortcuts::Action::TakeRight || action == Shortcuts::Action::Keep)
        {
            LanguageState::PublishBarKeys();
            return true;
        }
        RegisterHotkeys();
        if (ShortcutWorks(action))
            return true;
        Shortcuts::Write(action, before);
        RegisterHotkeys();
        return false;
    }

    void PauseHotkeys(bool pause)
    {
        RegisterHotkeys(pause);
    }

    // The app the menu's "Turn off in ..." entry is for, while it's open.
    std::optional<AppExclusions::App> g_menuLastApp;
    HINSTANCE g_instance = nullptr;
    // Signaled by the registry when the "Excluded apps" list changes.
    HANDLE g_exclusionsChanged = nullptr;

    // "Version 1.2.3.4" - in the menu and the tooltip, so the user
    // can tell whether it has the newest.
    // The diagnostics build says so; a build without a version is "dev".
    std::wstring VersionText()
    {
        constexpr char version[] = PI_VERSION;
        std::wstring text = sizeof(version) > 1 ? L"Version " + std::wstring(version, version + sizeof(version) - 1)
                                                : std::wstring(Pick(L"Development build", L"Entwicklungsversion"));
        if (Diagnostics::IsAvailableInThisBuild())
            text += Pick(L" (diagnostics)", L" (Diagnose)");
        return text;
    }

    VOID CALLBACK PostExclusionsChanged(PVOID window, BOOLEAN)
    {
        PostMessageW(static_cast<HWND>(window), kExclusionsChangedMessage, 0, 0);
    }

    // The text service only sees the list the tray published (see
    // app_exclusions.h), so a change made outside the tray - regedit,
    // e2e_typing.ps1 - is published too: the registry signals the event, a
    // thread-pool wait posts kExclusionsChangedMessage, and the window
    // re-arms the notification and publishes.
    void WatchExclusions(HWND hwnd)
    {
        g_exclusionsChanged = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE wait = nullptr;
        if (g_exclusionsChanged != nullptr && AppExclusions::NotifyOnChange(g_exclusionsChanged))
        {
            RegisterWaitForSingleObject(&wait, g_exclusionsChanged, PostExclusionsChanged, hwnd,
                INFINITE, WT_EXECUTEDEFAULT);
        }
    }

    // The learned-words folder's change notification (learned_words_file.h)
    // and its thread-pool wait - one-shot: the handle stays signaled until
    // FindNextChangeNotification, so the window re-arms both after each
    // change.
    HANDLE g_learnedWordsChanged = nullptr;
    HANDLE g_learnedWordsWait = nullptr;

    VOID CALLBACK PostLearnedWordsChanged(PVOID window, BOOLEAN)
    {
        PostMessageW(static_cast<HWND>(window), kLearnedWordsChangedMessage, 0, 0);
    }

    void ArmLearnedWordsWait(HWND hwnd)
    {
        if (g_learnedWordsWait != nullptr)
        {
            UnregisterWait(g_learnedWordsWait);
            g_learnedWordsWait = nullptr;
        }
        if (g_learnedWordsChanged != nullptr)
        {
            RegisterWaitForSingleObject(&g_learnedWordsWait, g_learnedWordsChanged, PostLearnedWordsChanged, hwnd,
                INFINITE, WT_EXECUTEONLYONCE);
        }
    }

    // Every text service re-reads the learned words when the version in
    // shared memory changes (LanguageState::LearnedWordsVersion) - the tray
    // bumps it on any change to the file: a word learned in an app, one
    // forgotten in this menu, a test restoring it, an edit by hand. A
    // packaged app can't be relied on to watch the real file itself.
    void WatchLearnedWords(HWND hwnd)
    {
        LearnedWordsFile::EnsureFile();
        g_learnedWordsChanged = LearnedWordsFile::WatchChanges();
        ArmLearnedWordsWait(hwnd);
        LanguageState::PublishLearnedWordsChanged();
    }

    // A word counts as learned after LearnedWords::kTimesToLearn keeps. When
    // that count was raised, words learned under the lower one would quietly
    // be corrected again; once per user, they're kept up to the new count.
    // The registry remembers which count the file was last brought up to.
    void KeepWordsLearnedUnderEarlierRule()
    {
        constexpr wchar_t kRuleValue[] = L"LearnedWordsRule";
        DWORD rule = 0;
        DWORD size = sizeof(rule);
        if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kRuleValue, RRF_RT_REG_DWORD, nullptr, &rule, &size) !=
            ERROR_SUCCESS)
            rule = LearnedWords::kTimesToLearnBefore;
        if (static_cast<int>(rule) >= LearnedWords::kTimesToLearn)
            return;
        LearnedWords learned;
        learned.Parse(LearnedWordsFile::Read());
        if (learned.KeepLearnedFrom(static_cast<int>(rule)) > 0 && !LearnedWordsFile::Write(learned.Serialize()))
            return; // tried again at the next start
        DWORD now = LearnedWords::kTimesToLearn;
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kRuleValue, REG_DWORD, &now, sizeof(now));
    }

    void OnLearnedWordsChanged(HWND hwnd)
    {
        if (g_learnedWordsChanged != nullptr && !FindNextChangeNotification(g_learnedWordsChanged))
        {
            FindCloseChangeNotification(g_learnedWordsChanged);
            g_learnedWordsChanged = nullptr;
        }
        // Deleted (or never there)? The text service only appends to an
        // existing file - see learned_words_file.h.
        LearnedWordsFile::EnsureFile();
        if (g_learnedWordsChanged == nullptr)
            g_learnedWordsChanged = LearnedWordsFile::WatchChanges();
        ArmLearnedWordsWait(hwnd);
        LanguageState::PublishLearnedWordsChanged();
    }

    const wchar_t *LanguageName(LanguageState::Language language)
    {
        return TrayLanguages::Name(language);
    }

    // Menu label with the shortcut right-aligned (the "\t" convention), or
    // a note that another app has taken it.
    std::wstring WithShortcut(const wchar_t *label, Shortcuts::Action action, bool registered)
    {
        std::wstring shortcut = ShortcutLabel(action);
        if (!registered)
            shortcut += Pick(L" (in use by another app)", L" (von einer anderen App belegt)");
        return std::wstring(label) + L"\t" + shortcut;
    }

    // The icon (src/tray/tray_icon.cpp) drawn for the taskbar's current
    // size, light/dark theme and the on/off state, plus the tooltip.
    // Called whenever any of those may have changed.
    void UpdateTrayIcon()
    {
        bool enabled = LanguageState::IsEnabledSetting();
        HICON icon = TrayIcon::Create(TrayIcon::NotificationAreaIconSize(),
            TrayIcon::TaskbarUsesLightTheme() ? TrayIcon::Style::LightTaskbar : TrayIcon::Style::DarkTaskbar,
            enabled);
        if (icon != nullptr)
            g_notifyIconData.hIcon = icon;

        std::wstring tip = std::wstring(Product::kDisplayName) + L" \x2014 " + LanguageName(LanguageState::Read());
        if (!enabled)
            tip += Pick(L" (off)", L" (aus)");
        tip += wchar_t(0x000A) + VersionText();
        wcsncpy_s(g_notifyIconData.szTip, tip.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &g_notifyIconData);

        if (icon != nullptr)
        {
            if (g_icon != nullptr)
                DestroyIcon(g_icon);
            g_icon = icon;
        }
    }

    // Shared by the menu and the shortcuts. Returns the new state.
    bool ToggleEnabled()
    {
        bool enabled = !LanguageState::IsEnabledSetting();
        LanguageState::WriteEnabled(enabled);
        UpdateTrayIcon();
        return enabled;
    }

    LanguageState::Language SetLanguage(LanguageState::Language language)
    {
        // Choosing a language means writing in it.
        unsigned written = LanguageState::LanguagesSetting();
        if ((written & LanguageState::Bit(language)) == 0)
            LanguageState::WriteLanguages(written | LanguageState::Bit(language));
        LanguageState::Write(language);
        UpdateTrayIcon();
        return language;
    }

    // Ticks or unticks a language the user writes in. The last one stays;
    // when the selected one goes, the first one left is selected.
    void ToggleWritten(LanguageState::Language language)
    {
        unsigned written = LanguageState::LanguagesSetting() ^ LanguageState::Bit(language);
        if (written == 0)
            return;
        LanguageState::WriteLanguages(written);
        if ((written & LanguageState::Bit(LanguageState::Read())) == 0)
            SetLanguage(TrayLanguages::Written().front());
    }

    // Menus treat "&" as an accelerator marker.
    std::wstring MenuText(const std::wstring &text)
    {
        std::wstring escaped;
        for (wchar_t c : text)
        {
            escaped += c;
            if (c == L'&')
                escaped += L'&';
        }
        return escaped;
    }

    // The menu's entry for the last app: flips it, confirms it on screen
    // like the shortcuts do. The settings window's list just ticks the box.
    void ToggleExcluded(const AppExclusions::App &app)
    {
        bool exclude = !AppExclusions::IsExcluded(app.exe);
        AppExclusions::SetExcluded(app, exclude);
        g_osd.Show((exclude ? Pick(L"Autocorrect off in ", L"Autokorrektur aus in ")
                            : Pick(L"Autocorrect on in ", L"Autokorrektur an in ")) + app.displayName);
    }

    void SetExcluded(const AppExclusions::App &app, bool excluded)
    {
        AppExclusions::SetExcluded(app, excluded);
    }

    // The learned words, newest first, one entry per word: forgetting takes
    // every casing ("haus" and "Haus" kept separately), so they're listed
    // once.
    std::vector<std::wstring> LearnedWordList()
    {
        LearnedWords learned;
        learned.Parse(LearnedWordsFile::Read());
        std::vector<std::wstring> words;
        auto lower = [](std::wstring text)
        {
            for (auto &c : text)
                c = static_cast<wchar_t>(std::towlower(c));
            return text;
        };
        for (auto it = learned.Entries().rbegin(); it != learned.Entries().rend(); ++it)
        {
            // Kept only once so far: not learned yet.
            if (it->timesKept < LearnedWords::kTimesToLearn)
                continue;
            bool listed = std::any_of(words.begin(), words.end(),
                [&](const std::wstring &word) { return lower(word) == lower(it->word); });
            if (!listed)
                words.push_back(it->word);
        }
        return words;
    }

    void ForgetWords(const std::vector<std::wstring> &words)
    {
        if (words.empty())
            return;
        LearnedWords learned;
        learned.Parse(LearnedWordsFile::Read());
        for (const std::wstring &word : words)
            learned.Remove(word);
        if (!LearnedWordsFile::Write(learned.Serialize()))
            return;
        g_osd.Show(words.size() == 1 ? Pick(L"Forgotten: ", L"Vergessen: ") + words[0]
            : Pick(L"Forgotten: ", L"Vergessen: ") + std::to_wstring(words.size()) + Pick(L" words", L" W\x00F6rter"));
    }

    // A question is asked over the settings window when it's in front.
    HWND DialogOwner(HWND hwnd)
    {
        HWND front = GetForegroundWindow();
        DWORD process = 0;
        GetWindowThreadProcessId(front, &process);
        return front != nullptr && process == GetCurrentProcessId() ? front : hwnd;
    }

    void ForgetAllWords(HWND hwnd)
    {
        size_t count = LearnedWordList().size();
        std::wstring question = TrayText::German()
            ? L"Alle " + std::to_wstring(count) + (count == 1 ? L" gelernte Wort vergessen?" : L" gelernten W\x00F6rter vergessen?") +
                L"\n\nSie werden dann wieder korrigiert wie jedes Wort, das das W\x00F6rterbuch nicht kennt."
            : L"Forget all " + std::to_wstring(count) + (count == 1 ? L" learned word?" : L" learned words?") +
                L"\n\nThey'll be corrected again like any word the dictionary doesn't know.";
        if (MessageBoxW(DialogOwner(hwnd), question.c_str(), Product::kDisplayName,
                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
            return;
        if (LearnedWordsFile::Write(""))
            g_osd.Show(Pick(L"Learned words forgotten", L"Gelernte W\x00F6rter vergessen"));
    }

    void ToggleDiagnostics()
    {
        bool on = !Diagnostics::IsEnabledSetting();
        if (!on)
            Diagnostics::Record(L"-", L"off");
        Diagnostics::SetEnabled(on);
        if (on)
            Diagnostics::Record(L"-", L"on");
    }

    void OpenDiagnosticsFile(bool inExplorer)
    {
        std::wstring path = Diagnostics::EnsureFile();
        if (path.empty())
            return;
        if (inExplorer)
            ShellExecuteW(nullptr, nullptr, L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        else
            ShellExecuteW(nullptr, nullptr, L"notepad.exe", (L"\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    }

    void ClearDiagnosticsFile(HWND hwnd)
    {
        if (MessageBoxW(DialogOwner(hwnd), Pick(L"Empty the diagnostics file?", L"Die Diagnosedatei leeren?"), Product::kDisplayName,
            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
        {
            return;
        }
        Diagnostics::Clear();
        Diagnostics::Record(L"-", L"cleared");
    }

    std::wstring ReadSettingString(const wchar_t *name)
    {
        wchar_t value[1024] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
            return L"";
        return value;
    }

    void WriteSettingString(const wchar_t *name, const std::wstring &value)
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE,
                nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
            static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }

    bool IsGermanUi()
    {
        return TrayText::German();
    }

    ULONGLONG ReadInstalledAt()
    {
        ULONGLONG value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kInstalledAtValue, RRF_RT_REG_QWORD, nullptr, &value, &size) !=
            ERROR_SUCCESS)
        {
            return 0;
        }
        return value;
    }

    // At the first start: when the install happened, so apps open since
    // before it can be named (StaleApps::FindNotYetActive). The creation time
    // of the registered file, not now: the first start may come later, at the
    // next sign-in, after apps that already got the text service. Before the
    // language is saved: a saved one marks a user from before this existed.
    void NoteInstallTime()
    {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, REG_OPTION_NON_VOLATILE,
                KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        {
            return;
        }
        if (RegQueryValueExW(key, kInstalledAtValue, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
        {
            bool usedBefore = RegQueryValueExW(key, L"Language", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
            ULONGLONG at = 0;
            if (!usedBefore)
            {
                FILETIME now{};
                GetSystemTimeAsFileTime(&now);
                ULONGLONG nowTicks = (static_cast<ULONGLONG>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
                at = StaleApps::RegisteredSince();
                if (at == 0 || at > nowTicks)
                    at = nowTicks;
            }
            RegSetValueExW(key, kInstalledAtValue, 0, REG_QWORD, reinterpret_cast<const BYTE *>(&at), sizeof(at));
        }
        RegCloseKey(key);
    }

    // The yellow dot in front of the menu's line about the star, as large
    // as a check mark. The caller deletes it.
    HBITMAP MakeYellowDot(UINT dpi)
    {
        int width = GetSystemMetricsForDpi(SM_CXMENUCHECK, dpi);
        int height = GetSystemMetricsForDpi(SM_CYMENUCHECK, dpi);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap == nullptr)
            return nullptr;
        // Menus want premultiplied alpha, top row first.
        Gdiplus::Bitmap target(width, height, width * 4, PixelFormat32bppPARGB, static_cast<BYTE *>(bits));
        Gdiplus::Graphics graphics(&target);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        float size = MulDiv(10, dpi, 96) * 1.0f;
        Gdiplus::SolidBrush yellow(Gdiplus::Color(255, 255, 193, 7));
        graphics.FillEllipse(&yellow, (width - size) / 2, (height - size) / 2, size, size);
        graphics.Flush(Gdiplus::FlushIntentionSync);
        return bitmap;
    }

    // Opens the project's page; the star is given there.
    void OpenStarPage()
    {
        std::wstring url(StarHint::kUrl, StarHint::kUrl + sizeof(StarHint::kUrl) - 1);
        ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    // The menu: what's needed often or right away. Everything else is in
    // the settings window ("Settings...").
    void ShowContextMenu(HWND hwnd)
    {
        POINT pt;
        GetCursorPos(&pt);
        bool german = IsGermanUi();

        HMENU menu = CreatePopupMenu();
        Updater::CheckSoon();
        // Apps that still run an older text service, for as long as they do.
        auto stale = StaleApps::Find();
        // One quiet gray line each, only here (never a notification): an
        // app keeps the text service it loaded until it restarts.
        if (!stale.empty())
        {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                MenuText(Pick(L"Still on the old version: ", L"Noch alte Version: ") +
                    StaleApps::JoinNames(stale, german)).c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        // Apps open since before the install, for as long as they are.
        auto notYet = StaleApps::FindNotYetActive(ReadInstalledAt());
        if (!notYet.empty())
        {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                MenuText(Pick(L"Not active yet in: ", L"Noch nicht aktiv in: ") + StaleApps::JoinNames(notYet, german)).c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        std::wstring enabledLabel = WithShortcut(Pick(L"Enabled", L"Aktiviert"), Shortcuts::Action::ToggleEnabled,
            g_toggleEnabledHotkeyRegistered);
        AppendMenuW(menu, MF_STRING | (LanguageState::IsEnabledSetting() ? MF_CHECKED : 0),
            kMenuIdEnabled, enabledLabel.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        // The languages the user writes in, the one of this Windows first;
        // the language shortcut goes round them, so each shows it.
        LanguageState::Language current = LanguageState::Read();
        for (LanguageState::Language language : TrayLanguages::Written())
        {
            UINT id = kMenuIdSelectBase + static_cast<UINT>(language);
            std::wstring label = WithShortcut(LanguageName(language), Shortcuts::Action::SwitchLanguage, g_switchLanguageHotkeyRegistered);
            AppendMenuW(menu, MF_STRING | (current == language ? MF_CHECKED : 0), id, label.c_str());
        }
        AppendMenuW(menu, MF_STRING | (LanguageState::IsAutoDetectSetting() ? MF_CHECKED : 0), kMenuIdAutoDetect,
            Pick(L"Detect the language", L"Sprache automatisch erkennen"));
        // One click for the app the user was just in.
        g_menuLastApp = OpenApps::LastApp();
        if (g_menuLastApp)
        {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            bool excluded = AppExclusions::IsExcluded(g_menuLastApp->exe);
            std::wstring label = german
                ? L"In " + g_menuLastApp->displayName + (excluded ? L" wieder einschalten" : L" ausschalten")
                : (excluded ? L"Turn on again in " : L"Turn off in ") + g_menuLastApp->displayName;
            AppendMenuW(menu, MF_STRING, kMenuIdLastApp, MenuText(label).c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuIdSettings, Pick(L"Settings...", L"Einstellungen..."));
        AppendMenuW(menu, MF_STRING, kMenuIdGuide, Pick(L"Quick guide", L"Kurzanleitung"));
        // After a week of use, until it's answered (common/star_hint.h).
        HBITMAP dot = nullptr;
        if (StarHintStore::IsDue(StarHintStore::Now()))
        {
            AppendMenuW(menu, MF_STRING, kMenuIdStar, Pick(L"Give a star on GitHub", L"Stern auf GitHub geben"));
            dot = MakeYellowDot(GetDpiForSystem());
            MENUITEMINFOW item{ sizeof(item) };
            item.fMask = MIIM_BITMAP;
            item.hbmpItem = dot;
            SetMenuItemInfoW(menu, kMenuIdStar, FALSE, &item);
            // The dot where the check marks are, not in a column of its own.
            MENUINFO style{ sizeof(style) };
            style.fMask = MIM_STYLE;
            style.dwStyle = MNS_CHECKORBMP;
            SetMenuInfo(menu, &style);
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, VersionText().c_str());
        AppendMenuW(menu, MF_STRING, kMenuIdExit, Pick(L"Exit", L"Beenden"));
        SetMenuDefaultItem(menu, kMenuIdSettings, FALSE);

        // SetForegroundWindow + the follow-up WM_NULL post is a documented
        // Win32 quirk: without it, the popup menu doesn't reliably close
        // when the user clicks elsewhere.
        SetForegroundWindow(hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);
        if (dot != nullptr)
            DeleteObject(dot);
    }

    void ShowSettings(HWND hwnd)
    {
        SettingsWindow::Hooks hooks;
        hooks.tray = hwnd;
        hooks.starHintDue = [] { return StarHintStore::IsDue(StarHintStore::Now()); };
        hooks.learnedWords = LearnedWordList;
        hooks.forgetWords = ForgetWords;
        hooks.setExcluded = SetExcluded;
        hooks.shortcutWorks = ShortcutWorks;
        hooks.setShortcut = SetShortcut;
        hooks.pauseHotkeys = PauseHotkeys;
        SettingsWindow::Show(g_instance, hooks);
    }

    // Any program can post this: only our own sentence is ever shown, and
    // not over and over.
    void ShowPause(WPARAM minutes)
    {
        static ULONGLONG shownAt = 0;
        ULONGLONG now = GetTickCount64();
        if (minutes < 1 || minutes > 60 || (shownAt != 0 && now - shownAt < 30 * 1000))
            return;
        shownAt = now;
        std::wstring count = std::to_wstring(minutes);
        std::wstring text = Pick(L"TapCorrect pauses here for ", L"TapCorrect macht hier ") + count +
            (minutes == 1 ? Pick(L" minute", L" Minute Pause") : Pick(L" minutes", L" Minuten Pause")) +
            Pick(L" because the app is lagging", L", weil die App gerade hakt");
        g_osd.Show(text, 4000);
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == g_pauseMessage && msg != 0)
        {
            ShowPause(wParam);
            return 0;
        }
        if (msg == g_taskbarCreatedMessage && msg != 0)
        {
            Shell_NotifyIconW(NIM_ADD, &g_notifyIconData);
            UpdateTrayIcon();
            return 0;
        }

        switch (msg)
        {
        case WM_SETTINGCHANGE: // light/dark theme ("ImmersiveColorSet"), among others
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
            UpdateTrayIcon();
            return DefWindowProcW(hwnd, msg, wParam, lParam);

        case kLearnedWordsChangedMessage:
            OnLearnedWordsChanged(hwnd);
            SettingsWindow::Refresh();
            return 0;

        case WM_TIMER:
            if (wParam == kTimerRestartAfterUpdate)
            {
                KillTimer(hwnd, kTimerRestartAfterUpdate);
                // Looked at again, not taken from the message: any program
                // can post it.
                if (Updater::NewerVersionInstalled())
                {
                    g_restartAfterExit = true;
                    DestroyWindow(hwnd);
                }
            }
            return 0;

        case kInstalledVersionMessage:
            // The installer writes its entry in several steps: each change
            // starts the wait again.
            if (Updater::NewerVersionInstalled())
                SetTimer(hwnd, kTimerRestartAfterUpdate, kRestartAfterUpdateDelayMs, nullptr);
            return 0;

        case kUpdateCheckedMessage:
            SettingsWindow::Refresh();
            return 0;

        case kExclusionsChangedMessage:
            AppExclusions::NotifyOnChange(g_exclusionsChanged);
            AppExclusions::Publish();
            SettingsWindow::Refresh();
            return 0;

        case kTrayCallbackMessage:
            // Default NOTIFYICONDATA version (we never call NIM_SETVERSION):
            // lParam is the raw mouse message itself, not packed like the
            // newer NOTIFYICON_VERSION_4 behavior.
            if (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONUP)
                ShowContextMenu(hwnd);
            return 0;

        case WM_HOTKEY:
            // Confirmed on screen: unlike the menu, a shortcut gives no
            // visual feedback of its own.
            if (wParam == kHotkeyIdToggleEnabled)
            {
                g_osd.Show(ToggleEnabled() ? Pick(L"Autocorrect on", L"Autokorrektur an")
                                           : Pick(L"Autocorrect off", L"Autokorrektur aus"));
            }
            else if (wParam == kHotkeyIdSwitchLanguage)
            {
                LanguageState::Language next = TrayLanguages::Next(LanguageState::Read());
                std::wstring text = LanguageName(SetLanguage(next));
                if (!LanguageState::IsEnabledSetting())
                    text += Pick(L" (autocorrect is off)", L" (Autokorrektur ist aus)");
                g_osd.Show(text);
            }
            SettingsWindow::Refresh();
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
            case kMenuIdAutoStart:
                LanguageState::SetAutoStartEnabled(!LanguageState::IsAutoStartEnabled());
                break;
            case kMenuIdEnabled:
                ToggleEnabled();
                break;
            case kMenuIdShowPopup:
                LanguageState::WriteShowPopup(!LanguageState::IsShowPopupSetting());
                break;
            case kMenuIdAutoDetect:
                LanguageState::WriteAutoDetect(!LanguageState::IsAutoDetectSetting());
                break;
            case kMenuIdHinglish:
                LanguageState::WriteHinglish(!LanguageState::IsHinglishSetting());
                break;
            case kMenuIdSettings:
                ShowSettings(hwnd);
                break;
            case kMenuIdLastApp:
                if (g_menuLastApp)
                    ToggleExcluded(*g_menuLastApp);
                break;
            case kMenuIdExit:
                DestroyWindow(hwnd);
                break;
            case kMenuIdGuide:
                // One page on the website: the keys and this menu. German for
                // a German Windows, English otherwise (the site still follows
                // a language picked there).
                ShellExecuteW(nullptr, L"open",
                    IsGermanUi()
                        ? L"https://tapcorrect.com/anleitung" : L"https://tapcorrect.com/en/guide",
                    nullptr, nullptr, SW_SHOWNORMAL);
                break;
            case kMenuIdStar:
                StarHintStore::SetAnswered();
                OpenStarPage();
                SettingsWindow::Refresh();
                break;
            case kMenuIdNoStar:
                StarHintStore::SetAnswered();
                SettingsWindow::Refresh();
                break;
            case kMenuIdCheckForUpdates:
                Updater::SetCheckingEnabled(!Updater::IsCheckingEnabled());
                break;
            case kMenuIdUpdateNow:
                Updater::UpdateNow(hwnd, kUpdateCheckedMessage);
                break;
            case kMenuIdForgetAll:
                ForgetAllWords(hwnd);
                break;
            case kMenuIdDiagnostics:
                ToggleDiagnostics();
                break;
            case kMenuIdDiagnosticsOpen:
                OpenDiagnosticsFile(false);
                break;
            case kMenuIdDiagnosticsFolder:
                OpenDiagnosticsFile(true);
                break;
            case kMenuIdDiagnosticsClear:
                ClearDiagnosticsFile(hwnd);
                break;
            case kMenuIdHighlightStrong:
            {
                LanguageState::Highlight highlight = LanguageState::HighlightSetting();
                highlight.strong = !highlight.strong;
                LanguageState::WriteHighlight(highlight);
                break;
            }
            case kMenuIdBarCompact:
                LanguageState::WriteBarCompact(!LanguageState::IsBarCompactSetting());
                break;
            default:
                if (LOWORD(wParam) >= kMenuIdSelectBase && LOWORD(wParam) < kMenuIdSelectBase + LanguageState::kLanguageCount)
                    SetLanguage(Languages::FromValue(LOWORD(wParam) - kMenuIdSelectBase));
                else if (LOWORD(wParam) >= kMenuIdWrittenBase && LOWORD(wParam) < kMenuIdWrittenBase + LanguageState::kLanguageCount)
                    ToggleWritten(Languages::FromValue(LOWORD(wParam) - kMenuIdWrittenBase));
                else if (LOWORD(wParam) >= kMenuIdHighlightBase &&
                         LOWORD(wParam) < kMenuIdHighlightBase + HighlightColors::kCount)
                {
                    LanguageState::Highlight highlight = LanguageState::HighlightSetting();
                    highlight.color = LOWORD(wParam) - kMenuIdHighlightBase;
                    LanguageState::WriteHighlight(highlight);
                }
                else if (LOWORD(wParam) >= kMenuIdBarThemeBase && LOWORD(wParam) < kMenuIdBarThemeBase + 3)
                {
                    LanguageState::WriteBarTheme(
                        static_cast<LanguageState::BarTheme>(LOWORD(wParam) - kMenuIdBarThemeBase));
                }
                else if (LOWORD(wParam) >= kMenuIdBarOpacityBase &&
                         LOWORD(wParam) < kMenuIdBarOpacityBase + LanguageState::kBarOpacityPresetCount)
                {
                    int index = static_cast<int>(LOWORD(wParam) - kMenuIdBarOpacityBase);
                    LanguageState::WriteBarOpacity(LanguageState::kBarOpacityPresets[index]);
                }
                break;
            }
            SettingsWindow::Refresh();
            return 0;

        case WM_DESTROY:
            RegisterHotkeys(true);
            Shell_NotifyIconW(NIM_DELETE, &g_notifyIconData);
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
    }
}

// Another program created the tray's shared objects first: nothing works
// until it's gone, which signing out and in again makes sure of.
static void ShowBlockedMessage()
{
    MessageBoxW(nullptr, TrayText::Pick(
        L"Another program is blocking the settings TapCorrect shares with your apps, so it can't start. "
        L"Sign out of Windows and in again (or restart the PC), then start TapCorrect again.",
        L"Ein anderes Programm blockiert die Einstellungen, die TapCorrect mit deinen Apps teilt, deshalb startet es "
        L"nicht. Melde dich bei Windows ab und wieder an (oder starte den PC neu) und starte TapCorrect dann noch einmal."),
        Product::kDisplayName, MB_ICONWARNING);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    // "--stale-apps <file>": writes every open app that has the text service
    // loaded, "older" or "current", and those open since before the install
    // without it, "notyet" (stale_apps.h), one per line, and exits -
    // for the sandbox test (sandbox_inside.ps1) and for a look on a real PC.
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    // The update task (update_task.h): "--install-update" is what it runs,
    // as the local system account; the installer registers it with
    // "--register-update-task" and the uninstaller removes it. Each needs
    // administrator rights and exits right away.
    if (argv != nullptr && argc == 2 && wcscmp(argv[1], L"--install-update") == 0)
    {
        LocalFree(argv);
        return Updater::InstallAsSystem();
    }
    if (argv != nullptr && argc == 2 && wcscmp(argv[1], L"--register-update-task") == 0)
    {
        LocalFree(argv);
        wchar_t path[MAX_PATH * 2] = {};
        DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
        return length > 0 && length < std::size(path) && UpdateTask::Register(path) ? 0 : 1;
    }
    if (argv != nullptr && argc == 2 && wcscmp(argv[1], L"--unregister-update-task") == 0)
    {
        LocalFree(argv);
        return UpdateTask::Unregister() ? 0 : 1;
    }
    // "--installer-tables <file>": as Inno Setup code, what the installer's
    // pages show of the app: the language table (AddLanguage calls), the
    // highlight colors (AddColor calls) and the bar's look for the preview,
    // so the installer keeps no copies. Run by the installer build.
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--installer-tables") == 0)
    {
        FILE *out = nullptr;
        bool written = false;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            fwprintf(out, L"procedure AddTapCorrectLanguages();\nbegin\n");
            for (const Languages::Info &info : Languages::kTable)
            {
                fwprintf(out, L"  AddLanguage(%d, $%02X, '%ls', '%ls', '%ls');\n", static_cast<int>(info.language),
                    static_cast<unsigned>(info.windowsLanguage), info.shortCode, info.englishName, info.germanName);
            }
            fwprintf(out, L"end;\n\nprocedure AddTapCorrectColors();\nbegin\n");
            for (const HighlightColors::Preset &preset : HighlightColors::kPresets)
            {
                fwprintf(out, L"  AddColor('%ls', '%ls', $%06X, $%06X);\n", preset.name, preset.germanName,
                    static_cast<unsigned>(preset.soft), static_cast<unsigned>(preset.strong));
            }
            auto color = [](Bar::Color c) { return static_cast<unsigned>(RGB(c.r, c.g, c.b)); };
            fwprintf(out, L"end;\n\nconst\n");
            fwprintf(out, L"  AccentColorIndex = %d;\n  DefaultColorIndex = %d;\n  DefaultColorStrong = %ls;\n",
                HighlightColors::kAccent, HighlightColors::kDefault, HighlightColors::kDefaultStrong ? L"True" : L"False");
            fwprintf(out, L"  BarBackground = $%06X;\n  BarBorder = $%06X;\n  BarText = $%06X;\n  BarDivider = $%06X;\n",
                color(Bar::kBackground), color(Bar::kBorder), color(Bar::kText), color(Bar::kDivider));
            fwprintf(out, L"  BarPointSize = %d;\n  BarPaddingX = %d;\n  BarPaddingY = %d;\n  BarMinSegmentWidth = %d;\n"
                          L"  BarMargin = %d;\n  BarCornerRadius = %d;\n",
                Bar::kPointSize, Bar::kPaddingX, Bar::kPaddingY, Bar::kMinSegmentWidth, Bar::kMargin, Bar::kCornerRadius);
            written = fclose(out) == 0;
        }
        LocalFree(argv);
        return written ? 0 : 1;
    }
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--stale-apps") == 0)
    {
        FILE *out = nullptr;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            for (const auto &holder : StaleApps::Check(ReadInstalledAt()))
            {
                const wchar_t *state = holder.older ? L"older" : holder.current ? L"current" : L"notyet";
                fwprintf(out, L"%s\t%s\t%s\n", state, holder.app.exe.c_str(), holder.app.displayName.c_str());
            }
            fclose(out);
        }
        LocalFree(argv);
        return 0;
    }
    // "--check-update <file>": fetches and checks the update manifest as the
    // update check does, writes the result (Updater::DescribeManifest) and
    // whether the update task is there, and exits - to confirm where
    // updates come from without installing one.
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--check-update") == 0)
    {
        FILE *out = nullptr;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            fwprintf(out, L"%s\n%s\n%s\n", Product::kUpdateManifestUrl, Updater::DescribeManifest().c_str(),
                UpdateTask::Describe().c_str());
            fclose(out);
        }
        LocalFree(argv);
        return 0;
    }
    // "--settings-shots <folder> [--sample-words]": every page of the
    // settings window as a picture (SettingsWindow::SaveScreenshots), and
    // exits. Changes nothing. --sample-words lists made-up learned words
    // instead of the real ones.
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--settings-shots") == 0)
    {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Gdiplus::GdiplusStartupInput gdiplusInput;
        ULONG_PTR gdiplusToken = 0;
        Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);
        SettingsWindow::Hooks hooks;
        hooks.learnedWords = LearnedWordList;
        if (argc >= 4 && wcscmp(argv[3], L"--sample-words") == 0)
        {
            hooks.learnedWords = []
            {
                return std::vector<std::wstring>{ L"Kowalski", L"gehr", L"TapCorrect", L"vllt", L"Notion", L"iPhone",
                    L"Zwischenstand", L"ggf" };
            };
        }
        bool saved = SettingsWindow::SaveScreenshots(hInstance, hooks, argv[2]);
        Gdiplus::GdiplusShutdown(gdiplusToken);
        LocalFree(argv);
        return saved ? 0 : 1;
    }
    // "--autostart": started by the entry for every user of the PC (the
    // installer's "for all users"). Nothing for a user who switched it off,
    // and never the settings window of a tray that already runs.
    bool byAutoStart = argv != nullptr && argc == 2 && wcscmp(argv[1], L"--autostart") == 0;
    if (argv != nullptr)
        LocalFree(argv);
    if (byAutoStart && !LanguageState::IsAutoStartEnabled())
        return 0;

    // Single instance only: a second launch (a second logon session, or
    // double-clicking the exe again) would just create a redundant icon -
    // harmless, but pointless. Exit quietly instead of stacking up icons.
    // A name another program took first (process_security.h) is said.
    HANDLE mutex = nullptr;
    switch (ProcessSecurity::ClaimSingleInstance(L"Local\\PredictiveInputTrayMutex", mutex))
    {
    case ProcessSecurity::Instance::First:
        break;
    case ProcessSecurity::Instance::Blocked:
        ShowBlockedMessage();
        return 0;
    default:
        // Started again (the Start menu, the exe): the running one opens
        // its settings.
        if (HWND running = byAutoStart ? nullptr : FindWindowW(Product::kTrayWindowClass, nullptr))
        {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(running, WM_COMMAND, TrayCommands::kMenuIdSettings, 0);
        }
        return 0;
    }

    // Per-monitor DPI aware, so the shortcut confirmation (Osd) is sized
    // and placed in real pixels on whichever monitor it appears, instead of
    // being bitmap-stretched (blurry) by Windows.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    g_instance = hInstance;
    const wchar_t *kClassName = Product::kTrayWindowClass;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    // A normal (just never shown) top-level window, not HWND_MESSAGE:
    // message-only windows aren't part of the regular top-level window
    // list, and Explorer's tray-icon handling doesn't reliably support
    // Shell_NotifyIcon from one - the icon silently never appears.
    HWND hwnd = CreateWindowExW(0, kClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);
    if (hwnd == nullptr)
        return 1;

    // Publish whatever was last persisted (or the defaults) as soon as we
    // start, so every already-running TIP instance picks it up right away
    // (and, for enabled/disabled, so it starts working at all - TIP
    // instances treat "tray not running" as inactive regardless of what
    // was last published before the tray exited).
    LanguageState::PublishBarKeys();
    LanguageState::RemoveDoubleAutoStart();
    StarHintStore::NoteStart(StarHintStore::Now());
    NoteInstallTime();
    LanguageState::WriteLanguages(LanguageState::LanguagesSetting());
    // The selected language is one the user writes in: the installer may
    // have left the Windows language unticked.
    LanguageState::Language selected = LanguageState::Read();
    if ((LanguageState::LanguagesSetting() & LanguageState::Bit(selected)) == 0)
        selected = TrayLanguages::Written().front();
    LanguageState::Write(selected);
    LanguageState::WriteEnabled(LanguageState::IsEnabledSetting());
    LanguageState::WriteShowPopup(LanguageState::IsShowPopupSetting());
    LanguageState::WriteAutoDetect(LanguageState::IsAutoDetectSetting());
    LanguageState::WriteHighlight(LanguageState::HighlightSetting());
    // The diagnostics file, when it's on (common/diagnostics.h): only the
    // tray creates it, so it exists before any text service writes. The
    // build without diagnostics says so in shared memory.
    if (!Diagnostics::IsAvailableInThisBuild())
        LanguageState::MarkDiagnosticsUnavailable();
    else
    {
        if (Diagnostics::IsEnabledSetting())
            Diagnostics::EnsureFile();
        LanguageState::WriteDiagnostics(Diagnostics::IsEnabledSetting());
    }
    // First run: terminals, code editors and password managers start out
    // excluded (see app_exclusions.cpp).
    AppExclusions::EnsureDefaults();
    AppExclusions::Publish();
    // The shared state is someone else's: the text services don't use it
    // (they stay off), and this tray can't change it.
    if (ProcessSecurity::Squatted())
    {
        ShowBlockedMessage();
        DestroyWindow(hwnd);
        ReleaseMutex(mutex);
        CloseHandle(mutex);
        return 0;
    }
    WatchExclusions(hwnd);
    OpenApps::StartTrackingLastApp();
    // The learned-words file exists from the start (only the tray creates
    // it), and its changes are published (learned_words_file.h).
    LearnedWordsFile::EnsureFile();
    KeepWordsLearnedUnderEarlierRule();
    WatchLearnedWords(hwnd);

    g_notifyIconData.cbSize = sizeof(g_notifyIconData);
    g_notifyIconData.hWnd = hwnd;
    g_notifyIconData.uID = kIconId;
    g_notifyIconData.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_notifyIconData.uCallbackMessage = kTrayCallbackMessage;
    // The icon is drawn, not loaded (resource 101 is only the .exe's own
    // icon) - see tray_icon.h.
    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr);
    g_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    UpdateTrayIcon(); // draws it first; the NIM_MODIFY inside fails harmlessly before NIM_ADD
    Shell_NotifyIconW(NIM_ADD, &g_notifyIconData);

    g_trayWindow = hwnd;
    RegisterHotkeys();
    g_pauseMessage = RegisterWindowMessageW(Product::kPauseMessage);
    // From Store apps too, which run with fewer rights than the tray.
    ChangeWindowMessageFilterEx(hwnd, g_pauseMessage, MSGFLT_ALLOW, nullptr);

    Updater::StartChecking(hwnd, kUpdateCheckedMessage);
    Updater::WatchInstalledVersion(hwnd, kInstalledVersionMessage);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        if (SettingsWindow::HandleDialogMessage(&msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_icon != nullptr)
        DestroyIcon(g_icon);
    Gdiplus::GdiplusShutdown(gdiplusToken);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    // The update task installed a newer version: the new copy at this
    // path takes over, as this user, once this one has let go of its
    // single-instance name and its icon.
    if (g_restartAfterExit)
    {
        wchar_t path[MAX_PATH * 2] = {};
        DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
        if (length > 0 && length < std::size(path))
        {
            std::wstring commandLine = L"\"" + std::wstring(path) + L"\"";
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            PROCESS_INFORMATION process{};
            if (CreateProcessW(path, commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
            {
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
            }
        }
    }
    return 0;
}
