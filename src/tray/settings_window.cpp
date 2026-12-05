#include "settings_window.h"
#include "open_apps.h"
#include "tray_commands.h"
#include "tray_text.h"
#include "updater.h"
#include "../common/diagnostics.h"
#include "../common/highlight_colors.h"
#include "../common/language_state.h"
#include "../common/product.h"

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <objidl.h>
#include <gdiplus.h>
#include <shellscalingapi.h>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using namespace TrayCommands;

namespace
{
    using TrayText::Pick;

    enum Page
    {
        kGeneral,
        kLanguage,
        kAppearance,
        kApps,
        kWords,
        kUpdates,
        kDiagnostics,
        kPageCount,
    };

    // Child control IDs (WM_COMMAND from the window's own controls).
    enum ControlId
    {
        kIdNav = 100,
        kIdEnabled,
        kIdAutoStart,
        kIdShowPopup,
        kIdGuide,
        kIdAutoDetect,
        kIdLanguage,
        kIdStrong,
        kIdApps,
        kIdWords,
        kIdForget,
        kIdForgetAll,
        kIdCheckUpdates,
        kIdUpdateNow,
        kIdInstall,
        kIdDiagnostics,
        kIdDiagnosticsOpen,
        kIdDiagnosticsFolder,
        kIdDiagnosticsClear,
        kIdSwatchBase = 200,
    };

    // Sizes in pixels at 96 DPI.
    constexpr int kClientWidth = 780;
    constexpr int kClientHeight = 520;
    constexpr int kNavWidth = 220;
    constexpr int kContentLeft = kNavWidth + 28;
    constexpr int kContentWidth = kClientWidth - kContentLeft - 28;
    constexpr int kRowHeight = 66;
    constexpr int kToggleWidth = 44;
    constexpr int kToggleHeight = 22;
    constexpr int kSwatch = 40;

    const COLORREF kNavBackground = RGB(243, 243, 243);
    const COLORREF kSecondaryText = RGB(96, 96, 104);
    const COLORREF kAccent = RGB(0, 103, 192);

    struct Placed
    {
        HWND hwnd;
        int page; // -1: every page
    };

    HWND g_window = nullptr;
    HWND g_nav = nullptr;
    HWND g_title = nullptr;
    SettingsWindow::Hooks g_hooks;
    int g_page = kGeneral;
    UINT g_dpi = 96;
    HFONT g_font = nullptr;
    HFONT g_smallFont = nullptr;
    HFONT g_titleFont = nullptr;
    HBRUSH g_whiteBrush = nullptr;
    HBRUSH g_navBrush = nullptr;
    std::vector<Placed> g_controls;
    std::vector<HWND> g_secondary; // statics drawn in the gray of secondary text

    // The controls with a state to keep current.
    HWND g_enabled, g_enabledSub, g_autoStart, g_showPopup, g_guide;
    HWND g_autoDetect, g_language, g_languageSub, g_languageNote;
    HWND g_colorLabel, g_colorName, g_strong, g_swatches[HighlightColors::kCount];
    HWND g_appsNote, g_apps;
    HWND g_wordsNote, g_words, g_wordsEmpty, g_forget, g_forgetAll;
    HWND g_checkUpdates, g_updateNow, g_install, g_version;
    HWND g_diagnostics, g_diagnosticsOpen, g_diagnosticsFolder, g_diagnosticsClear;
    // Each row's title and subtitle, for the layout: {title, subtitle, control}.
    struct Row
    {
        HWND title;
        HWND sub;
        HWND control;
    };
    Row g_rowEnabled, g_rowAutoStart, g_rowShowPopup, g_rowAutoDetect, g_rowLanguage, g_rowStrong, g_rowCheckUpdates,
        g_rowDiagnostics;

    // Opened for SaveScreenshots: off screen, never activated.
    bool g_offScreen = false;
    std::vector<AppExclusions::App> g_listedApps;
    std::vector<std::wstring> g_listedWords;
    // The words checked to forget; kept by word, so a check survives the
    // list being filled again (a word learned in an app meanwhile).
    std::vector<std::wstring> g_checkedWords;
    bool g_filling = false;

    int Scale(int value)
    {
        return MulDiv(value, static_cast<int>(g_dpi), 96);
    }

    const wchar_t *ColorName(int index)
    {
        static const wchar_t *const kGerman[] = { L"Wei\x00DF", L"Blau", L"Gr\x00FCn", L"Gelb", L"Orange", L"Lila",
            L"Windows-Akzentfarbe" };
        static_assert(sizeof(kGerman) / sizeof(kGerman[0]) == HighlightColors::kCount, "a name per color");
        return TrayText::German() ? kGerman[index] : HighlightColors::kPresets[index].name;
    }

    const wchar_t *PageName(int page)
    {
        switch (page)
        {
        case kGeneral: return Pick(L"General", L"Allgemein");
        case kLanguage: return Pick(L"Language", L"Sprache");
        case kAppearance: return Pick(L"Appearance", L"Aussehen");
        case kApps: return Pick(L"Excluded apps", L"Ausgeschlossene Apps");
        case kWords: return Pick(L"Learned words", L"Gelernte W\x00F6rter");
        case kUpdates: return L"Updates";
        default: return Pick(L"Diagnostics", L"Diagnose");
        }
    }

    bool PageExists(int page)
    {
        if (page == kDiagnostics)
            return Diagnostics::IsAvailableInThisBuild();
        if (page == kUpdates)
            return Updater::IsAvailableInThisBuild();
        return true;
    }

    void MakeFonts()
    {
        for (HFONT *font : { &g_font, &g_smallFont, &g_titleFont })
        {
            if (*font != nullptr)
                DeleteObject(*font);
        }
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, g_dpi);
        LOGFONTW base = metrics.lfMessageFont;
        base.lfHeight = -Scale(14);
        g_font = CreateFontIndirectW(&base);
        LOGFONTW smallFont = base;
        smallFont.lfHeight = -Scale(12);
        g_smallFont = CreateFontIndirectW(&smallFont);
        LOGFONTW title = base;
        title.lfHeight = -Scale(22);
        title.lfWeight = FW_SEMIBOLD;
        g_titleFont = CreateFontIndirectW(&title);
    }

    HWND Add(int page, const wchar_t *className, const wchar_t *text, DWORD style, int id = 0, DWORD exStyle = 0)
    {
        HWND hwnd = CreateWindowExW(exStyle, className, text, WS_CHILD | style, 0, 0, 10, 10, g_window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        g_controls.push_back({ hwnd, page });
        return hwnd;
    }

    HWND Label(int page, const wchar_t *text, bool secondary = false)
    {
        HWND hwnd = Add(page, L"STATIC", text, SS_LEFT | SS_NOPREFIX);
        if (secondary)
            g_secondary.push_back(hwnd);
        return hwnd;
    }

    // A switch: an owner-drawn button whose state is in its user data.
    HWND Toggle(int page, int id, const wchar_t *name)
    {
        return Add(page, L"BUTTON", name, BS_OWNERDRAW | WS_TABSTOP, id);
    }

    Row MakeRow(int page, int id, const wchar_t *title, const wchar_t *sub)
    {
        Row row;
        row.title = Label(page, title);
        row.sub = Label(page, sub, true);
        row.control = Toggle(page, id, title);
        return row;
    }

    HWND Button(int page, int id, const wchar_t *text)
    {
        return Add(page, L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, id);
    }

    void SetToggle(HWND toggle, bool on, bool enabled = true)
    {
        SetWindowLongPtrW(toggle, GWLP_USERDATA, on ? 1 : 0);
        EnableWindow(toggle, enabled);
        InvalidateRect(toggle, nullptr, FALSE);
    }

    bool ToggleState(HWND toggle)
    {
        return GetWindowLongPtrW(toggle, GWLP_USERDATA) != 0;
    }

    std::wstring ShortcutNote(const wchar_t *shortcut, bool works)
    {
        if (works)
            return shortcut;
        return std::wstring(shortcut) + Pick(L" (in use by another app)", L" (von einer anderen App belegt)");
    }

    void CreateControls()
    {
        g_title = Add(-1, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | WS_VISIBLE);
        g_nav = Add(-1, L"LISTBOX", L"", LBS_OWNERDRAWFIXED | LBS_NOTIFY | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT |
            WS_TABSTOP | WS_VISIBLE, kIdNav);

        bool german = TrayText::German();
        // General
        std::wstring enabledSub = std::wstring(Pick(L"Corrects as you type in every app. Shortcut: ",
            L"Korrigiert beim Tippen in jeder App. Umschalten: ")) +
            ShortcutNote(german ? L"Strg+Umschalt+Q" : L"Ctrl+Shift+Q", g_hooks.enabledShortcutWorks);
        g_rowEnabled = MakeRow(kGeneral, kIdEnabled, Pick(L"Enabled", L"Aktiviert"), enabledSub.c_str());
        g_rowAutoStart = MakeRow(kGeneral, kIdAutoStart, Pick(L"Start with Windows", L"Mit Windows starten"),
            Pick(L"Starts in the background when you sign in.", L"Startet nach der Anmeldung im Hintergrund."));
        g_rowShowPopup = MakeRow(kGeneral, kIdShowPopup, Pick(L"Show the bar", L"Leiste anzeigen"),
            Pick(L"The three words above the cursor. Without it, Space still corrects.",
                L"Die drei W\x00F6rter \x00FC" L"ber dem Cursor. Ohne Leiste korrigiert die Leertaste trotzdem."));
        g_guide = Button(kGeneral, kIdGuide, Pick(L"Open the quick guide", L"Kurzanleitung \x00F6" L"ffnen"));

        // Language
        g_rowAutoDetect = MakeRow(kLanguage, kIdAutoDetect, Pick(L"Detect the language", L"Sprache automatisch erkennen"),
            Pick(L"From the last words you typed: English or German.",
                L"An den zuletzt getippten W\x00F6rtern: Deutsch oder Englisch."));
        g_rowLanguage.title = Label(kLanguage, Pick(L"Language", L"Sprache"));
        g_rowLanguage.sub = Label(kLanguage, L"", true);
        g_rowLanguage.control = Add(kLanguage, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, kIdLanguage);
        // German first on a German Windows.
        SendMessageW(g_rowLanguage.control, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(german ? L"Deutsch" : L"English"));
        SendMessageW(g_rowLanguage.control, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(german ? L"Englisch" : L"German"));
        g_languageNote = Label(kLanguage, (std::wstring(Pick(L"Switch at any time: ", L"Umschalten jederzeit: ")) +
            ShortcutNote(german ? L"Strg+Umschalt+W" : L"Ctrl+Shift+W", g_hooks.languageShortcutWorks)).c_str(), true);

        // Appearance
        g_colorLabel = Label(kAppearance, Pick(L"Color of the word Space takes", L"Farbe des Worts, das die Leertaste nimmt"));
        for (int i = 0; i < HighlightColors::kCount; ++i)
            g_swatches[i] = Add(kAppearance, L"BUTTON", ColorName(i), BS_OWNERDRAW | WS_TABSTOP, kIdSwatchBase + i);
        g_colorName = Label(kAppearance, L"", true);
        g_rowStrong = MakeRow(kAppearance, kIdStrong, Pick(L"Strong colors", L"Kr\x00E4" L"ftige Farben"),
            Pick(L"The full color with white letters instead of a light tint.",
                L"Die volle Farbe mit wei\x00DF" L"er Schrift statt eines hellen Tons."));

        // Excluded apps
        g_appsNote = Label(kApps, Pick(L"TapCorrect does nothing in checked apps. The list shows the apps open now and "
            L"those already excluded.", L"In abgehakten Apps macht TapCorrect nichts. Die Liste zeigt die offenen Apps "
            L"und die schon ausgeschlossenen."), true);
        g_apps = Add(kApps, WC_LISTVIEWW, L"", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
            WS_TABSTOP | WS_BORDER, kIdApps);
        ListView_SetExtendedListViewStyle(g_apps, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = 100;
        ListView_InsertColumn(g_apps, 0, &column);

        // Learned words
        g_wordsNote = Label(kWords, Pick(L"Words you kept (Backspace right after a correction) or typed three "
            L"times. Forgotten words are corrected again.", L"W\x00F6rter, die du dreimal behalten (R\x00FC"
            L"cktaste direkt nach einer Korrektur) oder dreimal getippt hast. Vergessene W\x00F6rter werden wieder korrigiert."), true);
        // Checkboxes: check the words to forget, then "Forget". A click
        // anywhere on a row checks it (WM_NOTIFY), Space too.
        g_words = Add(kWords, WC_LISTVIEWW, L"", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
            WS_TABSTOP | WS_BORDER, kIdWords);
        ListView_SetExtendedListViewStyle(g_words, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        LVCOLUMNW wordColumn{};
        wordColumn.mask = LVCF_WIDTH;
        wordColumn.cx = 100;
        ListView_InsertColumn(g_words, 0, &wordColumn);
        g_wordsEmpty = Label(kWords, Pick(L"No learned words yet.", L"Noch keine gelernten W\x00F6rter."), true);
        g_forget = Button(kWords, kIdForget, Pick(L"Forget", L"Vergessen"));
        g_forgetAll = Button(kWords, kIdForgetAll, Pick(L"Forget all...", L"Alle vergessen..."));

        // Updates
        g_rowCheckUpdates = MakeRow(kUpdates, kIdCheckUpdates, Pick(L"Look for updates", L"Nach Updates suchen"),
            Pick(L"Every few hours. An update installs with one click.",
                L"Alle paar Stunden. Ein Update installierst du mit einem Klick."));
        g_updateNow = Button(kUpdates, kIdUpdateNow, Pick(L"Update now", L"Jetzt aktualisieren"));
        g_install = Button(kUpdates, kIdInstall, L"");
        g_version = Label(kUpdates, L"", true);

        // Diagnostics (its own build only)
        g_rowDiagnostics = MakeRow(kDiagnostics, kIdDiagnostics,
            Pick(L"Record corrections to a local file", L"Korrekturen in eine lokale Datei schreiben"),
            Pick(L"Single words only, never sent anywhere.", L"Nur einzelne W\x00F6rter, wird nie verschickt."));
        g_diagnosticsOpen = Button(kDiagnostics, kIdDiagnosticsOpen, Pick(L"Open the file", L"Datei \x00F6" L"ffnen"));
        g_diagnosticsFolder = Button(kDiagnostics, kIdDiagnosticsFolder, Pick(L"Show in Explorer", L"Im Explorer zeigen"));
        g_diagnosticsClear = Button(kDiagnostics, kIdDiagnosticsClear, Pick(L"Clear the file...", L"Datei leeren..."));

        for (int page = 0; page < kPageCount; ++page)
        {
            if (PageExists(page))
            {
                LRESULT index = SendMessageW(g_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(PageName(page)));
                SendMessageW(g_nav, LB_SETITEMDATA, index, page);
            }
        }
    }

    void SetFonts()
    {
        for (const Placed &control : g_controls)
        {
            bool secondary = std::find(g_secondary.begin(), g_secondary.end(), control.hwnd) != g_secondary.end();
            SendMessageW(control.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(secondary ? g_smallFont : g_font), FALSE);
        }
        SendMessageW(g_title, WM_SETFONT, reinterpret_cast<WPARAM>(g_titleFont), FALSE);
        SendMessageW(g_nav, LB_SETITEMHEIGHT, 0, Scale(36));
    }

    void Place(HWND hwnd, int x, int y, int width, int height)
    {
        SetWindowPos(hwnd, nullptr, Scale(x), Scale(y), Scale(width), Scale(height), SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // A row at y: title and subtitle on the left, the switch (or another
    // control of controlWidth) on the right, centered.
    void PlaceRow(const Row &row, int y, int controlWidth = kToggleWidth, int controlHeight = kToggleHeight)
    {
        int textWidth = kContentWidth - controlWidth - 24;
        Place(row.title, kContentLeft, y + 8, textWidth, 20);
        Place(row.sub, kContentLeft, y + 29, textWidth, 34);
        Place(row.control, kContentLeft + kContentWidth - controlWidth, y + (kRowHeight - controlHeight) / 2,
            controlWidth, controlHeight);
    }

    void Layout()
    {
        Place(g_nav, 12, 16, kNavWidth - 24, kClientHeight - 32);
        Place(g_title, kContentLeft, 18, kContentWidth, 34);
        const int top = 68;

        PlaceRow(g_rowEnabled, top);
        PlaceRow(g_rowAutoStart, top + kRowHeight);
        PlaceRow(g_rowShowPopup, top + 2 * kRowHeight);
        Place(g_guide, kContentLeft, top + 3 * kRowHeight + 20, 200, 32);

        PlaceRow(g_rowAutoDetect, top);
        // A drop-down list's height includes the open list: placed by hand.
        PlaceRow(g_rowLanguage, top + kRowHeight, 160, 28);
        Place(g_rowLanguage.control, kContentLeft + kContentWidth - 160, top + kRowHeight + 17, 160, 200);
        Place(g_languageNote, kContentLeft, top + 2 * kRowHeight + 12, kContentWidth, 20);

        Place(g_colorLabel, kContentLeft, top + 8, kContentWidth, 20);
        for (int i = 0; i < HighlightColors::kCount; ++i)
            Place(g_swatches[i], kContentLeft + i * (kSwatch + 12), top + 38, kSwatch, kSwatch);
        Place(g_colorName, kContentLeft, top + 38 + kSwatch + 8, kContentWidth, 20);
        PlaceRow(g_rowStrong, top + 120);

        Place(g_appsNote, kContentLeft, top, kContentWidth, 36);
        Place(g_apps, kContentLeft, top + 44, kContentWidth, kClientHeight - top - 44 - 24);
        RECT list{};
        GetClientRect(g_apps, &list);
        ListView_SetColumnWidth(g_apps, 0, list.right - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi));

        Place(g_wordsNote, kContentLeft, top, kContentWidth, 36);
        Place(g_words, kContentLeft, top + 44, kContentWidth, kClientHeight - top - 44 - 24 - 44);
        GetClientRect(g_words, &list);
        ListView_SetColumnWidth(g_words, 0, list.right - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi));
        Place(g_wordsEmpty, kContentLeft + 12, top + 56, kContentWidth - 24, 20);
        Place(g_forget, kContentLeft, kClientHeight - 24 - 32, 170, 32);
        Place(g_forgetAll, kContentLeft + 182, kClientHeight - 24 - 32, 170, 32);

        PlaceRow(g_rowCheckUpdates, top);
        Place(g_updateNow, kContentLeft, top + kRowHeight + 16, 190, 32);
        Place(g_install, kContentLeft + 202, top + kRowHeight + 16, 260, 32);
        Place(g_version, kContentLeft, top + kRowHeight + 64, kContentWidth, 20);

        PlaceRow(g_rowDiagnostics, top);
        Place(g_diagnosticsOpen, kContentLeft, top + kRowHeight + 16, 150, 32);
        Place(g_diagnosticsFolder, kContentLeft + 162, top + kRowHeight + 16, 170, 32);
        Place(g_diagnosticsClear, kContentLeft + 344, top + kRowHeight + 16, 150, 32);
    }

    void FillApps()
    {
        g_filling = true;
        ListView_DeleteAllItems(g_apps);
        g_listedApps = OpenApps::List();
        for (const auto &app : AppExclusions::List())
        {
            bool listed = std::any_of(g_listedApps.begin(), g_listedApps.end(),
                [&](const AppExclusions::App &open) { return open.exe == app.exe; });
            if (!listed)
                g_listedApps.push_back(app);
        }
        OpenApps::SortByName(g_listedApps);
        for (size_t i = 0; i < g_listedApps.size(); ++i)
        {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = const_cast<wchar_t *>(g_listedApps[i].displayName.c_str());
            int index = ListView_InsertItem(g_apps, &item);
            ListView_SetCheckState(g_apps, index, AppExclusions::IsExcluded(g_listedApps[i].exe));
        }
        g_filling = false;
    }

    bool IsWordChecked(const std::wstring &word)
    {
        return std::find(g_checkedWords.begin(), g_checkedWords.end(), word) != g_checkedWords.end();
    }

    // "Forget (3)" with three checked; off with none.
    void UpdateForgetButton()
    {
        std::wstring text = Pick(L"Forget", L"Vergessen");
        if (!g_checkedWords.empty())
            text += L" (" + std::to_wstring(g_checkedWords.size()) + L")";
        SetWindowTextW(g_forget, text.c_str());
        EnableWindow(g_forget, !g_checkedWords.empty());
        EnableWindow(g_forgetAll, !g_listedWords.empty());
    }

    void FillWords()
    {
        std::vector<std::wstring> words = g_hooks.learnedWords != nullptr ? g_hooks.learnedWords() : std::vector<std::wstring>{};
        if (words != g_listedWords || ListView_GetItemCount(g_words) != static_cast<int>(words.size()))
        {
            g_listedWords = words;
            // A checked word that's gone (forgotten in the menu) isn't checked any more.
            std::erase_if(g_checkedWords, [&](const std::wstring &word)
                { return std::find(words.begin(), words.end(), word) == words.end(); });
            g_filling = true;
            SendMessageW(g_words, WM_SETREDRAW, FALSE, 0);
            ListView_DeleteAllItems(g_words);
            for (size_t i = 0; i < g_listedWords.size(); ++i)
            {
                LVITEMW item{};
                item.mask = LVIF_TEXT;
                item.iItem = static_cast<int>(i);
                item.pszText = const_cast<wchar_t *>(g_listedWords[i].c_str());
                int index = ListView_InsertItem(g_words, &item);
                ListView_SetCheckState(g_words, index, IsWordChecked(g_listedWords[i]));
            }
            SendMessageW(g_words, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(g_words, nullptr, TRUE);
            g_filling = false;
        }
        if (g_page == kWords)
            ShowWindow(g_wordsEmpty, g_listedWords.empty() ? SW_SHOW : SW_HIDE);
        UpdateForgetButton();
    }

    void UpdateStates()
    {
        SetToggle(g_rowEnabled.control, LanguageState::IsEnabledSetting());
        SetToggle(g_rowAutoStart.control, LanguageState::IsAutoStartEnabled());
        SetToggle(g_rowShowPopup.control, LanguageState::IsShowPopupSetting());

        bool detect = LanguageState::IsAutoDetectSetting();
        SetToggle(g_rowAutoDetect.control, detect);
        bool germanSelected = LanguageState::Read() == LanguageState::Language::German;
        bool germanFirst = TrayText::German();
        SendMessageW(g_rowLanguage.control, CB_SETCURSEL, germanSelected == germanFirst ? 0 : 1, 0);
        SetWindowTextW(g_rowLanguage.sub, detect
            ? Pick(L"Where it starts, until three words you type say otherwise.",
                L"Damit f\x00E4ngt es an, bis drei getippte W\x00F6rter etwas anderes zeigen.")
            : Pick(L"Always this one.", L"Gilt immer."));

        LanguageState::Highlight highlight = LanguageState::HighlightSetting();
        int color = highlight.color >= 0 && highlight.color < HighlightColors::kCount ? highlight.color : 0;
        for (int i = 0; i < HighlightColors::kCount; ++i)
        {
            SetWindowLongPtrW(g_swatches[i], GWLP_USERDATA, i == color ? 1 : 0);
            InvalidateRect(g_swatches[i], nullptr, FALSE);
        }
        SetWindowTextW(g_colorName, ColorName(color));
        // White has no strong version.
        SetToggle(g_rowStrong.control, highlight.strong, color != 0);

        if (Updater::IsAvailableInThisBuild())
        {
            SetToggle(g_rowCheckUpdates.control, Updater::IsCheckingEnabled());
            auto offered = Updater::OfferedVersion();
            SetWindowTextW(g_install, (std::wstring(Pick(L"Install version ", L"Version ")) + offered.value_or(L"") +
                Pick(L"", L" installieren")).c_str());
            ShowWindow(g_install, offered && g_page == kUpdates ? SW_SHOW : SW_HIDE);
        }
        constexpr char version[] = PI_VERSION;
        std::wstring versionText = sizeof(version) > 1
            ? std::wstring(Pick(L"Installed: version ", L"Installiert: Version ")) + std::wstring(version, version + sizeof(version) - 1)
            : std::wstring(Pick(L"Development build", L"Entwicklungsversion"));
        SetWindowTextW(g_version, versionText.c_str());

        if (Diagnostics::IsAvailableInThisBuild())
            SetToggle(g_rowDiagnostics.control, Diagnostics::IsEnabledSetting());

        if (g_page == kWords)
            FillWords();
        // Excluded from the menu or elsewhere while the list is open.
        if (g_page == kApps)
        {
            g_filling = true;
            for (size_t i = 0; i < g_listedApps.size(); ++i)
            {
                BOOL excluded = AppExclusions::IsExcluded(g_listedApps[i].exe) ? TRUE : FALSE;
                if (ListView_GetCheckState(g_apps, static_cast<int>(i)) != static_cast<UINT>(excluded))
                    ListView_SetCheckState(g_apps, static_cast<int>(i), excluded);
            }
            g_filling = false;
        }
    }

    void ShowPage(int page)
    {
        g_page = page;
        SetWindowTextW(g_title, PageName(page));
        for (const Placed &control : g_controls)
        {
            if (control.page >= 0)
                ShowWindow(control.hwnd, control.page == page ? SW_SHOW : SW_HIDE);
        }
        if (page == kApps)
            FillApps();
        if (page == kWords)
        {
            g_listedWords.clear();
            g_checkedWords.clear();
            FillWords();
        }
        UpdateStates();
        for (int i = 0; i < SendMessageW(g_nav, LB_GETCOUNT, 0, 0); ++i)
        {
            if (static_cast<int>(SendMessageW(g_nav, LB_GETITEMDATA, i, 0)) == page)
                SendMessageW(g_nav, LB_SETCURSEL, i, 0);
        }
        InvalidateRect(g_window, nullptr, TRUE);
    }

    void Send(UINT command)
    {
        SendMessageW(g_hooks.tray, WM_COMMAND, command, 0);
        UpdateStates();
    }

    void FillRoundRect(Gdiplus::Graphics &graphics, const Gdiplus::Brush *brush, const Gdiplus::Pen *pen,
        Gdiplus::RectF rect, float radius)
    {
        Gdiplus::GraphicsPath path;
        float d = radius * 2;
        path.AddArc(rect.X, rect.Y, d, d, 180, 90);
        path.AddArc(rect.X + rect.Width - d, rect.Y, d, d, 270, 90);
        path.AddArc(rect.X + rect.Width - d, rect.Y + rect.Height - d, d, d, 0, 90);
        path.AddArc(rect.X, rect.Y + rect.Height - d, d, d, 90, 90);
        path.CloseFigure();
        if (brush != nullptr)
            graphics.FillPath(brush, &path);
        if (pen != nullptr)
            graphics.DrawPath(pen, &path);
    }

    Gdiplus::Color Argb(COLORREF color, BYTE alpha = 255)
    {
        return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
    }

    void DrawToggle(const DRAWITEMSTRUCT *item)
    {
        bool on = GetWindowLongPtrW(item->hwndItem, GWLP_USERDATA) != 0;
        bool disabled = (item->itemState & ODS_DISABLED) != 0;
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        Gdiplus::Graphics graphics(item->hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        float width = static_cast<float>(r.right - r.left) - 2;
        float height = static_cast<float>(r.bottom - r.top) - 2;
        Gdiplus::RectF pill(1, 1, width, height);
        float knob = height - Scale(8);
        BYTE alpha = disabled ? 90 : 255;
        if (on)
        {
            Gdiplus::SolidBrush fill(Argb(kAccent, alpha));
            FillRoundRect(graphics, &fill, nullptr, pill, height / 2);
            Gdiplus::SolidBrush dot(Gdiplus::Color(alpha, 255, 255, 255));
            graphics.FillEllipse(&dot, 1 + width - Scale(4) - knob, 1 + (height - knob) / 2, knob, knob);
        }
        else
        {
            Gdiplus::Pen border(Argb(RGB(96, 96, 104), alpha), static_cast<float>((std::max)(1, Scale(1))));
            Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 255, 255));
            FillRoundRect(graphics, &fill, &border, pill, height / 2);
            Gdiplus::SolidBrush dot(Argb(RGB(96, 96, 104), alpha));
            float offKnob = knob - Scale(2);
            graphics.FillEllipse(&dot, 1.0f + Scale(5), 1 + (height - offKnob) / 2, offKnob, offKnob);
        }
        if (item->itemState & ODS_FOCUS)
        {
            RECT focus = r;
            DrawFocusRect(item->hDC, &focus);
        }
    }

    void DrawSwatch(const DRAWITEMSTRUCT *item, int index)
    {
        bool selected = GetWindowLongPtrW(item->hwndItem, GWLP_USERDATA) != 0;
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        Gdiplus::Graphics graphics(item->hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        bool strong = LanguageState::HighlightSetting().strong;
        COLORREF fill = HighlightColors::Resolve(index, strong).fill;
        float size = static_cast<float>(r.right - r.left);
        float inset = static_cast<float>(Scale(5));
        Gdiplus::SolidBrush brush(Argb(fill));
        Gdiplus::Pen edge(Gdiplus::Color(255, 150, 150, 156), 1.0f);
        FillRoundRect(graphics, &brush, &edge, Gdiplus::RectF(inset, inset, size - 2 * inset - 1, size - 2 * inset - 1),
            static_cast<float>(Scale(6)));
        if (selected || (item->itemState & ODS_FOCUS))
        {
            Gdiplus::Pen ring(selected ? Argb(kAccent) : Gdiplus::Color(255, 150, 150, 156),
                static_cast<float>(Scale(2)));
            FillRoundRect(graphics, nullptr, &ring, Gdiplus::RectF(1.5f, 1.5f, size - 4, size - 4),
                static_cast<float>(Scale(8)));
        }
    }

    void DrawNavItem(const DRAWITEMSTRUCT *item)
    {
        if (item->itemID == static_cast<UINT>(-1))
            return;
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_navBrush);
        bool selected = (item->itemState & ODS_SELECTED) != 0;
        Gdiplus::Graphics graphics(item->hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        if (selected)
        {
            Gdiplus::SolidBrush back(Gdiplus::Color(255, 230, 230, 232));
            FillRoundRect(graphics, &back, nullptr,
                Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + Scale(2)),
                    static_cast<float>(r.right - r.left - 1), static_cast<float>(r.bottom - r.top - Scale(4))),
                static_cast<float>(Scale(5)));
            Gdiplus::SolidBrush bar(Argb(kAccent));
            FillRoundRect(graphics, &bar, nullptr,
                Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + Scale(10)),
                    static_cast<float>(Scale(3)), static_cast<float>(r.bottom - r.top - Scale(20))),
                static_cast<float>(Scale(1)));
        }
        wchar_t text[64] = {};
        SendMessageW(item->hwndItem, LB_GETTEXT, item->itemID, reinterpret_cast<LPARAM>(text));
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, RGB(26, 26, 26));
        HGDIOBJ old = SelectObject(item->hDC, g_font);
        RECT textRect = r;
        textRect.left += Scale(14);
        DrawTextW(item->hDC, text, -1, &textRect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item->hDC, old);
    }

    void OnCommand(int id, int code)
    {
        switch (id)
        {
        case kIdNav:
            if (code == LBN_SELCHANGE)
            {
                LRESULT index = SendMessageW(g_nav, LB_GETCURSEL, 0, 0);
                if (index != LB_ERR)
                    ShowPage(static_cast<int>(SendMessageW(g_nav, LB_GETITEMDATA, index, 0)));
            }
            break;
        case kIdEnabled: Send(kMenuIdEnabled); break;
        case kIdAutoStart: Send(kMenuIdAutoStart); break;
        case kIdShowPopup: Send(kMenuIdShowPopup); break;
        case kIdGuide: Send(kMenuIdGuide); break;
        case kIdAutoDetect: Send(kMenuIdAutoDetect); break;
        case kIdLanguage:
            if (code == CBN_SELCHANGE)
            {
                bool first = SendMessageW(g_rowLanguage.control, CB_GETCURSEL, 0, 0) == 0;
                bool german = first == TrayText::German();
                Send(german ? kMenuIdGerman : kMenuIdEnglish);
            }
            break;
        case kIdStrong: Send(kMenuIdHighlightStrong); break;
        case kIdForget:
        {
            if (g_checkedWords.empty() || g_hooks.forgetWords == nullptr)
                break;
            std::vector<std::wstring> words = g_checkedWords;
            g_hooks.forgetWords(words);
            g_checkedWords.clear();
            g_listedWords.clear();
            FillWords();
            break;
        }
        case kIdForgetAll:
            Send(kMenuIdForgetAll);
            g_checkedWords.clear();
            g_listedWords.clear();
            FillWords();
            break;
        case kIdCheckUpdates: Send(kMenuIdCheckForUpdates); break;
        case kIdUpdateNow: Send(kMenuIdUpdateNow); break;
        case kIdInstall: Send(kMenuIdInstallUpdate); break;
        case kIdDiagnostics: Send(kMenuIdDiagnostics); break;
        case kIdDiagnosticsOpen: Send(kMenuIdDiagnosticsOpen); break;
        case kIdDiagnosticsFolder: Send(kMenuIdDiagnosticsFolder); break;
        case kIdDiagnosticsClear: Send(kMenuIdDiagnosticsClear); break;
        case IDCANCEL:
            DestroyWindow(g_window);
            break;
        default:
            if (id >= kIdSwatchBase && id < kIdSwatchBase + HighlightColors::kCount)
            {
                Send(kMenuIdHighlightBase + (id - kIdSwatchBase));
                for (HWND swatch : g_swatches)
                    InvalidateRect(swatch, nullptr, FALSE);
            }
            break;
        }
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_COMMAND:
            OnCommand(LOWORD(wParam), HIWORD(wParam));
            return 0;

        case WM_NOTIFY:
        {
            auto *header = reinterpret_cast<NMHDR *>(lParam);
            if (header->hwndFrom == g_apps && header->code == LVN_ITEMCHANGED && !g_filling)
            {
                auto *change = reinterpret_cast<NMLISTVIEW *>(lParam);
                bool checkChanged = (change->uChanged & LVIF_STATE) &&
                    ((change->uNewState ^ change->uOldState) & LVIS_STATEIMAGEMASK) && change->uOldState != 0;
                if (checkChanged && change->iItem >= 0 && static_cast<size_t>(change->iItem) < g_listedApps.size() &&
                    g_hooks.setExcluded != nullptr)
                {
                    g_hooks.setExcluded(g_listedApps[change->iItem], ListView_GetCheckState(g_apps, change->iItem) != 0);
                }
            }
            if (header->hwndFrom == g_words && header->code == LVN_ITEMCHANGED && !g_filling)
            {
                auto *change = reinterpret_cast<NMLISTVIEW *>(lParam);
                bool checkChanged = (change->uChanged & LVIF_STATE) &&
                    ((change->uNewState ^ change->uOldState) & LVIS_STATEIMAGEMASK) && change->uOldState != 0;
                if (checkChanged && change->iItem >= 0 && static_cast<size_t>(change->iItem) < g_listedWords.size())
                {
                    const std::wstring &word = g_listedWords[change->iItem];
                    std::erase(g_checkedWords, word);
                    if (ListView_GetCheckState(g_words, change->iItem))
                        g_checkedWords.push_back(word);
                    UpdateForgetButton();
                }
            }
            // A click on the word itself checks it too, not only on the box.
            if (header->hwndFrom == g_words && header->code == NM_CLICK)
            {
                auto *click = reinterpret_cast<NMITEMACTIVATE *>(lParam);
                LVHITTESTINFO hit{};
                hit.pt = click->ptAction;
                int index = ListView_SubItemHitTest(g_words, &hit);
                if (index >= 0 && !(hit.flags & LVHT_ONITEMSTATEICON))
                    ListView_SetCheckState(g_words, index, !ListView_GetCheckState(g_words, index));
            }
            return 0;
        }

        case WM_DRAWITEM:
        {
            auto *item = reinterpret_cast<const DRAWITEMSTRUCT *>(lParam);
            if (item->CtlType == ODT_LISTBOX)
                DrawNavItem(item);
            else if (item->CtlID >= kIdSwatchBase && item->CtlID < kIdSwatchBase + HighlightColors::kCount)
                DrawSwatch(item, static_cast<int>(item->CtlID - kIdSwatchBase));
            else
                DrawToggle(item);
            return TRUE;
        }

        case WM_CTLCOLORSTATIC:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            HWND control = reinterpret_cast<HWND>(lParam);
            bool secondary = std::find(g_secondary.begin(), g_secondary.end(), control) != g_secondary.end();
            SetTextColor(dc, secondary ? kSecondaryText : RGB(26, 26, 26));
            SetBkColor(dc, RGB(255, 255, 255));
            return reinterpret_cast<LRESULT>(g_whiteBrush);
        }

        case WM_CTLCOLORLISTBOX:
            if (reinterpret_cast<HWND>(lParam) == g_nav)
            {
                SetBkColor(reinterpret_cast<HDC>(wParam), kNavBackground);
                return reinterpret_cast<LRESULT>(g_navBrush);
            }
            break;

        case WM_ERASEBKGND:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            RECT client{};
            GetClientRect(hwnd, &client);
            RECT nav = client;
            nav.right = Scale(kNavWidth);
            FillRect(dc, &nav, g_navBrush);
            RECT content = client;
            content.left = nav.right;
            FillRect(dc, &content, g_whiteBrush);
            return 1;
        }

        case WM_DPICHANGED:
        {
            g_dpi = HIWORD(wParam);
            MakeFonts();
            SetFonts();
            auto *suggested = reinterpret_cast<const RECT *>(lParam);
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            Layout();
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            g_window = nullptr;
            g_controls.clear();
            g_secondary.clear();
            g_listedApps.clear();
            g_listedWords.clear();
            g_checkedWords.clear();
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

namespace SettingsWindow
{
    void Show(HINSTANCE instance, const Hooks &hooks)
    {
        g_hooks = hooks;
        if (g_window != nullptr)
        {
            ShowWindow(g_window, SW_RESTORE);
            SetForegroundWindow(g_window);
            UpdateStates();
            return;
        }

        static bool registered = false;
        if (!registered)
        {
            INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
            InitCommonControlsEx(&controls);
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.lpfnWndProc = WindowProc;
            windowClass.hInstance = instance;
            windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
            windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            windowClass.lpszClassName = L"TapCorrectSettings";
            RegisterClassExW(&windowClass);
            registered = true;
        }
        if (g_whiteBrush == nullptr)
            g_whiteBrush = CreateSolidBrush(RGB(255, 255, 255));
        if (g_navBrush == nullptr)
            g_navBrush = CreateSolidBrush(kNavBackground);

        // On the monitor the mouse is on (the tray icon's), at its DPI.
        POINT cursor{};
        GetCursorPos(&cursor);
        HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{ sizeof(info) };
        GetMonitorInfoW(monitor, &info);
        UINT dpiX = 96, dpiY = 96;
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        g_dpi = dpiX;

        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        RECT frame{ 0, 0, Scale(kClientWidth), Scale(kClientHeight) };
        AdjustWindowRectExForDpi(&frame, style, FALSE, WS_EX_CONTROLPARENT, g_dpi);
        int width = frame.right - frame.left;
        int height = frame.bottom - frame.top;
        int x = info.rcWork.left + (info.rcWork.right - info.rcWork.left - width) / 2;
        int y = info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - height) / 2;
        if (g_offScreen)
        {
            x = info.rcMonitor.left - width - 100;
            y = info.rcMonitor.top;
        }
        std::wstring title = std::wstring(Product::kDisplayName) + L" " + Pick(L"settings", L"Einstellungen");
        g_window = CreateWindowExW(WS_EX_CONTROLPARENT, L"TapCorrectSettings", title.c_str(), style, x, y, width, height,
            nullptr, nullptr, instance, nullptr);
        if (g_window == nullptr)
            return;
        // Created on the monitor's DPI already; a different one moves it there.
        g_dpi = GetDpiForWindow(g_window);
        MakeFonts();
        CreateControls();
        SetFonts();
        Layout();
        ShowPage(kGeneral);
        if (g_offScreen)
        {
            ShowWindow(g_window, SW_SHOWNOACTIVATE);
            return;
        }
        ShowWindow(g_window, SW_SHOW);
        SetForegroundWindow(g_window);
        SetFocus(g_nav);
    }

    void Refresh()
    {
        if (g_window != nullptr)
            UpdateStates();
    }

    bool HandleDialogMessage(MSG *msg)
    {
        return g_window != nullptr && IsDialogMessageW(g_window, msg) != FALSE;
    }

    bool SaveScreenshots(HINSTANCE instance, const Hooks &hooks, const std::wstring &folder)
    {
        static const wchar_t *const kFiles[kPageCount] = { L"general", L"language", L"appearance", L"apps", L"words",
            L"updates", L"diagnostics" };
        CLSID png{};
        UINT count = 0, size = 0;
        Gdiplus::GetImageEncodersSize(&count, &size);
        std::vector<BYTE> buffer(size);
        auto *encoders = reinterpret_cast<Gdiplus::ImageCodecInfo *>(buffer.data());
        bool found = size > 0 && Gdiplus::GetImageEncoders(count, size, encoders) == Gdiplus::Ok;
        for (UINT i = 0; found && i < count; ++i)
        {
            if (wcscmp(encoders[i].MimeType, L"image/png") == 0)
                png = encoders[i].Clsid;
        }
        g_offScreen = true;
        Show(instance, hooks);
        g_offScreen = false;
        if (g_window == nullptr || !found)
            return false;
        bool saved = true;
        for (int page = 0; page < kPageCount; ++page)
        {
            if (!PageExists(page))
                continue;
            ShowPage(page);
            // Two words checked, to show what that looks like.
            if (page == kWords)
            {
                for (int i = 0; i < 3 && i < ListView_GetItemCount(g_words); i += 2)
                    ListView_SetCheckState(g_words, i, TRUE);
            }
            RedrawWindow(g_window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            RECT client{};
            GetClientRect(g_window, &client);
            HDC screen = GetDC(nullptr);
            HDC memory = CreateCompatibleDC(screen);
            HBITMAP bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
            HGDIOBJ old = SelectObject(memory, bitmap);
            PrintWindow(g_window, memory, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
            SelectObject(memory, old);
            Gdiplus::Bitmap image(bitmap, nullptr);
            std::wstring path = folder + L"\\" + kFiles[page] + L".png";
            saved = image.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok && saved;
            DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(nullptr, screen);
        }
        DestroyWindow(g_window);
        return saved;
    }
}
