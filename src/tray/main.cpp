// PredictiveInputTray.exe - the only UI for choosing English vs German.
// Deliberately not part of PredictiveInputTIP.dll:
// the DLL has no independent lifetime of its own (it's loaded reactively
// into whichever host process currently has focus), so it can't own a
// persistent taskbar icon. This is a small standalone process whose only
// job is showing that icon, its right-click menu and the global shortcuts
// (Ctrl+Shift+Q on/off, Ctrl+Shift+W language), the "Excluded apps" and
// "Learned words" lists, and publishing the choices via
// LanguageState/AppExclusions for every TIP instance to read.
#include "../common/app_exclusions.h"
#include "../common/language_state.h"
#include "../common/product.h"
#include "../common/highlight_colors.h"
#include "../common/learned_words_file.h"
#include "../common/diagnostics.h"
#include "../common/process_security.h"
#include "../prediction/learned_words.h"
#include "../prediction/utf8.h"
#include "business.h"
#include "open_apps.h"
#include "osd.h"
#include "stale_apps.h"
#include "tray_icon.h"
#include "updater.h"

#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cwctype>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    constexpr UINT kTrayCallbackMessage = WM_APP + 1;
    // The "Excluded apps" list changed in the registry (WatchExclusions).
    constexpr UINT kExclusionsChangedMessage = WM_APP + 2;
    // The learned-words file changed (WatchLearnedWords).
    constexpr UINT kLearnedWordsChangedMessage = WM_APP + 3;
    // Updater: a new version turned up; its download is done.
    constexpr UINT kUpdateFoundMessage = WM_APP + 4;
    constexpr UINT kUpdateDownloadedMessage = WM_APP + 5;
    // "Update now": what the check found (Updater::UpdateNowResult).
    constexpr UINT kUpdateNowResultMessage = WM_APP + 6;
    constexpr UINT kIconId = 1;
    // A while after the first start of a new version: which open apps still
    // run the old text service (stale_apps.h).
    constexpr UINT_PTR kTimerRestartNotice = 1;
    // A while after start on a company PC without a business licence: the
    // one notice about it (business.h), after the restart notice's turn.
    constexpr UINT_PTR kTimerBusinessNotice = 2;
    constexpr UINT kBusinessNoticeDelayMs = 25000;
    constexpr UINT kRestartNoticeDelayMs = 10000;
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    // The version the restart notice was last considered for, and the apps
    // it named (empty: none needed one) - so it comes once per update, and a
    // test (sandbox_inside.ps1) can see what it said.
    constexpr wchar_t kRestartNoticeVersionValue[] = L"RestartNoticeVersion";
    constexpr wchar_t kRestartNoticeAppsValue[] = L"RestartNoticeApps";

    constexpr UINT kMenuIdEnglish = 1001;
    constexpr UINT kMenuIdGerman = 1002;
    constexpr UINT kMenuIdAutoStart = 1003;
    constexpr UINT kMenuIdExit = 1004;
    constexpr UINT kMenuIdEnabled = 1005;
    constexpr UINT kMenuIdShowPopup = 1006;
    // "Highlight color": kMenuIdHighlightBase + preset index, and soft/strong.
    constexpr UINT kMenuIdHighlightBase = 1100;
    constexpr UINT kMenuIdHighlightStrong = 1099;
    // "Excluded apps" entries: kMenuIdAppBase + index into g_menuApps.
    constexpr UINT kMenuIdAppBase = 2000;
    constexpr UINT kMaxMenuApps = 500;
    // "Learned words" entries: kMenuIdWordBase + index into g_menuWords.
    constexpr UINT kMenuIdWordBase = 3000;
    constexpr UINT kMaxMenuWords = 1000;
    constexpr UINT kMenuIdForgetAll = 1007;
    constexpr UINT kMenuIdInstallUpdate = 1008;
    constexpr UINT kMenuIdCheckForUpdates = 1009;
    constexpr UINT kMenuIdUpdateNow = 1014;
    constexpr UINT kMenuIdBuyLicence = 1015;
    constexpr UINT kMenuIdLicensed = 1016;
    constexpr UINT kMenuIdPrivateUseBox = 1017;
    // "Diagnostics" submenu (common/diagnostics.h).
    constexpr UINT kMenuIdDiagnostics = 1010;
    constexpr UINT kMenuIdDiagnosticsOpen = 1011;
    constexpr UINT kMenuIdDiagnosticsFolder = 1012;
    constexpr UINT kMenuIdDiagnosticsClear = 1013;
    // The newest learned words are listed right in the submenu, the rest
    // under "Older".
    constexpr size_t kRecentWords = 20;

    // Global shortcuts, kept in this one place so they are easy to change. RegisterHotKey makes them take precedence over
    // every app: Ctrl+Shift+W otherwise closes the window in Chrome, Edge
    // and VS Code, and Ctrl+Shift+Q quits Firefox (accepted trade-off).
    constexpr int kHotkeyIdToggleEnabled = 1;
    constexpr int kHotkeyIdSwitchLanguage = 2;
    constexpr UINT kHotkeyModifiers = MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT;
    constexpr UINT kToggleEnabledKey = 'Q';
    constexpr UINT kSwitchLanguageKey = 'W';
    constexpr wchar_t kToggleEnabledShortcut[] = L"Ctrl+Shift+Q";
    constexpr wchar_t kSwitchLanguageShortcut[] = L"Ctrl+Shift+W";

    NOTIFYICONDATAW g_notifyIconData{};
    HICON g_icon = nullptr;
    // Sent to every top-level window when Explorer (re)creates the taskbar,
    // e.g. after Explorer restarts - the icon has to be added again.
    UINT g_taskbarCreatedMessage = 0;
    Osd g_osd;
    // Whether RegisterHotKey succeeded - another app may already own a
    // combination, in which case the menu says so instead of advertising
    // a shortcut that doesn't work.
    bool g_toggleEnabledHotkeyRegistered = false;
    bool g_switchLanguageHotkeyRegistered = false;

    // The apps behind the "Excluded apps" entries of the menu currently
    // open, by command ID (kMenuIdAppBase + index). Rebuilt on every open.
    std::vector<AppExclusions::App> g_menuApps;
    // The same for the "Learned words" entries.
    std::vector<std::wstring> g_menuWords;
    // Which of them were clicked while the menu is open: the menu stays open
    // (forgetting a few words shouldn't take reopening it each time), a
    // clicked word turns gray, a second click keeps it after all.
    // Forgotten when the menu closes.
    std::vector<bool> g_menuWordForgotten;
    // The item the mouse or the arrow keys are on (WM_MENUSELECT), and the
    // menu it's in - what a click or Enter acts on.
    UINT g_menuSelectedId = 0;
    HMENU g_menuSelectedIn = nullptr;
    // Signaled by the registry when the "Excluded apps" list changes.
    HANDLE g_exclusionsChanged = nullptr;

    // "Version 1.2.3.4" - in the menu and the tooltip, so the user
    // can tell whether it has the newest.
    // The diagnostics build says so; a build without a version is "dev".
    std::wstring VersionText()
    {
        constexpr char version[] = PI_VERSION;
        std::wstring text = sizeof(version) > 1 ? L"Version " + std::wstring(version, version + sizeof(version) - 1)
                                                : std::wstring(L"Development build");
        if (Diagnostics::IsAvailableInThisBuild())
            text += L" (diagnostics)";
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
        return language == LanguageState::Language::German ? L"German" : L"English";
    }

    // Menu label with the shortcut right-aligned (the "\t" convention), or
    // a note that another app has taken it.
    std::wstring WithShortcut(const wchar_t *label, const wchar_t *shortcut, bool registered)
    {
        return std::wstring(label) + L"\t" + (registered ? std::wstring(shortcut) : std::wstring(shortcut) + L" (in use by another app)");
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

        const wchar_t *langName =
            LanguageState::Read() == LanguageState::Language::German ? L"German" : L"English";
        std::wstring tip = std::wstring(Product::kDisplayName) + L" \x2014 " + langName;
        if (!enabled)
            tip += L" (disabled)";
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
        LanguageState::Write(language);
        UpdateTrayIcon();
        return language;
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

    // "Excluded apps" submenu: a one-click entry for the app the user was
    // last in, every open app (checked = excluded), and the excluded apps
    // that aren't open in a submenu of their own.
    HMENU BuildExcludedAppsMenu()
    {
        g_menuApps.clear();
        std::vector<AppExclusions::App> excluded = AppExclusions::List();
        auto isExcluded = [&](const std::wstring &exe)
        {
            return std::any_of(excluded.begin(), excluded.end(),
                [&](const AppExclusions::App &app) { return app.exe == exe; });
        };
        auto commandFor = [](const AppExclusions::App &app)
        {
            g_menuApps.push_back(app);
            return kMenuIdAppBase + static_cast<UINT>(g_menuApps.size() - 1);
        };

        HMENU menu = CreatePopupMenu();
        if (auto last = OpenApps::LastApp())
        {
            std::wstring label = (isExcluded(last->exe) ? L"Include again: " : L"Exclude: ") + last->displayName;
            AppendMenuW(menu, MF_STRING, commandFor(*last), MenuText(label).c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }

        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Open apps (checked = excluded)");
        std::vector<AppExclusions::App> open = OpenApps::List();
        for (const auto &app : open)
        {
            if (g_menuApps.size() >= kMaxMenuApps)
                break;
            AppendMenuW(menu, MF_STRING | (isExcluded(app.exe) ? MF_CHECKED : 0), commandFor(app),
                MenuText(app.displayName).c_str());
        }

        HMENU notOpen = CreatePopupMenu();
        int notOpenCount = 0;
        for (const auto &app : excluded)
        {
            bool isOpen = std::any_of(open.begin(), open.end(),
                [&](const AppExclusions::App &o) { return o.exe == app.exe; });
            if (isOpen || g_menuApps.size() >= kMaxMenuApps)
                continue;
            AppendMenuW(notOpen, MF_STRING | MF_CHECKED, commandFor(app), MenuText(app.displayName).c_str());
            ++notOpenCount;
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (notOpenCount > 0)
        {
            std::wstring label = L"Excluded, not open (" + std::to_wstring(notOpenCount) + L")";
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(notOpen), label.c_str());
        }
        else
        {
            DestroyMenu(notOpen);
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No other excluded apps");
        }
        return menu;
    }

    // Shared by every "Excluded apps" entry: flips the app, confirms it on
    // screen like the shortcuts do.
    void ToggleExcluded(const AppExclusions::App &app)
    {
        bool exclude = !AppExclusions::IsExcluded(app.exe);
        AppExclusions::SetExcluded(app, exclude);
        g_osd.Show((exclude ? L"Autocorrect off in " : L"Autocorrect on in ") + app.displayName);
    }

    // "Learned words" submenu: the words
    // the text service learned (src/prediction/learned_words.h), newest
    // first, each with a close mark - a click forgets it - and "Forget
    // all...". Empty, it says how a word gets learned. Returns the number
    // of words for the parent menu's label.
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

    HMENU BuildLearnedWordsMenu(size_t &wordCount)
    {
        g_menuWords.clear();
        std::vector<std::wstring> words = LearnedWordList();
        wordCount = words.size();

        HMENU menu = CreatePopupMenu();
        if (words.empty())
        {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"No learned words yet");
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Keep a word twice (Backspace after a correction),");
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"or type a new word 3 times");
            return menu;
        }

        auto append = [&](HMENU target, const std::wstring &word)
        {
            if (g_menuWords.size() >= kMaxMenuWords)
                return;
            UINT id = kMenuIdWordBase + static_cast<UINT>(g_menuWords.size());
            g_menuWords.push_back(word);
            AppendMenuW(target, MF_STRING, id, MenuText(word).c_str());
            MENUITEMINFOW item{};
            item.cbSize = sizeof(item);
            item.fMask = MIIM_BITMAP;
            item.hbmpItem = HBMMENU_POPUP_CLOSE;
            SetMenuItemInfoW(target, id, FALSE, &item);
        };

        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Click words to forget them");
        for (size_t i = 0; i < words.size() && i < kRecentWords; ++i)
            append(menu, words[i]);
        if (words.size() > kRecentWords)
        {
            HMENU older = CreatePopupMenu();
            for (size_t i = kRecentWords; i < words.size(); ++i)
                append(older, words[i]);
            std::wstring label = L"Older (" + std::to_wstring(words.size() - kRecentWords) + L")";
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(older), label.c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuIdForgetAll, L"Forget all...");
        return menu;
    }

    // A click (or Enter) on a learned word, caught before the menu would
    // close: the word is marked and the menu stays open.
    bool IsWordItem(UINT id)
    {
        return id >= kMenuIdWordBase && id - kMenuIdWordBase < g_menuWords.size();
    }

    BOOL CALLBACK InvalidateMenuWindow(HWND window, LPARAM)
    {
        wchar_t className[16] = {};
        GetClassNameW(window, className, 16);
        if (wcscmp(className, L"#32768") == 0)
            InvalidateRect(window, nullptr, TRUE);
        return TRUE;
    }

    void ToggleForgottenMark(UINT id)
    {
        size_t index = id - kMenuIdWordBase;
        bool forgotten = !g_menuWordForgotten[index];
        g_menuWordForgotten[index] = forgotten;
        // Gray with the restore mark: forgotten when the menu closes; the
        // close mark again: kept. (A plain menu has no strike-through, and
        // longer text wouldn't fit the menu's width once it's open.)
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_STATE | MIIM_BITMAP;
        item.fState = forgotten ? MFS_GRAYED : MFS_ENABLED;
        item.hbmpItem = forgotten ? HBMMENU_POPUP_RESTORE : HBMMENU_POPUP_CLOSE;
        SetMenuItemInfoW(g_menuSelectedIn, id, FALSE, &item);
        EnumThreadWindows(GetCurrentThreadId(), InvalidateMenuWindow, 0);
    }

    LRESULT CALLBACK MenuFilterProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == MSGF_MENU && g_menuSelectedIn != nullptr && IsWordItem(g_menuSelectedId))
        {
            const MSG *msg = reinterpret_cast<const MSG *>(lParam);
            bool key = msg->message == WM_KEYDOWN && (msg->wParam == VK_RETURN || msg->wParam == VK_SPACE);
            bool click = false;
            if (msg->message == WM_LBUTTONUP)
            {
                // Only on the menu itself - a click elsewhere closes it, as always.
                wchar_t className[16] = {};
                GetClassNameW(WindowFromPoint(msg->pt), className, 16);
                click = wcscmp(className, L"#32768") == 0;
            }
            if (click || key)
            {
                ToggleForgottenMark(g_menuSelectedId);
                return TRUE; // eaten: the menu doesn't run the command and stays open
            }
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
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
        g_osd.Show(words.size() == 1 ? L"Forgotten: " + words[0]
            : L"Forgotten: " + std::to_wstring(words.size()) + L" words");
    }

    void ForgetWord(const std::wstring &word)
    {
        LearnedWords learned;
        learned.Parse(LearnedWordsFile::Read());
        learned.Remove(word);
        if (LearnedWordsFile::Write(learned.Serialize()))
            g_osd.Show(L"Forgotten: " + word);
    }

    void ForgetAllWords(HWND hwnd)
    {
        size_t count = LearnedWordList().size();
        std::wstring question = L"Forget all " + std::to_wstring(count) + (count == 1 ? L" learned word?" : L" learned words?") +
            L"\n\nThey'll be corrected again like any word the dictionary doesn't know.";
        if (MessageBoxW(hwnd, question.c_str(), Product::kDisplayName, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
            return;
        if (LearnedWordsFile::Write(""))
            g_osd.Show(L"Learned words forgotten");
    }

    // "Highlight color" submenu: the color of the suggestion Space will
    // apply (radio items), and whether it's a soft tint or the full color.
    // Takes effect in every app on the next keystroke.
    // A small color square for a menu item: 32-bit premultiplied ARGB with a
    // gray outline, so even white shows. The caller deletes it.
    HBITMAP CreateSwatch(COLORREF color, int size)
    {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size;
        info.bmiHeader.biHeight = -size; // top-down
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap == nullptr)
            return nullptr;
        auto *pixels = static_cast<DWORD *>(bits);
        const int inset = (std::max)(1, size / 8); // breathing room inside the menu's icon column
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                DWORD pixel = 0; // transparent
                bool inside = x >= inset && x < size - inset && y >= inset && y < size - inset;
                if (inside)
                {
                    bool edge = x == inset || x == size - inset - 1 || y == inset || y == size - inset - 1;
                    COLORREF c = edge ? RGB(128, 128, 128) : color;
                    pixel = 0xFF000000 | (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
                }
                pixels[y * size + x] = pixel;
            }
        }
        return bitmap;
    }

    // Swatch bitmaps of the menu currently open; freed once it closes.
    std::vector<HBITMAP> g_menuBitmaps;

    HMENU BuildHighlightMenu()
    {
        LanguageState::Highlight current = LanguageState::HighlightSetting();
        HMENU menu = CreatePopupMenu();
        const int swatchSize = GetSystemMetrics(SM_CYMENUCHECK);
        for (int i = 0; i < HighlightColors::kCount; ++i)
        {
            AppendMenuW(menu, MF_STRING, kMenuIdHighlightBase + i, HighlightColors::kPresets[i].name);
            // Each color as it would look with the current soft/strong choice.
            HBITMAP swatch = CreateSwatch(HighlightColors::Resolve(i, current.strong).fill, swatchSize);
            if (swatch != nullptr)
            {
                g_menuBitmaps.push_back(swatch);
                MENUITEMINFOW item{};
                item.cbSize = sizeof(item);
                item.fMask = MIIM_BITMAP;
                item.hbmpItem = swatch;
                SetMenuItemInfoW(menu, kMenuIdHighlightBase + i, FALSE, &item);
            }
        }
        int selected = (current.color >= 0 && current.color < HighlightColors::kCount) ? current.color : 0;
        CheckMenuRadioItem(menu, kMenuIdHighlightBase, kMenuIdHighlightBase + HighlightColors::kCount - 1,
            kMenuIdHighlightBase + selected, MF_BYCOMMAND);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        // White has no strong version.
        AppendMenuW(menu, MF_STRING | (current.strong ? MF_CHECKED : 0) | (selected == 0 ? MF_GRAYED : 0),
            kMenuIdHighlightStrong, L"Strong colors");
        return menu;
    }

    // A notification of the tray icon's; a click on it installs the update.
    // The local diagnostics file (common/diagnostics.h): the switch, and
    // the file itself to read or empty. Off by default; the entry says what
    // it is, since it records the words typed.
    HMENU BuildDiagnosticsMenu()
    {
        HMENU menu = CreatePopupMenu();
        bool on = Diagnostics::IsEnabledSetting();
        AppendMenuW(menu, MF_STRING | (on ? MF_CHECKED : 0), kMenuIdDiagnostics, L"Record corrections to a local file");
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Single words only, never sent anywhere");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kMenuIdDiagnosticsOpen, L"Open the file");
        AppendMenuW(menu, MF_STRING, kMenuIdDiagnosticsFolder, L"Show in Explorer");
        AppendMenuW(menu, MF_STRING, kMenuIdDiagnosticsClear, L"Clear the file...");
        return menu;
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
        if (MessageBoxW(hwnd, L"Empty the diagnostics file?", Product::kDisplayName,
            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
        {
            return;
        }
        Diagnostics::Clear();
        Diagnostics::Record(L"-", L"cleared");
    }

    // What a click on the last notification means.
    enum class Balloon
    {
        None,
        UpdateOffered,
        RestartApps,
        BusinessLicence,
    };
    Balloon g_lastBalloon = Balloon::None;

    void NotifyUpdate(const std::wstring &version)
    {
        g_lastBalloon = Balloon::UpdateOffered;
        NOTIFYICONDATAW info = g_notifyIconData;
        info.uFlags = NIF_INFO;
        wcsncpy_s(info.szInfoTitle, (std::wstring(Product::kDisplayName) + L" update").c_str(), _TRUNCATE);
        wcsncpy_s(info.szInfo, (L"Version " + version + L" is ready. Click to install.").c_str(), _TRUNCATE);
        info.dwInfoFlags = NIIF_INFO;
        Shell_NotifyIconW(NIM_MODIFY, &info);
    }

    std::wstring ThisVersion()
    {
        constexpr char version[] = PI_VERSION;
        return std::wstring(version, version + sizeof(version) - 1);
    }

    // A plain notification: a click on it does nothing (g_lastBalloon).
    void NotifyText(const std::wstring &text, DWORD icon = NIIF_INFO)
    {
        g_lastBalloon = Balloon::None;
        NOTIFYICONDATAW info = g_notifyIconData;
        info.uFlags = NIF_INFO;
        wcsncpy_s(info.szInfoTitle, Product::kDisplayName, _TRUNCATE);
        wcsncpy_s(info.szInfo, text.c_str(), _TRUNCATE);
        info.dwInfoFlags = icon;
        Shell_NotifyIconW(NIM_MODIFY, &info);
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

    // The first start of a new version (an update, or the first install):
    // the restart notice is due once, a little later.
    void ScheduleRestartNotice(HWND hwnd)
    {
        std::wstring version = ThisVersion();
        if (version.empty() || ReadSettingString(kRestartNoticeVersionValue) == version)
            return;
        SetTimer(hwnd, kTimerRestartNotice, kRestartNoticeDelayMs, nullptr);
    }

    // Once per version: open apps that still run the old text service are
    // named, so the user knows a restart of those gets them the new one (an app
    // can keep an old version for days across several updates). The menu then
    // keeps saying it for as long as it's true.
    void ShowRestartNotice()
    {
        // Not spent when it couldn't look: the next start tries again.
        if (!StaleApps::CanCheck())
            return;
        auto stale = StaleApps::Find();
        std::wstring names = StaleApps::JoinNames(stale);
        if (stale.empty())
        {
            WriteSettingString(kRestartNoticeAppsValue, names);
            WriteSettingString(kRestartNoticeVersionValue, ThisVersion());
            return;
        }
        NOTIFYICONDATAW info = g_notifyIconData;
        info.uFlags = NIF_INFO;
        wcsncpy_s(info.szInfoTitle, (std::wstring(Product::kDisplayName) + L" " + ThisVersion()).c_str(), _TRUNCATE);
        wcsncpy_s(info.szInfo,
            (L"Restart " + names + L" to use the new version there. Apps opened since the update already have it.").c_str(),
            _TRUNCATE);
        info.dwInfoFlags = NIIF_INFO;
        if (!Shell_NotifyIconW(NIM_MODIFY, &info))
            return;
        g_lastBalloon = Balloon::RestartApps;
        WriteSettingString(kRestartNoticeAppsValue, names);
        WriteSettingString(kRestartNoticeVersionValue, ThisVersion());
    }

    // Free for private use, a licence for work (COMMERCIAL.md): everyone sees
    // the private-use box in the menu until "Licensed for business use" is
    // ticked; a company PC without a licence also gets a single notice.
    bool NeedsBusinessLicence()
    {
        return Business::IsCompanyPc() && !Business::IsLicensed();
    }

    void ScheduleBusinessNotice(HWND hwnd)
    {
        if (NeedsBusinessLicence() && !Business::NoticeShown())
            SetTimer(hwnd, kTimerBusinessNotice, kBusinessNoticeDelayMs, nullptr);
    }

    void ShowBusinessNotice()
    {
        if (!NeedsBusinessLicence() || Business::NoticeShown())
            return;
        NOTIFYICONDATAW info = g_notifyIconData;
        info.uFlags = NIF_INFO;
        wcsncpy_s(info.szInfoTitle, Product::kDisplayName, _TRUNCATE);
        wcsncpy_s(info.szInfo,
            L"This PC is part of a company network. Free to try for 30 days; for work it needs a licence "
            L"(39 EUR per user and year). Click for details.", _TRUNCATE);
        info.dwInfoFlags = NIIF_INFO;
        // Not spent if it couldn't be shown: the next start tries again.
        if (!Shell_NotifyIconW(NIM_MODIFY, &info))
            return;
        g_lastBalloon = Balloon::BusinessLicence;
        Business::SetNoticeShown();
    }

    void OpenBusinessPage()
    {
        ShellExecuteW(nullptr, L"open", Product::kBusinessLicenceUrl, nullptr, nullptr, SW_SHOWNORMAL);
    }

    // The coloured box at the top of the menu for everyone without a licence:
    // the program is free for private use only, and that has to be plain to
    // see, also on PCs that don't look like a company's. Owner-drawn, since a
    // menu item has no colour of its own.
    constexpr wchar_t kPrivateUseTitle[] = L"Private use only";
    constexpr wchar_t kPrivateUseText[] = L"Work use needs a licence";

    HFONT MenuFont(UINT dpi, bool bold)
    {
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        if (!SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi))
            return nullptr;
        if (bold)
            metrics.lfMenuFont.lfWeight = FW_SEMIBOLD;
        return CreateFontIndirectW(&metrics.lfMenuFont);
    }

    int Scaled(int value, UINT dpi)
    {
        return MulDiv(value, static_cast<int>(dpi), 96);
    }

    void MeasurePrivateUseBox(HWND hwnd, MEASUREITEMSTRUCT &item)
    {
        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi == 0)
            dpi = 96;
        HDC dc = GetDC(hwnd);
        HFONT bold = MenuFont(dpi, true);
        HFONT normal = MenuFont(dpi, false);
        SIZE title{}, text{};
        HGDIOBJ old = SelectObject(dc, bold != nullptr ? bold : GetStockObject(DEFAULT_GUI_FONT));
        GetTextExtentPoint32W(dc, kPrivateUseTitle, static_cast<int>(wcslen(kPrivateUseTitle)), &title);
        SelectObject(dc, normal != nullptr ? normal : GetStockObject(DEFAULT_GUI_FONT));
        GetTextExtentPoint32W(dc, kPrivateUseText, static_cast<int>(wcslen(kPrivateUseText)), &text);
        SelectObject(dc, old);
        if (bold != nullptr)
            DeleteObject(bold);
        if (normal != nullptr)
            DeleteObject(normal);
        ReleaseDC(hwnd, dc);
        item.itemWidth = static_cast<UINT>((std::max)(title.cx, text.cx) + Scaled(28, dpi));
        item.itemHeight = static_cast<UINT>(title.cy + text.cy + Scaled(22, dpi));
    }

    void DrawPrivateUseBox(HWND hwnd, const DRAWITEMSTRUCT &item)
    {
        UINT dpi = GetDpiForWindow(hwnd);
        if (dpi == 0)
            dpi = 96;
        HDC dc = item.hDC;
        RECT whole = item.rcItem;
        FillRect(dc, &whole, GetSysColorBrush(COLOR_MENU));

        RECT box = whole;
        InflateRect(&box, -Scaled(5, dpi), -Scaled(3, dpi));
        bool selected = (item.itemState & ODS_SELECTED) != 0;
        HBRUSH fill = CreateSolidBrush(selected ? RGB(0xFF, 0xE1, 0x4D) : RGB(0xFF, 0xF1, 0xB0));
        HPEN edge = CreatePen(PS_SOLID, (std::max)(1, Scaled(1, dpi)), RGB(0xD9, 0xBB, 0x22));
        HGDIOBJ oldBrush = SelectObject(dc, fill);
        HGDIOBJ oldPen = SelectObject(dc, edge);
        int round = Scaled(8, dpi);
        RoundRect(dc, box.left, box.top, box.right, box.bottom, round, round);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(fill);
        DeleteObject(edge);

        HFONT bold = MenuFont(dpi, true);
        HFONT normal = MenuFont(dpi, false);
        int oldMode = SetBkMode(dc, TRANSPARENT);
        COLORREF oldColor = SetTextColor(dc, RGB(0x4A, 0x3A, 0x00));
        RECT text = box;
        InflateRect(&text, -Scaled(9, dpi), -Scaled(5, dpi));
        HGDIOBJ oldFont = SelectObject(dc, bold != nullptr ? bold : GetStockObject(DEFAULT_GUI_FONT));
        SIZE titleSize{};
        GetTextExtentPoint32W(dc, kPrivateUseTitle, static_cast<int>(wcslen(kPrivateUseTitle)), &titleSize);
        DrawTextW(dc, kPrivateUseTitle, -1, &text, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        text.top += titleSize.cy;
        SelectObject(dc, normal != nullptr ? normal : GetStockObject(DEFAULT_GUI_FONT));
        SetTextColor(dc, RGB(0x6B, 0x55, 0x00));
        DrawTextW(dc, kPrivateUseText, -1, &text, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, oldFont);
        SetTextColor(dc, oldColor);
        SetBkMode(dc, oldMode);
        if (bold != nullptr)
            DeleteObject(bold);
        if (normal != nullptr)
            DeleteObject(normal);
    }

    void ShowContextMenu(HWND hwnd)
    {
        POINT pt;
        GetCursorPos(&pt);

        HMENU menu = CreatePopupMenu();
        Updater::CheckSoon();
        // Apps that still run an older text service, for as long as they do.
        auto stale = StaleApps::Find();
        if (!stale.empty())
        {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                MenuText(L"Still on the old version: " + StaleApps::JoinNames(stale)).c_str());
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                stale.size() == 1 ? L"Restart it to update" : L"Restart them to update");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        if (auto version = Updater::OfferedVersion())
        {
            AppendMenuW(menu, MF_STRING, kMenuIdInstallUpdate, (L"Install update (" + *version + L")").c_str());
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        if (!Business::IsLicensed())
        {
            AppendMenuW(menu, MF_OWNERDRAW, kMenuIdPrivateUseBox, nullptr);
            AppendMenuW(menu, MF_STRING, kMenuIdBuyLicence, L"Get a licence...");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        std::wstring enabledLabel = WithShortcut(L"Enabled", kToggleEnabledShortcut, g_toggleEnabledHotkeyRegistered);
        AppendMenuW(menu, MF_STRING | (LanguageState::IsEnabledSetting() ? MF_CHECKED : 0),
            kMenuIdEnabled, enabledLabel.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        // The language shortcut toggles between the two, so both show it.
        LanguageState::Language current = LanguageState::Read();
        bool isEnglish = current == LanguageState::Language::English;
        std::wstring englishLabel = WithShortcut(L"English", kSwitchLanguageShortcut, g_switchLanguageHotkeyRegistered);
        std::wstring germanLabel = WithShortcut(L"German", kSwitchLanguageShortcut, g_switchLanguageHotkeyRegistered);
        AppendMenuW(menu, MF_STRING | (isEnglish ? MF_CHECKED : 0), kMenuIdEnglish, englishLabel.c_str());
        AppendMenuW(menu, MF_STRING | (!isEnglish ? MF_CHECKED : 0), kMenuIdGerman, germanLabel.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(BuildExcludedAppsMenu()), L"Excluded apps");
        size_t learnedCount = 0;
        HMENU learnedMenu = BuildLearnedWordsMenu(learnedCount);
        std::wstring learnedLabel = learnedCount > 0
            ? L"Learned words (" + std::to_wstring(learnedCount) + L")" : std::wstring(L"Learned words");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(learnedMenu), learnedLabel.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (LanguageState::IsAutoStartEnabled() ? MF_CHECKED : 0),
            kMenuIdAutoStart, L"Start with Windows");
        AppendMenuW(menu, MF_STRING | (LanguageState::IsShowPopupSetting() ? MF_CHECKED : 0),
            kMenuIdShowPopup, L"Show popup");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(BuildHighlightMenu()), L"Highlight color");
        if (Diagnostics::IsAvailableInThisBuild())
        {
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(BuildDiagnosticsMenu()),
                Diagnostics::IsEnabledSetting() ? L"Diagnostics (recording)" : L"Diagnostics");
        }
        if (Updater::IsAvailableInThisBuild())
        {
            AppendMenuW(menu, MF_STRING | (Updater::IsCheckingEnabled() ? MF_CHECKED : 0),
                kMenuIdCheckForUpdates, L"Check for updates");
            // Checks at once and installs a newer version right away: one
            // click, not "find, then offer".
            AppendMenuW(menu, MF_STRING, kMenuIdUpdateNow, L"Update now");
        }
        // Ticked, it takes the box and the licence line away; it stays here
        // to be undone.
        AppendMenuW(menu, MF_STRING | (Business::IsLicensed() ? MF_CHECKED : 0), kMenuIdLicensed,
            L"Licensed for business use");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, VersionText().c_str());
        AppendMenuW(menu, MF_STRING, kMenuIdExit, L"Exit");

        // SetForegroundWindow + the follow-up WM_NULL post is a documented
        // Win32 quirk: without it, the popup menu doesn't reliably close
        // when the user clicks elsewhere.
        SetForegroundWindow(hwnd);
        g_menuWordForgotten.assign(g_menuWords.size(), false);
        g_menuSelectedId = 0;
        g_menuSelectedIn = nullptr;
        HHOOK menuFilter = SetWindowsHookExW(WH_MSGFILTER, MenuFilterProc, nullptr, GetCurrentThreadId());
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        if (menuFilter != nullptr)
            UnhookWindowsHookEx(menuFilter);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        // The words marked while it was open, forgotten in one go.
        std::vector<std::wstring> forgotten;
        for (size_t i = 0; i < g_menuWords.size() && i < g_menuWordForgotten.size(); ++i)
        {
            if (g_menuWordForgotten[i])
                forgotten.push_back(g_menuWords[i]);
        }
        ForgetWords(forgotten);
        g_menuWordForgotten.clear();
        g_menuSelectedIn = nullptr;

        DestroyMenu(menu);
        for (HBITMAP bitmap : g_menuBitmaps)
            DeleteObject(bitmap);
        g_menuBitmaps.clear();
    }

    LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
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
            return 0;

        case WM_TIMER:
            if (wParam == kTimerRestartNotice)
            {
                KillTimer(hwnd, kTimerRestartNotice);
                ShowRestartNotice();
            }
            else if (wParam == kTimerBusinessNotice)
            {
                KillTimer(hwnd, kTimerBusinessNotice);
                ShowBusinessNotice();
            }
            return 0;

        case kUpdateFoundMessage:
            if (auto version = Updater::OfferedVersion())
                NotifyUpdate(*version);
            return 0;

        case kUpdateDownloadedMessage:
            // Nothing from the message itself: any program can post it.
            switch (Updater::TakeDownloadResult())
            {
            case Updater::Downloaded:
                Updater::RunDownloadedInstaller(hwnd);
                break;
            case Updater::DownloadFailed:
                MessageBoxW(hwnd, L"The update couldn't be downloaded. It stays on offer in the menu.", Product::kDisplayName, MB_ICONWARNING);
                break;
            default:
                break;
            }
            return 0;

        case kUpdateNowResultMessage:
            if (wParam == Updater::Installing)
            {
                auto version = Updater::OfferedVersion();
                NotifyText(L"Installing version " + version.value_or(L"") + L". " + Product::kDisplayName +
                    L" restarts by itself in a moment.");
            }
            else if (wParam == Updater::UpToDate)
                NotifyText(std::wstring(Product::kDisplayName) + L" is up to date (" + ThisVersion() + L").");
            else
                NotifyText(L"Couldn't check for updates. Is the PC online?", NIIF_WARNING);
            return 0;

        case kExclusionsChangedMessage:
            AppExclusions::NotifyOnChange(g_exclusionsChanged);
            AppExclusions::Publish();
            return 0;

        case kTrayCallbackMessage:
            // Default NOTIFYICONDATA version (we never call NIM_SETVERSION):
            // lParam is the raw mouse message itself, not packed like the
            // newer NOTIFYICON_VERSION_4 behavior.
            if (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONUP)
                ShowContextMenu(hwnd);
            else if (lParam == NIN_BALLOONUSERCLICK && g_lastBalloon == Balloon::UpdateOffered)
                Updater::Download(hwnd, kUpdateDownloadedMessage);
            else if (lParam == NIN_BALLOONUSERCLICK && g_lastBalloon == Balloon::RestartApps)
                ShowContextMenu(hwnd);
            else if (lParam == NIN_BALLOONUSERCLICK && g_lastBalloon == Balloon::BusinessLicence)
                OpenBusinessPage();
            // A click on an old notification later (Notification Center)
            // can't be told apart from the last one: once a balloon is gone,
            // a click does nothing rather than maybe install.
            if (lParam == NIN_BALLOONUSERCLICK || lParam == NIN_BALLOONTIMEOUT || lParam == NIN_BALLOONHIDE)
                g_lastBalloon = Balloon::None;
            return 0;

        case WM_HOTKEY:
            // Confirmed on screen: unlike the menu, a shortcut gives no
            // visual feedback of its own.
            if (wParam == kHotkeyIdToggleEnabled)
            {
                g_osd.Show(ToggleEnabled() ? L"Autocorrect on" : L"Autocorrect off");
            }
            else if (wParam == kHotkeyIdSwitchLanguage)
            {
                LanguageState::Language next = LanguageState::Read() == LanguageState::Language::German
                    ? LanguageState::Language::English : LanguageState::Language::German;
                std::wstring text = LanguageName(SetLanguage(next));
                if (!LanguageState::IsEnabledSetting())
                    text += L" (autocorrect is off)";
                g_osd.Show(text);
            }
            return 0;

        case WM_MEASUREITEM:
        {
            auto *item = reinterpret_cast<MEASUREITEMSTRUCT *>(lParam);
            if (item != nullptr && item->CtlType == ODT_MENU && item->itemID == kMenuIdPrivateUseBox)
            {
                MeasurePrivateUseBox(hwnd, *item);
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_DRAWITEM:
        {
            auto *item = reinterpret_cast<DRAWITEMSTRUCT *>(lParam);
            if (item != nullptr && item->CtlType == ODT_MENU && item->itemID == kMenuIdPrivateUseBox)
            {
                DrawPrivateUseBox(hwnd, *item);
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        case WM_MENUSELECT:
            // What a click or Enter in the open menu would act on (MenuFilterProc).
            g_menuSelectedId = (HIWORD(wParam) & MF_POPUP) ? 0 : LOWORD(wParam);
            g_menuSelectedIn = reinterpret_cast<HMENU>(lParam);
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wParam))
            {
            case kMenuIdEnglish:
                SetLanguage(LanguageState::Language::English);
                break;
            case kMenuIdGerman:
                SetLanguage(LanguageState::Language::German);
                break;
            case kMenuIdAutoStart:
                LanguageState::SetAutoStartEnabled(!LanguageState::IsAutoStartEnabled());
                break;
            case kMenuIdEnabled:
                ToggleEnabled();
                break;
            case kMenuIdShowPopup:
                LanguageState::WriteShowPopup(!LanguageState::IsShowPopupSetting());
                break;
            case kMenuIdExit:
                DestroyWindow(hwnd);
                break;
            case kMenuIdInstallUpdate:
                Updater::Download(hwnd, kUpdateDownloadedMessage);
                break;
            case kMenuIdCheckForUpdates:
                Updater::SetCheckingEnabled(!Updater::IsCheckingEnabled());
                break;
            case kMenuIdUpdateNow:
                Updater::UpdateNow(hwnd, kUpdateDownloadedMessage, kUpdateNowResultMessage);
                break;
            case kMenuIdBuyLicence:
            case kMenuIdPrivateUseBox:
                OpenBusinessPage();
                break;
            case kMenuIdLicensed:
                Business::SetLicensed(!Business::IsLicensed());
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
            default:
                if (LOWORD(wParam) >= kMenuIdAppBase && LOWORD(wParam) - kMenuIdAppBase < g_menuApps.size())
                {
                    ToggleExcluded(g_menuApps[LOWORD(wParam) - kMenuIdAppBase]);
                }
                else if (LOWORD(wParam) >= kMenuIdWordBase && LOWORD(wParam) - kMenuIdWordBase < g_menuWords.size())
                {
                    ForgetWord(g_menuWords[LOWORD(wParam) - kMenuIdWordBase]);
                }
                else if (LOWORD(wParam) >= kMenuIdHighlightBase &&
                         LOWORD(wParam) < kMenuIdHighlightBase + HighlightColors::kCount)
                {
                    LanguageState::Highlight highlight = LanguageState::HighlightSetting();
                    highlight.color = LOWORD(wParam) - kMenuIdHighlightBase;
                    LanguageState::WriteHighlight(highlight);
                }
                break;
            }
            return 0;

        case WM_DESTROY:
            UnregisterHotKey(hwnd, kHotkeyIdToggleEnabled);
            UnregisterHotKey(hwnd, kHotkeyIdSwitchLanguage);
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
    MessageBoxW(nullptr, L"Another program is blocking the settings TapCorrect shares with your apps, so it can't start. "
        L"Sign out of Windows and in again (or restart the PC), then start TapCorrect again.",
        Product::kDisplayName, MB_ICONWARNING);
}

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    // "--stale-apps <file>": writes every open app that has the text service
    // loaded, "older" or "current" (stale_apps.h), one per line, and exits -
    // for the sandbox test (sandbox_inside.ps1) and for a look on a real PC.
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--stale-apps") == 0)
    {
        FILE *out = nullptr;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            for (const auto &holder : StaleApps::Check())
            {
                fwprintf(out, L"%s\t%s\t%s\n", holder.older ? L"older" : L"current", holder.app.exe.c_str(),
                    holder.app.displayName.c_str());
            }
            fclose(out);
        }
        LocalFree(argv);
        return 0;
    }
    // "--company-pc <file>": writes "company" or "private" (business.h) and
    // exits - to see what the business-licence notice would do on a PC.
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--company-pc") == 0)
    {
        FILE *out = nullptr;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            fwprintf(out, L"%s\n", Business::IsCompanyPc() ? L"company" : L"private");
            fclose(out);
        }
        LocalFree(argv);
        return 0;
    }
    // "--check-update <file>": fetches and checks the update manifest as the
    // update check does, writes the result (Updater::DescribeManifest) and
    // exits - to confirm where updates come from without installing one.
    if (argv != nullptr && argc >= 3 && wcscmp(argv[1], L"--check-update") == 0)
    {
        FILE *out = nullptr;
        if (_wfopen_s(&out, argv[2], L"w, ccs=UTF-8") == 0 && out != nullptr)
        {
            fwprintf(out, L"%s\n%s\n", Product::kUpdateManifestUrl, Updater::DescribeManifest().c_str());
            fclose(out);
        }
        LocalFree(argv);
        return 0;
    }
    if (argv != nullptr)
        LocalFree(argv);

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
        return 0;
    }

    // Per-monitor DPI aware, so the shortcut confirmation (Osd) is sized
    // and placed in real pixels on whichever monitor it appears, instead of
    // being bitmap-stretched (blurry) by Windows.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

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
    LanguageState::Write(LanguageState::Read());
    LanguageState::WriteEnabled(LanguageState::IsEnabledSetting());
    LanguageState::WriteShowPopup(LanguageState::IsShowPopupSetting());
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

    g_toggleEnabledHotkeyRegistered =
        RegisterHotKey(hwnd, kHotkeyIdToggleEnabled, kHotkeyModifiers, kToggleEnabledKey) != FALSE;
    g_switchLanguageHotkeyRegistered =
        RegisterHotKey(hwnd, kHotkeyIdSwitchLanguage, kHotkeyModifiers, kSwitchLanguageKey) != FALSE;

    Updater::StartChecking(hwnd, kUpdateFoundMessage);
    ScheduleRestartNotice(hwnd);
    ScheduleBusinessNotice(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_icon != nullptr)
        DestroyIcon(g_icon);
    Gdiplus::GdiplusShutdown(gdiplusToken);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}
