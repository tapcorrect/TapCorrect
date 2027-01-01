#include "settings_window.h"
#include "color_picker.h"
#include "last_check.h"
#include "open_apps.h"
#include "support_icons.h"
#include "tray_commands.h"
#include "window_colors.h"
#include "tray_text.h"
#include "updater.h"
#include "../common/diagnostics.h"
#include "../common/highlight_colors.h"
#include "../common/language_state.h"
#include "tray_languages.h"
#include "../common/learned_words_file.h"
#include "../common/product.h"
#include "../prediction/list_search.h"
#include "../prediction/text_shortcuts.h"

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <objidl.h>
#include <gdiplus.h>
#include <imm.h>
#include <InputScope.h>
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
        kKeys,
        kShortcuts,
        kApps,
        kWords,
        kUpdates,
        kDiagnostics,
        kPageCount,
    };

    // Child control IDs (WM_COMMAND from the window's own controls). The
    // installer test (scripts/sandbox_inside.ps1) goes by these numbers.
    enum ControlId
    {
        kIdNav = 100,
        kIdEnabled,
        kIdAutoStart,
        kIdShowPopup,
        kIdGuide,
        kIdAutoDetect,
        kIdHinglish,
        kIdLanguage,
        kIdLookFix,
        kIdApps,
        kIdWords,
        kIdForget,
        kIdForgetAll,
        kIdCheckUpdates,
        kIdUpdateNow,
        kIdDiagnostics,
        kIdDiagnosticsOpen,
        kIdDiagnosticsFolder,
        kIdDiagnosticsClear,
        kIdKeysReset,
        kIdAppsSort,
        kIdWordsSort,
        kIdShortcutsOn,
        kIdShortcutList,
        kIdShortcutTyped,
        kIdShortcutExpansion,
        kIdShortcutAdd,
        kIdShortcutRemove,
        kIdShortcutRestore,
        kIdWordsSearch,
        kIdShortcutSearch,
        kIdStar,
        kIdCoffee,
        kIdSpelling = 134,
        kIdLanguageSearch,
        kIdLookPreview,
        kIdCompactSwitch,
        kIdOpacitySlider,
        kIdSetupBack,
        kIdSetupNext,
        kIdSetupGuide,
        kIdSetupAgain,
        kIdWordsOpacitySlider,
        // New ones go here: the sandbox test finds the controls by number.
        kIdSentenceStarts,
        kIdMarginSwitch,
        kIdDesignBase = 200,
        kIdColorBase = 220,
        kIdKeyFieldBase = 300,
        kIdWrittenBase = 400,
    };
    // A control put in between would move every number after it.
    static_assert(kIdOpacitySlider == 138 && kIdSetupNext == 140 && kIdSetupAgain == 142 && kIdWordsOpacitySlider == 143);

    // Sizes in pixels at 96 DPI.
    constexpr int kClientWidth = 780;
    constexpr int kClientHeight = 520;
    constexpr int kNavWidth = 220;
    constexpr int kContentLeft = kNavWidth + 28;
    constexpr int kContentWidth = kClientWidth - kContentLeft - 28;
    constexpr int kRowHeight = 66;
    constexpr int kToggleWidth = 44;
    constexpr int kToggleHeight = 22;

    COLORREF NavBackground() { return WindowColors::Back(RGB(243, 243, 243)); }
    COLORREF SecondaryText() { return WindowColors::Text(RGB(96, 96, 104)); }
    COLORREF ErrorText() { return WindowColors::Text(RGB(196, 43, 28)); }
    COLORREF Accent() { return WindowColors::Accent(); }

    // The setup window (ShowSetup): the Language and the Appearance page of
    // this window one after the other, without the sidebar and without what
    // a new user needn't decide.
    constexpr int kSetupMargin = 40;
    constexpr int kSetupWidth = kContentWidth + 2 * kSetupMargin;
    constexpr int kSetupTop = 26; // how much lower the pages start, for the second line
    constexpr int kSetupButtonsTop = kClientHeight - 24 - 32;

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
    bool g_setup = false; // the window is the setup window
    bool g_setupAgain = false; // ... asked for in the settings
    HWND g_setupText, g_setupBack, g_setupNext, g_setupGuide;
    std::vector<HWND> g_notInSetup;
    UINT g_dpi = 96;
    HFONT g_font = nullptr;
    HFONT g_smallFont = nullptr;
    HFONT g_titleFont = nullptr;
    HFONT g_iconFont = nullptr;
    HBRUSH g_whiteBrush = nullptr;
    HBRUSH g_navBrush = nullptr;
    std::vector<Placed> g_controls;
    std::vector<HWND> g_secondary; // statics drawn in the gray of secondary text

    // The controls with a state to keep current.
    HWND g_enabled, g_enabledSub, g_autoStart, g_showPopup, g_guide, g_setupLink;
    HWND g_autoDetect, g_language, g_languageSub, g_languageNote;
    // "I write in": a check box per language, in g_writtenOrder
    // (TrayLanguages::WrittenFirst when the page opens; ticking moves nothing).
    HWND g_writtenLabel, g_written[LanguageState::kLanguageCount], g_hinglish, g_spelling, g_languageSearch, g_languagesEmpty;
    std::array<LanguageState::Language, LanguageState::kLanguageCount> g_writtenOrder;
    // The drop-down's languages, in its order: the ones written.
    std::vector<LanguageState::Language> g_languageChoices;
    // The Appearance page: how the bar looks, the designs in kDesigns'
    // order, the three colors, and what is wrong with them.
    constexpr int kColorCount = BarLook::kPartCount;
    HWND g_lookPreview, g_designs[BarLook::kDesignCount], g_colorsLabel, g_colors[kColorCount], g_lookNote, g_lookFix;
    BarLook::Choice g_choice;
    BarLook::Look g_look;
    bool g_lookNoteIsError = false;
    HWND g_appsNote, g_apps, g_appsSortLabel, g_appsSort;
    HWND g_wordsSearch, g_shortcutSearch, g_shortcutsEmpty;
    HWND g_wordsNote, g_words, g_wordsEmpty, g_forget, g_forgetAll, g_wordsSortLabel, g_wordsSort;
    HWND g_shortcutList, g_shortcutTyped, g_shortcutExpansion, g_shortcutAdd, g_shortcutRemove, g_shortcutRestore,
        g_shortcutMessage;

    // The Shortcuts page: one list, the user's own first, then the shipped
    // ones of both languages (text_shortcuts.h), minus those the user
    // removed. Checked rows are removed with "Remove"; a removed shipped
    // one is only marked in the user's file, "Restore" brings them back.
    struct ListedShortcut
    {
        std::wstring typed;
        std::wstring expansion;
        int kind; // 0 own, else shipped: 1 + Languages::Language
        bool operator==(const ListedShortcut &) const = default;
    };
    std::vector<ListedShortcut> g_listedShortcuts; // the rows shown: those the search finds
    // Kept by shortcut, not by row: a check survives searching for the next one.
    std::vector<ListedShortcut> g_checkedShortcuts;

    // How the two lists are sorted, remembered for the next time: newest
    // first or A to Z (the drop-down's two entries, in this order).
    enum class SortOrder : DWORD { Newest = 0, Alphabetical = 1 };
    constexpr wchar_t kSortKeyPath[] = L"Software\\PredictiveInput";
    constexpr wchar_t kSortAppsValue[] = L"SortExcludedApps";
    constexpr wchar_t kSortWordsValue[] = L"SortLearnedWords";

    SortOrder ReadSortOrder(const wchar_t *value, SortOrder fallback)
    {
        DWORD data = 0;
        DWORD size = sizeof(data);
        if (RegGetValueW(HKEY_CURRENT_USER, kSortKeyPath, value, RRF_RT_REG_DWORD, nullptr, &data, &size) != ERROR_SUCCESS)
            return fallback;
        return data == 1 ? SortOrder::Alphabetical : SortOrder::Newest;
    }

    void WriteSortOrder(const wchar_t *value, SortOrder order)
    {
        DWORD data = static_cast<DWORD>(order);
        RegSetKeyValueW(HKEY_CURRENT_USER, kSortKeyPath, value, REG_DWORD, &data, sizeof(data));
    }

    // Alphabetical as people read it: case and umlauts as the user's
    // language sorts them ("Ärger" next to "Arbeit", not after "Z").
    bool AlphabeticallyBefore(const std::wstring &a, const std::wstring &b)
    {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.c_str(), static_cast<int>(a.size()),
            b.c_str(), static_cast<int>(b.size()), nullptr, nullptr, 0) == CSTR_LESS_THAN;
    }
    // The two ways to help (common/star_hint.h), under the pages: always there.
    HWND g_coffee, g_star;
    constexpr int kSupportHeight = 36;
    constexpr int kStarTop = kClientHeight - 16 - kSupportHeight;
    constexpr int kCoffeeTop = kStarTop - 8 - kSupportHeight;
    HWND g_checkUpdates, g_updateNow, g_updateStatus, g_version, g_lastCheck;
    HWND g_diagnostics, g_diagnosticsOpen, g_diagnosticsFolder, g_diagnosticsClear;
    // Each row's title and subtitle, for the layout: {title, subtitle, control}.
    struct Row
    {
        HWND title;
        HWND sub; // may be none
        HWND control;
    };
    Row g_rowEnabled, g_rowAutoStart, g_rowShowPopup, g_rowSentenceStarts, g_rowAutoDetect, g_rowLanguage, g_rowOpacity, g_rowCompact, g_rowMargin, g_rowCheckUpdates, g_rowDiagnostics, g_rowShortcuts;

    // The Keys page: a field per key (KeyFieldProc), the first one Space's,
    // which can't be changed (action Count). Clicked, a field records the
    // next key pressed (g_recording, its index).
    struct KeyField
    {
        HWND title;
        HWND field;
        Shortcuts::Action action;
    };
    constexpr int kKeyFieldCount = 5;
    KeyField g_keyFields[kKeyFieldCount];
    HWND g_keysNote, g_keysMessage, g_keysReset;
    bool g_keysMessageIsError = false;
    int g_recording = -1;
    // While recording: the modifiers pressed so far, and whether a key
    // other than one modifier came (no tap then).
    UINT g_recordModifier = 0;
    bool g_recordOnlyModifier = false;
    const wchar_t kKeyFieldClass[] = L"TapCorrectKeyField";
    LRESULT CALLBACK KeyFieldProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    // Opened for SaveScreenshots: off screen, never activated.
    bool g_offScreen = false;
    // The two opacity sliders: the background's, in g_rowOpacity, and the words'.
    HWND g_opacityLabels[2]{}, g_opacitySliders[2]{}, g_opacityValues[2]{};
    BarLook::Opacity g_opacity;
    UINT g_shotDpi = 0; // the pictures' DPI; 0: the monitor's
    std::vector<AppExclusions::App> g_listedApps;
    std::vector<std::wstring> g_listedWords; // the rows shown: those the search finds
    bool g_anyWords = false;                 // whether there are learned words at all
    // The words checked to forget; kept by word, so a check survives the
    // list being filled again (a word learned in an app meanwhile, a search
    // for the next one).
    std::vector<std::wstring> g_checkedWords;
    bool g_filling = false;

    int Scale(int value)
    {
        return MulDiv(value, static_cast<int>(g_dpi), 96);
    }

    const wchar_t *DesignName(const BarLook::DesignInfo &info)
    {
        if (info.design == BarLook::kAuto)
            return Pick(L"Like Windows", L"Wie Windows");
        return TrayText::German() ? info.germanName : info.name;
    }

    const wchar_t *ColorName(int index)
    {
        switch (static_cast<BarLook::Part>(index))
        {
        case BarLook::Part::Background: return Pick(L"Background", L"Hintergrund");
        case BarLook::Part::Text: return Pick(L"Text", L"Schrift");
        case BarLook::Part::Highlight: return Pick(L"Highlighted", L"Hervorgehoben");
        default: return Pick(L"Frame", L"Rahmen");
        }
    }

    const wchar_t *PageName(int page)
    {
        switch (page)
        {
        case kGeneral: return Pick(L"General", L"Allgemein");
        case kLanguage: return Pick(L"Language", L"Sprache");
        case kAppearance: return Pick(L"Appearance", L"Aussehen");
        case kKeys: return Pick(L"Keys", L"Tasten");
        case kShortcuts: return Pick(L"Shortcuts", L"K\x00FCrzel");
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
        for (HFONT *font : { &g_font, &g_smallFont, &g_titleFont, &g_iconFont })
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
        // Windows' own symbols; on every Windows 10 and 11.
        LOGFONTW icon{};
        icon.lfHeight = -Scale(13);
        icon.lfCharSet = DEFAULT_CHARSET;
        wcscpy_s(icon.lfFaceName, L"Segoe MDL2 Assets");
        g_iconFont = CreateFontIndirectW(&icon);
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
        row.sub = sub != nullptr ? Label(page, sub, true) : nullptr;
        row.control = Toggle(page, id, title);
        return row;
    }

    HWND Button(int page, int id, const wchar_t *text)
    {
        return Add(page, L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, id);
    }

    std::wstring TextOf(HWND edit)
    {
        std::wstring text(static_cast<size_t>(GetWindowTextLengthW(edit)), L'\0');
        GetWindowTextW(edit, text.data(), static_cast<int>(text.size() + 1));
        return text;
    }

    // The magnifier in the left margin of a search field.
    LRESULT CALLBACK SearchFieldProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, SearchFieldProc, id);
        LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
        if (msg == WM_PAINT)
        {
            HDC dc = GetDC(hwnd);
            RECT area{};
            GetClientRect(hwnd, &area);
            area.right = Scale(28);
            HGDIOBJ old = SelectObject(dc, g_iconFont);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, SecondaryText());
            DrawTextW(dc, L"\xE721", 1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            SelectObject(dc, old);
            ReleaseDC(hwnd, dc);
        }
        return result;
    }

    // A search field above a list: the list follows with every letter
    // (EN_CHANGE), Esc empties it.
    HWND SearchField(int page, int id)
    {
        HWND edit = Add(page, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, id);
        SendMessageW(edit, EM_SETLIMITTEXT, 100, 0);
        SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Pick(L"Search", L"Suchen")));
        SetWindowSubclass(edit, SearchFieldProc, 1, 0);
        // Parts of words, not prose: no bar over the list, no correction.
        // (The Windows SDK has no import library for this function.)
        using SetInputScopeFn = HRESULT(WINAPI *)(HWND, InputScope);
        static const auto setInputScope = []() -> SetInputScopeFn
        {
            HMODULE msctf = LoadLibraryExW(L"msctf.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            return msctf != nullptr ? reinterpret_cast<SetInputScopeFn>(GetProcAddress(msctf, "SetInputScope")) : nullptr;
        }();
        if (setInputScope != nullptr)
            setInputScope(edit, IS_PRIVATE);
        return edit;
    }

    // "Sort:", right-aligned next to the drop-down.
    HWND SortLabel(int page)
    {
        HWND hwnd = Add(page, L"STATIC", Pick(L"Sort:", L"Sortieren:"), SS_RIGHT | SS_NOPREFIX);
        g_secondary.push_back(hwnd);
        return hwnd;
    }

    // "Newest first" / "A to Z", in SortOrder's order.
    HWND SortDropDown(int page, int id)
    {
        HWND box = Add(page, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, id);
        SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Pick(L"Newest first", L"Neueste zuerst")));
        SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Pick(L"A to Z", L"A bis Z")));
        return box;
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

    bool ShortcutWorks(Shortcuts::Action action)
    {
        return g_hooks.shortcutWorks == nullptr || g_hooks.shortcutWorks(action);
    }

    // "Strg+Umschalt+Q", and a note if another app owns it.
    std::wstring ShortcutNote(Shortcuts::Action action)
    {
        std::wstring shortcut = Shortcuts::Name(Shortcuts::Read(action), TrayText::German());
        if (ShortcutWorks(action))
            return shortcut;
        return shortcut + Pick(L" (in use by another app)", L" (von einer anderen App belegt)");
    }

    const wchar_t *ActionName(Shortcuts::Action action)
    {
        switch (action)
        {
        case Shortcuts::Action::TakeRight: return Pick(L"Take the right word", L"Rechtes Wort nehmen");
        case Shortcuts::Action::Keep: return Pick(L"Keep the word as typed", L"Getipptes Wort behalten");
        case Shortcuts::Action::ToggleEnabled: return Pick(L"Autocorrect on/off", L"Autokorrektur ein/aus");
        case Shortcuts::Action::SwitchLanguage: return Pick(L"Switch the language", L"Sprache wechseln");
        default: return Pick(L"Take the word in the middle", L"Wort in der Mitte nehmen");
        }
    }

    // What a field shows: the key, "(tap)" for Ctrl or Shift on its own.
    std::wstring FieldText(int index)
    {
        if (index == g_recording)
            return Pick(L"Press a key\x2026", L"Taste dr\x00FC" L"cken\x2026");
        Shortcuts::Action action = g_keyFields[index].action;
        if (action == Shortcuts::Action::Count)
            return Pick(L"Space", L"Leertaste");
        Shortcuts::Key key = Shortcuts::Read(action);
        std::wstring text = Shortcuts::Name(key, TrayText::German());
        if (key.IsTap())
            text += Pick(L" (tap)", L" (kurz tippen)");
        return text;
    }

    void CreateControls()
    {
        g_title = Add(-1, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | WS_VISIBLE);
        g_nav = Add(-1, L"LISTBOX", L"", LBS_OWNERDRAWFIXED | LBS_NOTIFY | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT |
            WS_TABSTOP | WS_VISIBLE, kIdNav);

        // General (the shortcut in its subtitle: UpdateStates)
        g_rowEnabled = MakeRow(kGeneral, kIdEnabled, Pick(L"Enabled", L"Aktiviert"), L"");
        g_rowAutoStart = MakeRow(kGeneral, kIdAutoStart, Pick(L"Start with Windows", L"Mit Windows starten"),
            Pick(L"Starts in the background when you sign in.", L"Startet nach der Anmeldung im Hintergrund."));
        g_rowShowPopup = MakeRow(kGeneral, kIdShowPopup, Pick(L"Show the bar", L"Leiste anzeigen"),
            Pick(L"The three words above the cursor. Without it, Space still corrects.",
                L"Die drei W\x00F6rter \x00FC" L"ber dem Cursor. Ohne Leiste korrigiert die Leertaste trotzdem."));
        g_rowSentenceStarts = MakeRow(kGeneral, kIdSentenceStarts, Pick(L"Capitalize sentence starts", L"Satzanf\x00E4nge gro\x00DFschreiben"),
            Pick(L"Off: only names still get a capital letter.",
                L"Aus: Nur Nomen und Namen bekommen noch einen Gro\x00DF" L"buchstaben."));
        g_guide = Button(kGeneral, kIdGuide, Pick(L"Open the quick guide", L"Kurzanleitung \x00F6" L"ffnen"));
        g_setupLink = Add(kGeneral, L"BUTTON", Pick(L"Open the setup again", L"Einrichtung noch einmal \x00F6" L"ffnen"),
            BS_OWNERDRAW | WS_TABSTOP, kIdSetupAgain);

        // Language: the languages written, then detection and the one to start with.
        g_writtenLabel = Label(kLanguage, Pick(L"I write in", L"Ich schreibe auf"));
        g_languageSearch = SearchField(kLanguage, kIdLanguageSearch);
        g_languagesEmpty = Label(kLanguage, Pick(L"No language found.", L"Keine Sprache gefunden."), true);
        g_writtenOrder = TrayLanguages::WrittenFirst();
        for (int i = 0; i < LanguageState::kLanguageCount; ++i)
        {
            g_written[i] = Add(kLanguage, L"BUTTON", TrayLanguages::Name(g_writtenOrder[i]), BS_CHECKBOX | WS_TABSTOP,
                kIdWrittenBase + i);
            // Right after its language, for the order of the Tab key.
            if (Languages::InfoOf(g_writtenOrder[i]).hasSpellings)
            {
                g_spelling = Add(kLanguage, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, kIdSpelling);
                for (const wchar_t *name : { Pick(L"Both spellings", L"Beide Schreibweisen"), Pick(L"American (color)", L"Amerikanisch (color)"),
                         Pick(L"British (colour)", L"Britisch (colour)") })
                {
                    SendMessageW(g_spelling, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
                }
            }
        }
        g_hinglish = Add(kLanguage, L"BUTTON", Pick(L"Hinglish: words stay as typed",
            L"Hinglisch: W\x00F6rter bleiben"), BS_CHECKBOX | WS_TABSTOP, kIdHinglish);
        g_rowAutoDetect = MakeRow(kLanguage, kIdAutoDetect, Pick(L"Detect the language", L"Sprache automatisch erkennen"),
            Pick(L"From the last words you typed, among the ticked languages.",
                L"An den zuletzt getippten W\x00F6rtern, unter den angekreuzten Sprachen."));
        g_rowLanguage.title = Label(kLanguage, Pick(L"Language", L"Sprache"));
        g_rowLanguage.sub = Label(kLanguage, L"", true);
        g_rowLanguage.control = Add(kLanguage, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, kIdLanguage);
        g_languageNote = Label(kLanguage, L"", true);

        // Appearance
        g_lookPreview = Add(kAppearance, L"STATIC", L"", SS_OWNERDRAW, kIdLookPreview);
        for (int i = 0; i < BarLook::kDesignCount; ++i)
            g_designs[i] = Add(kAppearance, L"BUTTON", DesignName(BarLook::kDesigns[i]), BS_OWNERDRAW | WS_TABSTOP, kIdDesignBase + i);
        g_colorsLabel = Label(kAppearance, Pick(L"Your own colors", L"Eigene Farben"));
        for (int i = 0; i < kColorCount; ++i)
            g_colors[i] = Add(kAppearance, L"BUTTON", ColorName(i), BS_OWNERDRAW | WS_TABSTOP, kIdColorBase + i);
        g_lookNote = Label(kAppearance, L"", true);
        g_lookFix = Button(kAppearance, kIdLookFix, Pick(L"Make it readable", L"Lesbar machen"));
        g_rowOpacity = {
            Label(kAppearance, Pick(L"Opacity", L"Deckkraft")),
            nullptr,
            Add(kAppearance, TRACKBAR_CLASSW, Pick(L"Opacity: background", L"Deckkraft: Hintergrund"), TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, kIdOpacitySlider)
        };
        g_opacitySliders[0] = g_rowOpacity.control;
        g_opacitySliders[1] = Add(kAppearance, TRACKBAR_CLASSW, Pick(L"Opacity: words", L"Deckkraft: W\x00F6rter"),
            TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, kIdWordsOpacitySlider);
        for (int i = 0; i < 2; ++i)
        {
            SendMessageW(g_opacitySliders[i], TBM_SETRANGE, FALSE, MAKELPARAM(i == 0 ? 0 : BarLook::kLeastWords, 100));
            SendMessageW(g_opacitySliders[i], TBM_SETPAGESIZE, 0, 10);
            g_opacityLabels[i] = Label(kAppearance, i == 0 ? Pick(L"Background", L"Hintergrund") : Pick(L"Words", L"W\x00F6rter"));
            g_opacityValues[i] = Label(kAppearance, L"");
        }
        g_rowCompact = MakeRow(kAppearance, kIdCompactSwitch, Pick(L"Compact bar", L"Kompakte Leiste"), nullptr);
        g_rowMargin = MakeRow(kAppearance, kIdMarginSwitch, Pick(L"Space around the highlighted word", L"Abstand um das hervorgehobene Wort"),
            nullptr);

        // Keys
        g_keysNote = Label(kKeys, Pick(L"Click a field, then press the new key. Esc cancels.",
            L"Feld anklicken, dann die neue Taste dr\x00FC" L"cken. Esc bricht ab."), true);
        const Shortcuts::Action actions[kKeyFieldCount] = { Shortcuts::Action::Count, Shortcuts::Action::TakeRight,
            Shortcuts::Action::Keep, Shortcuts::Action::ToggleEnabled, Shortcuts::Action::SwitchLanguage };
        for (int i = 0; i < kKeyFieldCount; ++i)
        {
            g_keyFields[i].action = actions[i];
            g_keyFields[i].title = Label(kKeys, ActionName(actions[i]));
            g_keyFields[i].field = Add(kKeys, kKeyFieldClass, ActionName(actions[i]),
                actions[i] == Shortcuts::Action::Count ? 0 : WS_TABSTOP, kIdKeyFieldBase + i);
        }
        g_keysMessage = Label(kKeys, L"", true);
        g_keysReset = Button(kKeys, kIdKeysReset, Pick(L"Restore the defaults", L"Standard wiederherstellen"));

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
        g_appsSortLabel = SortLabel(kApps);
        g_appsSort = SortDropDown(kApps, kIdAppsSort);

        // Shortcuts
        g_rowShortcuts = MakeRow(kShortcuts, kIdShortcutsOn, Pick(L"Write out shortcuts", L"K\x00FCrzel ausschreiben"),
            Pick(L"Space turns \"mfg\" into \"Mit freundlichen Gr\x00FC\x00DF" L"en\". Backspace right after brings the "
                L"shortcut back.", L"Leertaste macht aus \x201Emfg\x201C \x201EMit freundlichen Gr\x00FC\x00DF" L"en\x201C. "
                L"R\x00FC" L"cktaste direkt danach holt das K\x00FCrzel zur\x00FC" L"ck."));
        g_shortcutSearch = SearchField(kShortcuts, kIdShortcutSearch);
        g_shortcutList = Add(kShortcuts, WC_LISTVIEWW, L"", LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL |
            LVS_SHOWSELALWAYS | WS_TABSTOP | WS_BORDER, kIdShortcutList);
        ListView_SetExtendedListViewStyle(g_shortcutList, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        for (int i = 0; i < 3; ++i)
        {
            LVCOLUMNW shortcutColumn{};
            shortcutColumn.mask = LVCF_WIDTH | LVCF_SUBITEM;
            shortcutColumn.cx = 100;
            shortcutColumn.iSubItem = i;
            ListView_InsertColumn(g_shortcutList, i, &shortcutColumn);
        }
        g_shortcutsEmpty = Label(kShortcuts, Pick(L"No shortcut found.", L"Kein K\x00FCrzel gefunden."), true);
        g_shortcutTyped = Add(kShortcuts, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, kIdShortcutTyped);
        SendMessageW(g_shortcutTyped, EM_SETLIMITTEXT, kMaxShortcutTypedLength, 0);
        SendMessageW(g_shortcutTyped, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Pick(L"Shortcut", L"K\x00FCrzel")));
        g_shortcutExpansion = Add(kShortcuts, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER, kIdShortcutExpansion);
        SendMessageW(g_shortcutExpansion, EM_SETLIMITTEXT, kMaxShortcutExpansionLength, 0);
        SendMessageW(g_shortcutExpansion, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(Pick(L"becomes", L"wird zu")));
        g_shortcutAdd = Button(kShortcuts, kIdShortcutAdd, Pick(L"Add", L"Hinzuf\x00FCgen"));
        g_shortcutRemove = Button(kShortcuts, kIdShortcutRemove, Pick(L"Remove", L"Entfernen"));
        g_shortcutRestore = Button(kShortcuts, kIdShortcutRestore, Pick(L"Restore the shipped ones",
            L"Mitgelieferte zur\x00FC" L"ckholen"));
        g_shortcutMessage = Label(kShortcuts, L"", true);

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
        g_wordsSearch = SearchField(kWords, kIdWordsSearch);
        g_wordsSortLabel = SortLabel(kWords);
        g_wordsSort = SortDropDown(kWords, kIdWordsSort);
        g_wordsEmpty = Label(kWords, L"", true);
        g_forget = Button(kWords, kIdForget, Pick(L"Forget", L"Vergessen"));
        g_forgetAll = Button(kWords, kIdForgetAll, Pick(L"Forget all...", L"Alle vergessen..."));

        // Updates
        g_rowCheckUpdates = MakeRow(kUpdates, kIdCheckUpdates, Pick(L"Update automatically", L"Automatisch aktualisieren"),
            Pick(L"In the background, without notifications.", L"Im Hintergrund, ohne Meldung."));
        g_updateNow = Button(kUpdates, kIdUpdateNow, Pick(L"Update now", L"Jetzt aktualisieren"));
        // What "Update now" found: a gray line, never a notification.
        g_updateStatus = Label(kUpdates, L"", true);
        g_version = Label(kUpdates, L"", true);
        g_lastCheck = Label(kUpdates, L"", true);

        // Diagnostics (its own build only)
        g_rowDiagnostics = MakeRow(kDiagnostics, kIdDiagnostics,
            Pick(L"Record corrections to a local file", L"Korrekturen in eine lokale Datei schreiben"),
            Pick(L"Single words only, never sent anywhere.", L"Nur einzelne W\x00F6rter, wird nie verschickt."));
        g_diagnosticsOpen = Button(kDiagnostics, kIdDiagnosticsOpen, Pick(L"Open the file", L"Datei \x00F6" L"ffnen"));
        g_diagnosticsFolder = Button(kDiagnostics, kIdDiagnosticsFolder, Pick(L"Show in Explorer", L"Im Explorer zeigen"));
        g_diagnosticsClear = Button(kDiagnostics, kIdDiagnosticsClear, Pick(L"Clear the file...", L"Datei leeren..."));

        if (g_setup)
        {
            g_setupText = Add(-1, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | WS_VISIBLE);
            g_secondary.push_back(g_setupText);
            g_setupGuide = Add(kAppearance, L"BUTTON", Pick(L"Then open the quick guide (one page)",
                L"Danach die Kurzanleitung \x00F6" L"ffnen (eine Seite)"), BS_AUTOCHECKBOX | WS_TABSTOP, kIdSetupGuide);
            SendMessageW(g_setupGuide, BM_SETCHECK, BST_CHECKED, 0);
            g_setupBack = Add(-1, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP | WS_VISIBLE, kIdSetupBack);
            g_setupNext = Add(-1, L"BUTTON", L"", BS_DEFPUSHBUTTON | WS_TABSTOP | WS_VISIBLE, kIdSetupNext);
            ShowWindow(g_nav, SW_HIDE);
            g_notInSetup = { g_rowAutoDetect.title, g_rowAutoDetect.sub, g_rowAutoDetect.control, g_rowLanguage.title,
                g_rowLanguage.sub, g_rowLanguage.control, g_languageNote, g_rowOpacity.title,
                g_opacityLabels[0], g_opacityLabels[1], g_opacitySliders[0], g_opacitySliders[1], g_opacityValues[0],
                g_opacityValues[1], g_rowCompact.title, g_rowCompact.control,
                g_rowMargin.title, g_rowMargin.control };
        }
        else
        {
            g_coffee = Add(-1, L"BUTTON", Pick(L"Buy me a coffee", L"Kaffee spendieren"), BS_OWNERDRAW | WS_TABSTOP | WS_VISIBLE, kIdCoffee);
            g_star = Add(-1, L"BUTTON", Pick(L"Star on GitHub", L"Stern auf GitHub"), BS_OWNERDRAW | WS_TABSTOP | WS_VISIBLE, kIdStar);
        }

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
        if (g_setup)
        {
            x += kSetupMargin - kContentLeft;
            y += kSetupTop;
        }
        SetWindowPos(hwnd, nullptr, Scale(x), Scale(y), Scale(width), Scale(height), SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void PlaceSearch(HWND edit, int x, int y, int width)
    {
        Place(edit, x, y, width, 28);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN, MAKELPARAM(Scale(30), 0));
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

    // A lower one, for a title without a line below it.
    constexpr int kLowRowHeight = 36;
    void PlaceLowRow(const Row &row, int y)
    {
        constexpr int textWidth = kContentWidth - kToggleWidth - 24;
        Place(row.title, kContentLeft, y + (kLowRowHeight - 20) / 2, textWidth, 20);
        Place(row.control, kContentLeft + kContentWidth - kToggleWidth, y + (kLowRowHeight - kToggleHeight) / 2,
            kToggleWidth, kToggleHeight);
    }

    // The languages to tick: three columns, filled downwards, two more
    // places for the spelling of English and for Hinglish.
    constexpr int kLanguageRows = (LanguageState::kLanguageCount + 2 + 2) / 3;
    constexpr int kLanguagesTop = 68 + 42;
    constexpr int kLanguageColumn = 162;
    constexpr int kLanguageSearchLeft = 258;

    // Those the search finds, one after the other; the others hidden.
    void PlaceLanguages()
    {
        std::wstring search = TextOf(g_languageSearch);
        const bool shown = g_page == kLanguage;
        int place = 0;
        // Where the next one goes, and whether it is seen at all.
        auto put = [&](HWND control, bool found, int width) -> POINT
        {
            POINT at = { kContentLeft + 2 + place / kLanguageRows * kLanguageColumn, kLanguagesTop + place % kLanguageRows * 28 };
            ShowWindow(control, shown && found ? SW_SHOW : SW_HIDE);
            if (found)
            {
                Place(control, at.x, at.y, width, 24);
                ++place;
            }
            return at;
        };
        for (int i = 0; i < LanguageState::kLanguageCount; ++i)
        {
            const Languages::Info &info = Languages::InfoOf(g_writtenOrder[i]);
            bool found = ListSearch::MatchesLanguage(search, info);
            put(g_written[i], found, kLanguageColumn - 8);
            if (!info.hasSpellings)
                continue;
            // Below its language. Its height includes the open list.
            POINT at = put(g_spelling, found, 0);
            if (found)
                Place(g_spelling, at.x, at.y - 1, kLanguageColumn - 8, 200);
        }
        put(g_hinglish, ListSearch::MatchesHinglish(search), kContentWidth - 2 - 2 * kLanguageColumn);
        ShowWindow(g_languagesEmpty, shown && place == 0 ? SW_SHOW : SW_HIDE);
    }

    void Layout()
    {
        Place(g_nav, 12, 16, kNavWidth - 24, kCoffeeTop - 8 - 16);
        Place(g_coffee, 12, kCoffeeTop, kNavWidth - 24, kSupportHeight);
        Place(g_star, 12, kStarTop, kNavWidth - 24, kSupportHeight);
        Place(g_title, kContentLeft, 18, kContentWidth, 34);
        if (g_setup)
        {
            Place(g_title, kContentLeft, 24 - kSetupTop, kContentWidth, 34);
            Place(g_setupText, kContentLeft, 60 - kSetupTop, kContentWidth, 20);
            const int buttonsTop = kSetupButtonsTop - kSetupTop;
            Place(g_setupBack, kContentLeft, buttonsTop, 120, 32);
            Place(g_setupNext, kContentLeft + kContentWidth - 120, buttonsTop, 120, 32);
            Place(g_setupGuide, kContentLeft, buttonsTop - 48, kContentWidth, 24);
        }
        const int top = 68;

        PlaceRow(g_rowEnabled, top);
        PlaceRow(g_rowAutoStart, top + kRowHeight);
        PlaceRow(g_rowShowPopup, top + 2 * kRowHeight);
        PlaceRow(g_rowSentenceStarts, top + 3 * kRowHeight);
        Place(g_guide, kContentLeft, top + 4 * kRowHeight + 20, 200, 32);
        Place(g_setupLink, kContentLeft, kClientHeight - 24 - 24, 260, 24);

        Place(g_writtenLabel, kContentLeft, top + 8, 200, 20);
        PlaceSearch(g_languageSearch, kContentLeft + kLanguageSearchLeft, top + 4, kContentWidth - kLanguageSearchLeft);
        Place(g_languagesEmpty, kContentLeft, kLanguagesTop + 4, kContentWidth, 20);
        PlaceLanguages();
        constexpr int languageTop = kLanguagesTop + kLanguageRows * 28 + 12;
        static_assert(languageTop + 2 * kRowHeight + 12 + 20 <= kClientHeight, "The language page needs another column");
        PlaceRow(g_rowAutoDetect, languageTop);
        // A drop-down list's height includes the open list: placed by hand.
        PlaceRow(g_rowLanguage, languageTop + kRowHeight, 160, 28);
        Place(g_rowLanguage.control, kContentLeft + kContentWidth - 160, languageTop + kRowHeight + 17, 160, 200);
        Place(g_languageNote, kContentLeft, languageTop + 2 * kRowHeight + 12, kContentWidth, 20);

        Place(g_lookPreview, kContentLeft, top, kContentWidth, 56);
        constexpr int kDesignColumns = 5;
        constexpr int kDesignGap = 8;
        constexpr int kDesignWidth = (kContentWidth - (kDesignColumns - 1) * kDesignGap) / kDesignColumns;
        for (int i = 0; i < BarLook::kDesignCount; ++i)
            Place(g_designs[i], kContentLeft + i % kDesignColumns * (kDesignWidth + kDesignGap),
                top + 64 + i / kDesignColumns * 60, kDesignWidth, 54);
        Place(g_colorsLabel, kContentLeft, top + 188, kContentWidth, 20);
        // As wide as their names need, the rest shared out evenly.
        constexpr int kColorGap = 8;
        std::array<int, kColorCount> colorWidths{};
        int spare = kContentWidth - (kColorCount - 1) * kColorGap;
        HDC dc = GetDC(g_window);
        HGDIOBJ oldFont = SelectObject(dc, g_font);
        for (int i = 0; i < kColorCount; ++i)
        {
            SIZE size{};
            GetTextExtentPoint32W(dc, ColorName(i), static_cast<int>(wcslen(ColorName(i))), &size);
            colorWidths[i] = MulDiv(size.cx, 96, static_cast<int>(g_dpi)) + 1;
            spare -= colorWidths[i];
        }
        SelectObject(dc, oldFont);
        ReleaseDC(g_window, dc);
        int colorLeft = kContentLeft;
        for (int i = 0; i < kColorCount; ++i)
        {
            const int width = i + 1 < kColorCount ? colorWidths[i] + spare / kColorCount : kContentLeft + kContentWidth - colorLeft;
            Place(g_colors[i], colorLeft, top + 210, width, 40);
            colorLeft += width + kColorGap;
        }
        Place(g_lookNote, kContentLeft, top + 262, kContentWidth - 150, 20);
        Place(g_lookFix, kContentLeft + kContentWidth - 140, top + 256, 140, 28);
        constexpr int kOpacityTop = 290;
        Place(g_rowOpacity.title, kContentLeft, top + kOpacityTop + 7, kContentWidth - 300 - 24, 20);
        for (int i = 0; i < 2; ++i)
        {
            const int line = top + kOpacityTop + 6 + i * 28;
            Place(g_opacityLabels[i], kContentLeft + kContentWidth - 300, line + 1, 86, 20);
            Place(g_opacitySliders[i], kContentLeft + kContentWidth - 210, line + 6, 160, 24);
            Place(g_opacityValues[i], kContentLeft + kContentWidth - 44, line + 1, 44, 20);
        }
        PlaceLowRow(g_rowCompact, top + kOpacityTop + 66);
        PlaceLowRow(g_rowMargin, top + kOpacityTop + 66 + kLowRowHeight);

        constexpr int kKeyRow = 44;
        constexpr int kFieldWidth = 210;
        Place(g_keysNote, kContentLeft, top, kContentWidth, 20);
        for (int i = 0; i < kKeyFieldCount; ++i)
        {
            int y = top + 28 + i * kKeyRow;
            Place(g_keyFields[i].title, kContentLeft, y + 11, kContentWidth - kFieldWidth - 24, 20);
            Place(g_keyFields[i].field, kContentLeft + kContentWidth - kFieldWidth, y + 6, kFieldWidth, 32);
        }
        Place(g_keysMessage, kContentLeft, top + 28 + kKeyFieldCount * kKeyRow + 4, kContentWidth, 34);
        Place(g_keysReset, kContentLeft, top + 28 + kKeyFieldCount * kKeyRow + 44, 220, 32);

        // The sort drop-down on its own line above the list, at the right.
        // A drop-down list's height includes the open list: 120.
        constexpr int kSortWidth = 170;
        constexpr int kSortLabelWidth = 90;
        constexpr int kListTop = top + 44 + 36;
        Place(g_appsNote, kContentLeft, top, kContentWidth, 36);
        Place(g_appsSortLabel, kContentLeft + kContentWidth - kSortWidth - 8 - kSortLabelWidth, top + 48, kSortLabelWidth, 20);
        Place(g_appsSort, kContentLeft + kContentWidth - kSortWidth, top + 44, kSortWidth, 120);
        Place(g_apps, kContentLeft, kListTop, kContentWidth, kClientHeight - kListTop - 24);
        RECT list{};
        GetClientRect(g_apps, &list);
        ListView_SetColumnWidth(g_apps, 0, list.right - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi));

        Place(g_wordsNote, kContentLeft, top, kContentWidth, 36);
        PlaceSearch(g_wordsSearch, kContentLeft, top + 44, kContentWidth - kSortWidth - 8 - kSortLabelWidth);
        Place(g_wordsSortLabel, kContentLeft + kContentWidth - kSortWidth - 8 - kSortLabelWidth, top + 48, kSortLabelWidth, 20);
        Place(g_wordsSort, kContentLeft + kContentWidth - kSortWidth, top + 44, kSortWidth, 120);
        Place(g_words, kContentLeft, kListTop, kContentWidth, kClientHeight - kListTop - 24 - 44);
        GetClientRect(g_words, &list);
        ListView_SetColumnWidth(g_words, 0, list.right - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi));
        Place(g_wordsEmpty, kContentLeft + 12, kListTop + 12, kContentWidth - 24, 20);
        Place(g_forget, kContentLeft, kClientHeight - 24 - 32, 170, 32);
        Place(g_forgetAll, kContentLeft + 182, kClientHeight - 24 - 32, 170, 32);

        PlaceRow(g_rowShortcuts, top);
        constexpr int kShortcutSearchTop = top + kRowHeight + 6;
        constexpr int kShortcutListTop = kShortcutSearchTop + 36;
        constexpr int kShortcutButtonsTop = kClientHeight - 24 - 32;
        constexpr int kShortcutFieldsTop = kShortcutButtonsTop - 12 - 30;
        constexpr int kTypedWidth = 110;
        constexpr int kAddWidth = 130;
        PlaceSearch(g_shortcutSearch, kContentLeft, kShortcutSearchTop, kContentWidth);
        Place(g_shortcutsEmpty, kContentLeft + 12, kShortcutListTop + 12, kContentWidth - 24, 20);
        Place(g_shortcutList, kContentLeft, kShortcutListTop, kContentWidth, kShortcutFieldsTop - 12 - kShortcutListTop);
        GetClientRect(g_shortcutList, &list);
        int rest = list.right - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi);
        ListView_SetColumnWidth(g_shortcutList, 0, Scale(100));
        ListView_SetColumnWidth(g_shortcutList, 2, Scale(130));
        ListView_SetColumnWidth(g_shortcutList, 1, rest - Scale(230));
        Place(g_shortcutTyped, kContentLeft, kShortcutFieldsTop + 1, kTypedWidth, 28);
        Place(g_shortcutExpansion, kContentLeft + kTypedWidth + 8, kShortcutFieldsTop + 1,
            kContentWidth - kTypedWidth - 8 - kAddWidth - 8, 28);
        Place(g_shortcutAdd, kContentLeft + kContentWidth - kAddWidth, kShortcutFieldsTop, kAddWidth, 30);
        Place(g_shortcutRemove, kContentLeft, kShortcutButtonsTop, 150, 32);
        Place(g_shortcutRestore, kContentLeft + 162, kShortcutButtonsTop, 220, 32);
        Place(g_shortcutMessage, kContentLeft + 394, kShortcutButtonsTop - 2, kContentWidth - 394, 36);

        PlaceRow(g_rowCheckUpdates, top);
        Place(g_updateNow, kContentLeft, top + kRowHeight + 16, 190, 32);
        Place(g_updateStatus, kContentLeft + 202, top + kRowHeight + 22, kContentWidth - 202, 20);
        Place(g_version, kContentLeft, top + kRowHeight + 64, kContentWidth, 20);
        Place(g_lastCheck, kContentLeft, top + kRowHeight + 86, kContentWidth, 20);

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
        SortOrder order = ReadSortOrder(kSortAppsValue, SortOrder::Alphabetical);
        SendMessageW(g_appsSort, CB_SETCURSEL, static_cast<WPARAM>(order), 0);
        if (order == SortOrder::Newest)
        {
            // Excluded most recently first; then excluded apps without a
            // date (the defaults, or excluded before dates were kept); then
            // the open apps that aren't excluded. Each group by name.
            struct Key
            {
                int group;
                ULONGLONG since;
            };
            auto keyOf = [](const AppExclusions::App &app)
            {
                if (!AppExclusions::IsExcluded(app.exe))
                    return Key{ 2, 0 };
                ULONGLONG since = AppExclusions::ExcludedSince(app.exe);
                return Key{ since != 0 ? 0 : 1, since };
            };
            std::vector<std::pair<Key, AppExclusions::App>> keyed;
            for (const auto &app : g_listedApps)
                keyed.emplace_back(keyOf(app), app);
            std::stable_sort(keyed.begin(), keyed.end(), [](const auto &a, const auto &b)
            {
                if (a.first.group != b.first.group)
                    return a.first.group < b.first.group;
                return a.first.since > b.first.since;
            });
            g_listedApps.clear();
            for (auto &entry : keyed)
                g_listedApps.push_back(std::move(entry.second));
        }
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
        EnableWindow(g_forgetAll, g_anyWords); // all, whatever the search shows
    }

    void FillWords()
    {
        // The hook gives them newest first.
        std::vector<std::wstring> words = g_hooks.learnedWords != nullptr ? g_hooks.learnedWords() : std::vector<std::wstring>{};
        g_anyWords = !words.empty();
        // A checked word that's gone (forgotten in the menu) isn't checked any more.
        std::erase_if(g_checkedWords, [&](const std::wstring &word)
            { return std::find(words.begin(), words.end(), word) == words.end(); });
        std::wstring search = TextOf(g_wordsSearch);
        std::erase_if(words, [&](const std::wstring &word) { return !ListSearch::Matches(search, word); });
        SortOrder order = ReadSortOrder(kSortWordsValue, SortOrder::Newest);
        SendMessageW(g_wordsSort, CB_SETCURSEL, static_cast<WPARAM>(order), 0);
        if (order == SortOrder::Alphabetical)
            std::stable_sort(words.begin(), words.end(), AlphabeticallyBefore);
        if (words != g_listedWords || ListView_GetItemCount(g_words) != static_cast<int>(words.size()))
        {
            g_listedWords = words;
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
        SetWindowTextW(g_wordsEmpty, g_anyWords ? Pick(L"No learned word found.", L"Kein gelerntes Wort gefunden.")
            : Pick(L"No learned words yet.", L"Noch keine gelernten W\x00F6rter."));
        if (g_page == kWords)
            ShowWindow(g_wordsEmpty, g_listedWords.empty() ? SW_SHOW : SW_HIDE);
        UpdateForgetButton();
    }

    std::wstring DictionaryFolder()
    {
        wchar_t path[MAX_PATH] = {};
        DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring folder(path, length);
        size_t slash = folder.find_last_of(L'\\');
        return (slash == std::wstring::npos ? std::wstring() : folder.substr(0, slash + 1)) + L"dictionaries\\";
    }

    UserShortcuts ReadUserShortcuts()
    {
        UserShortcuts user;
        user.Parse(LearnedWordsFile::ReadShortcuts());
        return user;
    }

    void UpdateShortcutButtons()
    {
        std::wstring text = Pick(L"Remove", L"Entfernen");
        if (!g_checkedShortcuts.empty())
            text += L" (" + std::to_wstring(g_checkedShortcuts.size()) + L")";
        SetWindowTextW(g_shortcutRemove, text.c_str());
        EnableWindow(g_shortcutRemove, !g_checkedShortcuts.empty());
    }

    void FillShortcuts()
    {
        static const std::array<std::vector<TextShortcut>, Languages::kCount> shipped = []
        {
            std::array<std::vector<TextShortcut>, Languages::kCount> lists;
            for (const Languages::Info &info : Languages::kTable)
                lists[static_cast<int>(info.language)] = LoadShortcutList(DictionaryFolder() + info.code + L"_shortcuts.txt");
            return lists;
        }();
        unsigned written = LanguageState::LanguagesSetting();
        UserShortcuts user = ReadUserShortcuts();
        g_listedShortcuts.clear();
        auto isOwn = [&](const std::wstring &typed)
        {
            return std::any_of(user.own.begin(), user.own.end(), [&](const TextShortcut &own) { return own.typed == typed; });
        };
        for (const TextShortcut &own : user.own)
            g_listedShortcuts.push_back({ own.typed, own.expansion, 0 });
        // The shipped ones of the languages the user writes in, in the
        // order the language page lists them.
        for (LanguageState::Language language : TrayLanguages::InOrder())
        {
            if ((written & LanguageState::Bit(language)) == 0)
                continue;
            for (const TextShortcut &one : shipped[static_cast<int>(language)])
            {
                if (!user.IsRemoved(one.typed) && !isOwn(one.typed))
                    g_listedShortcuts.push_back({ one.typed, one.expansion, 1 + static_cast<int>(language) });
            }
        }
        // A checked one that's gone isn't checked any more.
        std::erase_if(g_checkedShortcuts, [&](const ListedShortcut &one)
            { return std::find(g_listedShortcuts.begin(), g_listedShortcuts.end(), one) == g_listedShortcuts.end(); });
        std::wstring search = TextOf(g_shortcutSearch);
        std::erase_if(g_listedShortcuts, [&](const ListedShortcut &one)
            { return !ListSearch::Matches(search, one.typed) && !ListSearch::Matches(search, one.expansion); });
        g_filling = true;
        SendMessageW(g_shortcutList, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(g_shortcutList);
        for (size_t i = 0; i < g_listedShortcuts.size(); ++i)
        {
            const ListedShortcut &shortcut = g_listedShortcuts[i];
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = const_cast<wchar_t *>(shortcut.typed.c_str());
            int index = ListView_InsertItem(g_shortcutList, &item);
            ListView_SetItemText(g_shortcutList, index, 1, const_cast<wchar_t *>(shortcut.expansion.c_str()));
            std::wstring kind = Pick(L"your own", L"eigenes");
            if (shortcut.kind != 0)
            {
                const Languages::Info &info = Languages::InfoOf(Languages::FromValue(shortcut.kind - 1));
                std::wstring upper = info.shortCode;
                for (wchar_t &c : upper)
                    c = static_cast<wchar_t>(std::towupper(c));
                kind = TrayText::German() ? L"mitgeliefert, " + upper : std::wstring(L"shipped, ") + info.englishName;
            }
            ListView_SetItemText(g_shortcutList, index, 2, const_cast<wchar_t *>(kind.c_str()));
            ListView_SetCheckState(g_shortcutList, index,
                std::find(g_checkedShortcuts.begin(), g_checkedShortcuts.end(), shortcut) != g_checkedShortcuts.end());
        }
        SendMessageW(g_shortcutList, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(g_shortcutList, nullptr, TRUE);
        g_filling = false;
        if (g_page == kShortcuts)
        {
            ShowWindow(g_shortcutRestore, user.removed.empty() ? SW_HIDE : SW_SHOW);
            ShowWindow(g_shortcutsEmpty, g_listedShortcuts.empty() && !search.empty() ? SW_SHOW : SW_HIDE);
        }
        UpdateShortcutButtons();
    }

    void SetShortcutMessage(const wchar_t *text)
    {
        SetWindowTextW(g_shortcutMessage, text);
    }

    void AddShortcut()
    {
        std::wstring typed = TextOf(g_shortcutTyped);
        std::wstring expansion = TextOf(g_shortcutExpansion);
        // Spaces around either part are a slip of the user, not meant.
        auto trim = [](std::wstring text)
        {
            size_t first = text.find_first_not_of(L' ');
            size_t last = text.find_last_not_of(L' ');
            return first == std::wstring::npos ? std::wstring() : text.substr(first, last - first + 1);
        };
        typed = trim(typed);
        expansion = trim(expansion);
        if (!IsValidShortcutTyped(typed))
        {
            SetShortcutMessage(Pick(L"A shortcut is 1 to 20 letters, no digits or spaces.",
                L"Ein K\x00FCrzel hat 1 bis 20 Buchstaben, keine Ziffern oder Leerzeichen."));
            SetFocus(g_shortcutTyped);
            return;
        }
        if (!IsValidShortcutExpansion(expansion))
        {
            SetShortcutMessage(Pick(L"Enter what it becomes.", L"Gib ein, was daraus werden soll."));
            SetFocus(g_shortcutExpansion);
            return;
        }
        UserShortcuts user = ReadUserShortcuts();
        user.Set(typed, expansion);
        if (!LearnedWordsFile::WriteShortcuts(user.Serialize()))
        {
            SetShortcutMessage(Pick(L"Couldn't save. Try again.", L"Konnte nicht speichern. Versuch es noch mal."));
            return;
        }
        SetWindowTextW(g_shortcutTyped, L"");
        SetWindowTextW(g_shortcutExpansion, L"");
        SetShortcutMessage(L"");
        SetWindowTextW(g_shortcutSearch, L""); // so the new one shows
        FillShortcuts();
        SetFocus(g_shortcutTyped);
    }

    void RemoveCheckedShortcuts()
    {
        if (g_checkedShortcuts.empty())
            return;
        UserShortcuts user = ReadUserShortcuts();
        for (const ListedShortcut &shortcut : g_checkedShortcuts)
            user.Remove(shortcut.typed, shortcut.kind != 0);
        if (!LearnedWordsFile::WriteShortcuts(user.Serialize()))
            SetShortcutMessage(Pick(L"Couldn't save. Try again.", L"Konnte nicht speichern. Versuch es noch mal."));
        FillShortcuts();
    }

    void RestoreShippedShortcuts()
    {
        UserShortcuts user = ReadUserShortcuts();
        user.removed.clear();
        if (!LearnedWordsFile::WriteShortcuts(user.Serialize()))
            SetShortcutMessage(Pick(L"Couldn't save. Try again.", L"Konnte nicht speichern. Versuch es noch mal."));
        FillShortcuts();
    }


    // The Appearance page for this choice, saved or not yet.
    void ShowOpacity(BarLook::Opacity opacity)
    {
        g_opacity = opacity;
        for (int i = 0; i < 2; ++i)
        {
            const int percent = i == 0 ? opacity.background : opacity.words;
            if (SendMessageW(g_opacitySliders[i], TBM_GETPOS, 0, 0) != percent)
                SendMessageW(g_opacitySliders[i], TBM_SETPOS, TRUE, percent);
            SetWindowTextW(g_opacityValues[i], (std::to_wstring(percent) + L" %").c_str());
        }
        InvalidateRect(g_lookPreview, nullptr, FALSE);
    }

    void ShowLook(const BarLook::Choice &choice)
    {
        g_choice = choice;
        g_look = HighlightColors::Resolve(choice);
        const BarLook::Problem problem = BarLook::ProblemOf(g_look);
        const bool ownText = choice.design == BarLook::kOwn && problem == BarLook::Problem::Text;
        const wchar_t *note = L"";
        g_lookNoteIsError = false;
        if (problem == BarLook::Problem::Text)
            note = Pick(L"The text is hard to read on this background.", L"Die Schrift ist auf diesem Hintergrund schwer zu lesen.");
        else if (problem == BarLook::Problem::Highlight && choice.design == BarLook::kOwn)
            note = Pick(L"The highlighted word hardly stands out.", L"Das hervorgehobene Wort f\x00E4llt kaum auf.");
        g_lookNoteIsError = *note != 0;
        SetWindowTextW(g_lookNote, note);
        ShowWindow(g_lookFix, g_page == kAppearance && ownText ? SW_SHOW : SW_HIDE);
        InvalidateRect(g_lookPreview, nullptr, FALSE);
        for (HWND design : g_designs)
            InvalidateRect(design, nullptr, FALSE);
        for (HWND color : g_colors)
            InvalidateRect(color, nullptr, FALSE);
    }

    void UpdateStates()
    {
        SetWindowTextW(g_rowEnabled.sub, (std::wstring(Pick(L"Corrects as you type in every app. Shortcut: ",
            L"Korrigiert beim Tippen in jeder App. Umschalten: ")) + ShortcutNote(Shortcuts::Action::ToggleEnabled)).c_str());
        SetWindowTextW(g_languageNote, (std::wstring(Pick(L"Switch at any time: ", L"Umschalten jederzeit: ")) +
            ShortcutNote(Shortcuts::Action::SwitchLanguage)).c_str());
        for (const KeyField &field : g_keyFields)
            InvalidateRect(field.field, nullptr, FALSE);
        SetToggle(g_rowEnabled.control, LanguageState::IsEnabledSetting());
        SetToggle(g_rowAutoStart.control, LanguageState::IsAutoStartEnabled());
        SetToggle(g_rowShowPopup.control, LanguageState::IsShowPopupSetting());
        SetToggle(g_rowSentenceStarts.control, LanguageState::IsSentenceStartsSetting());
        SetToggle(g_rowShortcuts.control, LanguageState::IsShortcutsSetting());

        bool detect = LanguageState::IsAutoDetectSetting();
        SetToggle(g_rowAutoDetect.control, detect);
        unsigned written = LanguageState::LanguagesSetting();
        for (int i = 0; i < LanguageState::kLanguageCount; ++i)
        {
            SendMessageW(g_written[i], BM_SETCHECK,
                (written & LanguageState::Bit(g_writtenOrder[i])) != 0 ? BST_CHECKED : BST_UNCHECKED, 0);
            if (Languages::InfoOf(g_writtenOrder[i]).hasSpellings)
                EnableWindow(g_spelling, (written & LanguageState::Bit(g_writtenOrder[i])) != 0);
        }
        SendMessageW(g_hinglish, BM_SETCHECK, LanguageState::IsHinglishSetting() ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_spelling, CB_SETCURSEL, static_cast<WPARAM>(LanguageState::SpellingSetting()), 0);
        LanguageState::Language selected = LanguageState::Read();
        g_languageChoices = TrayLanguages::Written();
        SendMessageW(g_rowLanguage.control, CB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < g_languageChoices.size(); ++i)
        {
            SendMessageW(g_rowLanguage.control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(TrayLanguages::Name(g_languageChoices[i])));
            if (g_languageChoices[i] == selected)
                SendMessageW(g_rowLanguage.control, CB_SETCURSEL, i, 0);
        }
        SetWindowTextW(g_rowLanguage.sub, detect
            ? Pick(L"Where it starts, until three words you type say otherwise.",
                L"Damit f\x00E4ngt es an, bis drei getippte W\x00F6rter etwas anderes zeigen.")
            : Pick(L"Always this one.", L"Gilt immer."));

        const LanguageState::BarStyle style = LanguageState::BarStyleSetting();
        ShowLook(style.colors);
        ShowOpacity(style.opacity);
        SetToggle(g_rowCompact.control, style.compact);
        SetToggle(g_rowMargin.control, style.highlightMargin);

        if (Updater::IsAvailableInThisBuild())
        {
            SetToggle(g_rowCheckUpdates.control, Updater::IsCheckingEnabled());
            const wchar_t *status = L"";
            switch (Updater::UpdateNowState())
            {
            case Updater::NowState::Checking: status = Pick(L"Checking...", L"Suche..."); break;
            case Updater::NowState::Installing:
                status = Pick(L"Installing in the background. Restarts by itself.",
                    L"Wird im Hintergrund installiert. Startet von selbst neu.");
                break;
            case Updater::NowState::UpToDate: status = Pick(L"Up to date.", L"Ist aktuell."); break;
            case Updater::NowState::CheckFailed:
                status = Pick(L"Couldn't check. Is the PC online?", L"Suche hat nicht geklappt. Ist der PC online?");
                break;
            case Updater::NowState::CantInstall:
                status = Pick(L"Couldn't install. Tried again later.", L"Installieren hat nicht geklappt. Neuer Versuch sp\x00E4ter.");
                break;
            default: break;
            }
            SetWindowTextW(g_updateStatus, status);
            SYSTEMTIME now{};
            GetLocalTime(&now);
            SetWindowTextW(g_lastCheck, LastCheck::Text(Updater::LastChecked(), now, TrayText::German()).c_str());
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
            {
                bool left = g_setup && std::find(g_notInSetup.begin(), g_notInSetup.end(), control.hwnd) != g_notInSetup.end();
                ShowWindow(control.hwnd, control.page == page && !left ? SW_SHOW : SW_HIDE);
            }
        }
        if (g_setup)
        {
            const bool first = page == kLanguage;
            SetWindowTextW(g_title, first ? Pick(L"Which languages do you write in?", L"In welchen Sprachen schreibst du?")
                : Pick(L"How should the bar look?", L"Wie soll die Leiste aussehen?"));
            SetWindowTextW(g_setupText, first
                ? g_setupAgain ? Pick(L"You can choose several.", L"Mehrere sind m\x00F6glich.")
                : Pick(L"Recognized from your Windows. You can choose several.",
                    L"Erkannt aus deinem Windows. Mehrere sind m\x00F6glich.")
                : Pick(L"You can change this at any time in the settings.", L"Du kannst das jederzeit in den Einstellungen \x00E4ndern."));
            SetWindowTextW(g_setupBack, first ? Pick(L"Skip", L"\x00DC" L"berspringen") : Pick(L"Back", L"Zur\x00FC" L"ck"));
            SetWindowTextW(g_setupNext, first ? Pick(L"Next", L"Weiter") : Pick(L"Done", L"Fertig"));
        }
        if (page == kLanguage)
        {
            g_writtenOrder = TrayLanguages::WrittenFirst();
            for (int i = 0; i < LanguageState::kLanguageCount; ++i)
            {
                SetWindowTextW(g_written[i], TrayLanguages::Name(g_writtenOrder[i]));
                // Behind its language for the Tab key.
                if (Languages::InfoOf(g_writtenOrder[i]).hasSpellings)
                    SetWindowPos(g_spelling, g_written[i], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
            SetWindowTextW(g_languageSearch, L"");
            PlaceLanguages();
        }
        if (page == kApps)
            FillApps();
        if (page == kWords)
        {
            g_listedWords.clear();
            g_checkedWords.clear();
            SetWindowTextW(g_wordsSearch, L"");
            FillWords();
        }
        if (page == kShortcuts)
        {
            SetShortcutMessage(L"");
            g_checkedShortcuts.clear();
            SetWindowTextW(g_shortcutSearch, L"");
            FillShortcuts();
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

    // Coffee in the yellow of the app's icon, the star in white.
    void DrawSupportButton(const DRAWITEMSTRUCT *item)
    {
        const bool coffee = item->CtlID == kIdCoffee;
        const bool pressed = (item->itemState & ODS_SELECTED) != 0;
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_navBrush);
        Gdiplus::Graphics graphics(item->hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush fill(Argb(WindowColors::Back(coffee ? (pressed ? RGB(240, 208, 48) : RGB(255, 225, 77))
            : pressed ? RGB(236, 236, 238) : RGB(255, 255, 255))));
        Gdiplus::Pen border(Argb(WindowColors::Text(coffee ? RGB(217, 187, 34) : RGB(205, 205, 210))), static_cast<float>((std::max)(1, Scale(1))));
        FillRoundRect(graphics, &fill, &border, Gdiplus::RectF(0, 0, static_cast<float>(r.right - r.left - 1),
            static_cast<float>(r.bottom - r.top - 1)), static_cast<float>(Scale(6)));

        // Symbol and text, centered together.
        wchar_t text[64] = {};
        GetWindowTextW(item->hwndItem, text, ARRAYSIZE(text));
        HGDIOBJ old = SelectObject(item->hDC, g_font);
        SIZE size{};
        GetTextExtentPoint32W(item->hDC, text, static_cast<int>(wcslen(text)), &size);
        const int symbol = Scale(18), gap = Scale(9);
        const int left = r.left + (r.right - r.left - symbol - gap - size.cx) / 2;
        const float top = static_cast<float>(r.top + (r.bottom - r.top - symbol) / 2);
        const COLORREF ink = WindowColors::Text(coffee ? RGB(15, 35, 64) : RGB(26, 26, 26));
        if (coffee)
            SupportIcons::DrawCup(graphics, static_cast<float>(left), top, static_cast<float>(symbol), Argb(ink));
        else
            SupportIcons::DrawStar(graphics, static_cast<float>(left), top, static_cast<float>(symbol), SupportIcons::kStarColor);
        graphics.Flush(Gdiplus::FlushIntentionSync);
        RECT area = r;
        area.left = left + symbol + gap;
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, ink);
        DrawTextW(item->hDC, text, -1, &area, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item->hDC, old);
        if (item->itemState & ODS_FOCUS)
        {
            RECT focus = r;
            InflateRect(&focus, -Scale(3), -Scale(3));
            DrawFocusRect(item->hDC, &focus);
        }
    }

    // Gray text that can be clicked: for what hardly anybody needs.
    void DrawQuietLink(const DRAWITEMSTRUCT *item)
    {
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        wchar_t text[64] = {};
        GetWindowTextW(item->hwndItem, text, ARRAYSIZE(text));
        HGDIOBJ old = SelectObject(item->hDC, g_smallFont);
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, (item->itemState & ODS_SELECTED) != 0 ? WindowColors::Text() : SecondaryText());
        DrawTextW(item->hDC, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item->hDC, old);
        if (item->itemState & ODS_FOCUS)
            DrawFocusRect(item->hDC, &r);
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
            Gdiplus::SolidBrush fill(Argb(Accent(), alpha));
            FillRoundRect(graphics, &fill, nullptr, pill, height / 2);
            Gdiplus::SolidBrush dot(Argb(WindowColors::OnAccent(), alpha));
            graphics.FillEllipse(&dot, 1 + width - Scale(4) - knob, 1 + (height - knob) / 2, knob, knob);
        }
        else
        {
            Gdiplus::Pen border(Argb(SecondaryText(), alpha), static_cast<float>((std::max)(1, Scale(1))));
            Gdiplus::SolidBrush fill(Argb(WindowColors::Back()));
            FillRoundRect(graphics, &fill, &border, pill, height / 2);
            Gdiplus::SolidBrush dot(Argb(SecondaryText(), alpha));
            float offKnob = knob - Scale(2);
            graphics.FillEllipse(&dot, 1.0f + Scale(5), 1 + (height - offKnob) / 2, offKnob, offKnob);
        }
        if (item->itemState & ODS_FOCUS)
        {
            RECT focus = r;
            DrawFocusRect(item->hDC, &focus);
        }
    }

    COLORREF Rgb(Bar::Color color) { return RGB(color.r, color.g, color.b); }

    Gdiplus::RectF RectOf(const RECT &r)
    {
        return Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top), static_cast<float>(r.right - r.left - 1),
            static_cast<float>(r.bottom - r.top - 1));
    }

    // The bar with this look as candidate_window.cpp draws it, in area's middle.
    void DrawBar(HDC dc, const RECT &area, const BarLook::Look &look, const std::array<const wchar_t *, 3> &words)
    {
        const LanguageState::BarStyle style = LanguageState::BarStyleSetting();
        const bool compact = style.compact;
        HFONT font = CreateFontW(-Bar::FontPixels(static_cast<int>(g_dpi), compact), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ old = SelectObject(dc, font);
        std::array<Bar::Size, 3> sizes{};
        for (int i = 0; i < 3; ++i)
        {
            SIZE size{};
            GetTextExtentPoint32W(dc, words[i], static_cast<int>(wcslen(words[i])), &size);
            sizes[i] = { size.cx, size.cy };
        }
        const Bar::Layout layout = Bar::LayOut(sizes, static_cast<int>(g_dpi), false, compact);
        const int left = area.left + (area.right - area.left - layout.size.width) / 2;
        const int top = area.top + (area.bottom - area.top - layout.size.height) / 2;
        const RECT bar{ left, top, left + layout.size.width, top + layout.size.height };
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            // Background and words fade each by its own share (bar_alpha.h).
            const BYTE alpha = static_cast<BYTE>(g_opacity.background * 255 / 100);
            const float radius = static_cast<float>(Scale(Bar::kCornerRadius));
            Gdiplus::SolidBrush background(Argb(Rgb(look.palette.background), alpha));
            Gdiplus::Pen border(Argb(Rgb(look.palette.border), alpha), 1.0f);
            FillRoundRect(graphics, &background, &border, RectOf(bar), radius);
        }
        {
            Gdiplus::Graphics graphics(dc);
            Gdiplus::SolidBrush line(Argb(Rgb(look.palette.divider), static_cast<BYTE>(g_opacity.background * 255 / 100)));
            for (int divider : layout.dividers)
                graphics.FillRectangle(&line, left + divider, top + 1, 1, layout.size.height - 2);
        }
        // The words with the highlight, on a copy of what is there so far;
        // the copy goes back by the words' share.
        const int width = layout.size.width, height = layout.size.height;
        HDC page = dc;
        dc = CreateCompatibleDC(page);
        HBITMAP copy = CreateCompatibleBitmap(page, width, height);
        HGDIOBJ oldCopy = SelectObject(dc, copy);
        HGDIOBJ oldFont = SelectObject(dc, font);
        BitBlt(dc, 0, 0, width, height, page, left, top, SRCCOPY);
        const Bar::Mark middle = Bar::Highlight(layout, 1, static_cast<int>(g_dpi), style.highlightMargin);
        {
            Gdiplus::Graphics graphics(dc);
            Gdiplus::SolidBrush active(Argb(Rgb(look.active.fill)));
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const Gdiplus::RectF place(static_cast<float>(middle.rect.left) - 0.5f, static_cast<float>(middle.rect.top) - 0.5f,
                static_cast<float>(middle.rect.right - middle.rect.left), static_cast<float>(middle.rect.bottom - middle.rect.top));
            if (middle.radius > 0)
                FillRoundRect(graphics, &active, nullptr, place, static_cast<float>(middle.radius));
            else
                graphics.FillRectangle(&active, place);
        }
        SetBkMode(dc, TRANSPARENT);
        for (int i = 0; i < 3; ++i)
        {
            const Bar::Rect &segment = layout.segments[i];
            RECT text{ segment.left, segment.top, segment.right, segment.bottom };
            SetTextColor(dc, Rgb(i == 1 ? look.active.text : look.palette.text));
            DrawTextW(dc, words[i], -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
        }
        GdiAlphaBlend(page, left, top, width, height, dc, 0, 0, width, height,
            { AC_SRC_OVER, 0, static_cast<BYTE>(g_opacity.words * 255 / 100), 0 });
        SelectObject(dc, oldFont);
        SelectObject(dc, oldCopy);
        DeleteObject(copy);
        DeleteDC(dc);
        SelectObject(page, old);
        DeleteObject(font);
    }

    // The bar as it is now, on a light and on a dark page.
    void DrawLookPreview(const DRAWITEMSTRUCT *item)
    {
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        RECT light = r, dark = r;
        light.right = dark.left = (r.left + r.right) / 2;
        {
            Gdiplus::Graphics graphics(item->hDC);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::SolidBrush darkPage(Gdiplus::Color(255, 32, 32, 36));
            Gdiplus::Pen edge(Argb(WindowColors::Text(RGB(215, 215, 220))), 1.0f);
            graphics.SetClip(Gdiplus::Rect(dark.left, dark.top, dark.right - dark.left, dark.bottom - dark.top));
            FillRoundRect(graphics, &darkPage, nullptr, RectOf(r), static_cast<float>(Scale(8)));
            graphics.ResetClip();
            FillRoundRect(graphics, nullptr, &edge, RectOf(r), static_cast<float>(Scale(8)));
        }
        const std::array<const wchar_t *, 3> words = TrayText::German()
            ? std::array<const wchar_t *, 3>{ L"\"sch\x00F6m\"", L"sch\x00F6n", L"sch\x00F6ne" }
            : std::array<const wchar_t *, 3>{ L"\"teh\"", L"the", L"tech" };
        DrawBar(item->hDC, light, g_look, words);
        DrawBar(item->hDC, dark, g_look, words);
    }

    // A tile's frame: the picked one's in blue, thicker with the focus.
    void DrawTileFrame(Gdiplus::Graphics &graphics, const RECT &r, bool selected, bool focus)
    {
        const float width = static_cast<float>(Scale(selected || focus ? 2 : 1));
        Gdiplus::Pen frame(selected ? Argb(Accent()) : focus ? Argb(SecondaryText()) : Argb(WindowColors::Text(RGB(215, 215, 220))), width);
        Gdiplus::RectF area = RectOf(r);
        area.Inflate(-width / 2, -width / 2);
        FillRoundRect(graphics, nullptr, &frame, area, static_cast<float>(Scale(7)));
    }

    // A design: its colors as a small bar, its name below.
    void DrawDesign(const DRAWITEMSTRUCT *item, int index)
    {
        const BarLook::DesignInfo &info = BarLook::kDesigns[index];
        BarLook::Choice choice = g_choice;
        choice.design = info.design;
        const BarLook::Look look = HighlightColors::Resolve(choice);
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        const int barLeft = (r.left + r.right) / 2 - Scale(35), barTop = r.top + Scale(8);
        const RECT bar{ barLeft, barTop, barLeft + Scale(70), barTop + Scale(24) };
        const bool margin = LanguageState::BarStyleSetting().highlightMargin;
        const int inset = margin ? Scale(3) : 0;
        const RECT marked{ barLeft + Scale(margin ? 38 : 35), barTop + inset, bar.right - inset, bar.bottom - inset };
        {
            Gdiplus::Graphics graphics(item->hDC);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            DrawTileFrame(graphics, r, info.design == g_choice.design, (item->itemState & ODS_FOCUS) != 0);
            Gdiplus::SolidBrush background(Argb(Rgb(look.palette.background)));
            Gdiplus::Pen border(Argb(Rgb(look.palette.border)), 1.0f);
            FillRoundRect(graphics, &background, &border, RectOf(bar), static_cast<float>(Scale(6)));
            Gdiplus::SolidBrush active(Argb(Rgb(look.active.fill)));
            if (margin)
            {
                FillRoundRect(graphics, &active, nullptr, RectOf(marked), static_cast<float>(Scale(4)));
            }
            else
            {
                // Up to the bar's own round corners.
                const Gdiplus::RectF place = RectOf(marked);
                const float size = static_cast<float>(2 * Scale(6));
                Gdiplus::GraphicsPath path;
                path.AddLine(place.X, place.GetBottom(), place.X, place.Y);
                path.AddArc(place.GetRight() - size, place.Y, size, size, 270, 90);
                path.AddArc(place.GetRight() - size, place.GetBottom() - size, size, size, 0, 90);
                path.CloseFigure();
                Gdiplus::Pen edge(&active, 1.0f);
                graphics.FillPath(&active, &path);
                graphics.DrawPath(&edge, &path);
                Gdiplus::SolidBrush nothing(Gdiplus::Color(0, 0, 0, 0));
                FillRoundRect(graphics, &nothing, &border, RectOf(bar), static_cast<float>(Scale(6)));
            }
        }
        HGDIOBJ old = SelectObject(item->hDC, g_smallFont);
        SetBkMode(item->hDC, TRANSPARENT);
        auto text = [&](RECT area, const wchar_t *what, COLORREF color)
        {
            SetTextColor(item->hDC, color);
            DrawTextW(item->hDC, what, -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        };
        text({ bar.left, bar.top, marked.left, bar.bottom }, L"Aa", Rgb(look.palette.text));
        text(marked, L"Aa", Rgb(look.active.text));
        text({ r.left + Scale(4), bar.bottom, r.right - Scale(4), r.bottom - Scale(2) }, DesignName(info), WindowColors::Text());
        SelectObject(item->hDC, old);
    }

    // One of the three colors: a dot and its name.
    void DrawColorButton(const DRAWITEMSTRUCT *item, int index)
    {
        const Bar::Color color = BarLook::ColorOf(g_look, static_cast<BarLook::Part>(index));
        RECT r = item->rcItem;
        FillRect(item->hDC, &r, g_whiteBrush);
        {
            Gdiplus::Graphics graphics(item->hDC);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            DrawTileFrame(graphics, r, false, (item->itemState & ODS_FOCUS) != 0);
            Gdiplus::SolidBrush dot(Argb(Rgb(color)));
            Gdiplus::Pen edge(Argb(WindowColors::Text(RGB(150, 150, 156))), 1.0f);
            const float size = static_cast<float>(Scale(22));
            const float y = r.top + (r.bottom - r.top - size) / 2;
            graphics.FillEllipse(&dot, static_cast<float>(r.left + Scale(9)), y, size, size);
            graphics.DrawEllipse(&edge, static_cast<float>(r.left + Scale(9)), y, size, size);
        }
        HGDIOBJ old = SelectObject(item->hDC, g_font);
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, WindowColors::Text());
        RECT text{ r.left + Scale(38), r.top, r.right, r.bottom };
        DrawTextW(item->hDC, ColorName(index), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item->hDC, old);
    }

    void PickLook(const BarLook::Choice &choice)
    {
        LanguageState::BarStyle style = LanguageState::BarStyleSetting();
        style.colors = choice;
        LanguageState::WriteBarStyle(style);
        ShowLook(choice);
    }

    // The color picker below one of the colors. Every change starts
    // from what was there before, so trying colors leaves nothing behind.
    void PickColor(int index, bool offScreen = false)
    {
        const BarLook::Choice before = g_choice;
        const BarLook::Look lookBefore = g_look;
        const BarLook::Part part = static_cast<BarLook::Part>(index);
        ColorPicker::Request request;
        request.owner = g_window;
        GetWindowRect(g_colors[index], &request.anchor);
        request.dpi = g_dpi;
        request.font = g_font;
        request.smallFont = g_smallFont;
        request.title = ColorName(index);
        request.color = BarLook::ColorOf(g_look, part);
        request.forHighlight = part == BarLook::Part::Highlight;
        if (part == BarLook::Part::Highlight || part == BarLook::Part::Frame)
        {
            request.automaticText = request.forHighlight ? Pick(L"Windows accent", L"Windows-Akzent") : Pick(L"Automatic", L"Automatisch");
            request.automatic = BarLook::ColorOf(HighlightColors::Resolve(BarLook::WithColor(before, lookBefore, part, std::nullopt)), part);
        }
        request.offScreen = offScreen;
        if (!offScreen)
        {
            request.changed = [=](std::optional<Bar::Color> color) { PickLook(BarLook::WithColor(before, lookBefore, part, color)); };
            request.closed = [=](bool cancelled)
            {
                if (cancelled)
                    PickLook(before);
            };
        }
        ColorPicker::Open(reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(g_window, GWLP_HINSTANCE)), request);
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
            Gdiplus::SolidBrush back(Argb(WindowColors::Accent(RGB(230, 230, 232))));
            FillRoundRect(graphics, &back, nullptr,
                Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + Scale(2)),
                    static_cast<float>(r.right - r.left - 1), static_cast<float>(r.bottom - r.top - Scale(4))),
                static_cast<float>(Scale(5)));
            Gdiplus::SolidBrush bar(Argb(Accent()));
            FillRoundRect(graphics, &bar, nullptr,
                Gdiplus::RectF(static_cast<float>(r.left), static_cast<float>(r.top + Scale(10)),
                    static_cast<float>(Scale(3)), static_cast<float>(r.bottom - r.top - Scale(20))),
                static_cast<float>(Scale(1)));
        }
        wchar_t text[64] = {};
        SendMessageW(item->hwndItem, LB_GETTEXT, item->itemID, reinterpret_cast<LPARAM>(text));
        SetBkMode(item->hDC, TRANSPARENT);
        SetTextColor(item->hDC, selected ? WindowColors::OnAccent(RGB(26, 26, 26)) : WindowColors::Text());
        HGDIOBJ old = SelectObject(item->hDC, g_font);
        RECT textRect = r;
        textRect.left += Scale(14);
        DrawTextW(item->hDC, text, -1, &textRect, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item->hDC, old);
    }

    void SetKeysMessage(const std::wstring &text, bool error)
    {
        g_keysMessageIsError = error;
        SetWindowTextW(g_keysMessage, text.c_str());
        InvalidateRect(g_keysMessage, nullptr, TRUE);
    }

    void StopRecording()
    {
        if (g_recording < 0)
            return;
        HWND field = g_keyFields[g_recording].field;
        g_recording = -1;
        if (g_hooks.pauseHotkeys != nullptr)
            g_hooks.pauseHotkeys(false);
        InvalidateRect(field, nullptr, FALSE);
    }

    void StartRecording(int index)
    {
        if (g_keyFields[index].action == Shortcuts::Action::Count)
            return;
        StopRecording();
        g_recording = index;
        g_recordModifier = 0;
        g_recordOnlyModifier = false;
        // So the field gets Ctrl+Shift+Q rather than the shortcut acting.
        if (g_hooks.pauseHotkeys != nullptr)
            g_hooks.pauseHotkeys(true);
        SetFocus(g_keyFields[index].field);
        SetKeysMessage(L"", false);
        InvalidateRect(g_keyFields[index].field, nullptr, FALSE);
    }

    // The key recorded: kept if it may do the action, else why not.
    void Recorded(Shortcuts::Key key)
    {
        Shortcuts::Action action = g_keyFields[g_recording].action;
        StopRecording();
        bool german = TrayText::German();
        std::wstring name = Shortcuts::Name(key, german);
        switch (Shortcuts::Check(action, key))
        {
        case Shortcuts::Problem::None:
        {
            bool ok = g_hooks.setShortcut != nullptr ? g_hooks.setShortcut(action, key) : (Shortcuts::Write(action, key), true);
            if (ok)
                SetKeysMessage(L"", false);
            else
                SetKeysMessage(name + Pick(L" is in use by another app. The old key stays.",
                    L" ist von einer anderen App belegt. Die alte Taste bleibt."), true);
            break;
        }
        case Shortcuts::Problem::TypesText:
            SetKeysMessage(name + Pick(L" types a character. Take one with Ctrl or Alt, Tab or an F key.",
                L" tippt ein Zeichen. Nimm eine mit Strg oder Alt, Tab oder eine F-Taste."), true);
            break;
        case Shortcuts::Problem::Reserved:
            SetKeysMessage(name + Pick(L" is needed for typing. Take another key.",
                L" braucht man zum Schreiben. Nimm eine andere Taste."), true);
            break;
        case Shortcuts::Problem::NeedsModifier:
            SetKeysMessage(Pick(L"This one needs Ctrl or Alt with it, like Ctrl+Shift+Q, or an F key.",
                L"Hier braucht es Strg oder Alt dazu, wie Strg+Umschalt+Q, oder eine F-Taste."), true);
            break;
        case Shortcuts::Problem::NotATap:
            SetKeysMessage(Pick(L"Alt or the Windows key alone open menus. Take another key.",
                L"Alt oder die Windows-Taste allein \x00F6" L"ffnen Men\x00FCs. Nimm eine andere Taste."), true);
            break;
        case Shortcuts::Problem::TakenByOther:
            SetKeysMessage(name + Pick(L" already does \x201C", L" macht schon \x201E") +
                ActionName(Shortcuts::Holder(key, action)) + Pick(L"\x201D.", L"\x201C."), true);
            break;
        }
        UpdateStates();
    }

    int FieldIndex(HWND hwnd)
    {
        for (int i = 0; i < kKeyFieldCount; ++i)
        {
            if (g_keyFields[i].field == hwnd)
                return i;
        }
        return -1;
    }

    UINT HeldModifiers()
    {
        return (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) |
            (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0);
    }

    UINT GenericModifier(WPARAM vk)
    {
        switch (vk)
        {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
        case VK_MENU: case VK_LMENU: case VK_RMENU: return VK_MENU;
        case VK_LWIN: case VK_RWIN: return VK_LWIN;
        default: return 0;
        }
    }

    void DrawKeyField(HWND hwnd, HDC dc)
    {
        int index = FieldIndex(hwnd);
        RECT r{};
        GetClientRect(hwnd, &r);
        FillRect(dc, &r, g_whiteBrush);
        if (index < 0)
            return;
        bool fixed = g_keyFields[index].action == Shortcuts::Action::Count;
        bool recording = index == g_recording;
        bool focused = GetFocus() == hwnd;
        bool broken = !fixed && !ShortcutWorks(g_keyFields[index].action);
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::SolidBrush fill(Argb(WindowColors::Back(fixed ? RGB(245, 245, 246) : RGB(251, 251, 252))));
        float width = recording || focused ? static_cast<float>(Scale(2)) : 1.0f;
        Gdiplus::Pen edge(recording || focused ? Argb(Accent()) : Argb(WindowColors::Text(RGB(200, 200, 204))), width);
        FillRoundRect(graphics, &fill, &edge, Gdiplus::RectF(width / 2, width / 2,
            static_cast<float>(r.right) - width - 1, static_cast<float>(r.bottom) - width - 1), static_cast<float>(Scale(5)));
        std::wstring text = FieldText(index);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, recording ? Accent() : fixed ? SecondaryText() : broken ? ErrorText() : WindowColors::Text());
        HGDIOBJ old = SelectObject(dc, g_font);
        DrawTextW(dc, text.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);
    }

    LRESULT CALLBACK KeyFieldProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        int index = FieldIndex(hwnd);
        bool recording = index >= 0 && index == g_recording;
        switch (msg)
        {
        case WM_PAINT:
        {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(hwnd, &paint);
            DrawKeyField(hwnd, dc);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
            if (index >= 0)
                StartRecording(index);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            if (msg == WM_KILLFOCUS && recording)
                StopRecording();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_GETDLGCODE:
        {
            if (recording)
                return DLGC_WANTALLKEYS;
            // Space or Enter on the focused field starts recording.
            auto *message = reinterpret_cast<const MSG *>(lParam);
            if (message != nullptr && message->message == WM_KEYDOWN &&
                (message->wParam == VK_SPACE || message->wParam == VK_RETURN))
            {
                return DLGC_WANTMESSAGE;
            }
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
        {
            if (!recording)
            {
                if (index >= 0 && (wParam == VK_SPACE || wParam == VK_RETURN))
                    StartRecording(index);
                return msg == WM_SYSKEYDOWN ? DefWindowProcW(hwnd, msg, wParam, lParam) : 0;
            }
            if (lParam & (1 << 30))
                return 0; // held down: repeats
            if (wParam == VK_PROCESSKEY)
            {
                // An input method took the key; ask for the one pressed.
                wParam = ImmGetVirtualKey(hwnd);
                if (wParam == 0 || wParam == VK_PROCESSKEY)
                    return 0;
            }
            UINT modifier = GenericModifier(wParam);
            if (modifier != 0)
            {
                // The first modifier may become a tap; a second one makes
                // it a combination still to come.
                g_recordOnlyModifier = g_recordModifier == 0;
                g_recordModifier = g_recordModifier == 0 ? modifier : g_recordModifier;
                return 0;
            }
            UINT held = HeldModifiers();
            if (wParam == VK_ESCAPE && held == 0)
            {
                StopRecording();
                return 0;
            }
            g_recordOnlyModifier = false;
            Recorded(Shortcuts::Key{ static_cast<UINT>(wParam), held });
            return 0;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP:
        {
            if (!recording)
                return msg == WM_SYSKEYUP ? DefWindowProcW(hwnd, msg, wParam, lParam) : 0;
            UINT modifier = GenericModifier(wParam);
            if (modifier != 0 && g_recordOnlyModifier && modifier == g_recordModifier)
                Recorded(Shortcuts::Key{ modifier, 0 });
            else if (modifier != 0 && HeldModifiers() == 0)
            {
                g_recordModifier = 0; // several modifiers and no key: try again
                g_recordOnlyModifier = false;
            }
            return 0;
        }
        case WM_CHAR:
        case WM_SYSCHAR:
            return recording ? 0 : DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void OnCommand(int id, int code)
    {
        if (id >= kIdWrittenBase && id < kIdWrittenBase + LanguageState::kLanguageCount)
        {
            Send(kMenuIdWrittenBase + static_cast<UINT>(g_writtenOrder[id - kIdWrittenBase]));
            FillShortcuts();
            return;
        }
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
        case kIdStar: Send(kMenuIdStar); break;
        case kIdCoffee: Send(kMenuIdCoffee); break;
        case kIdAutoStart: Send(kMenuIdAutoStart); break;
        case kIdShowPopup: Send(kMenuIdShowPopup); break;
        case kIdSentenceStarts: Send(kMenuIdSentenceStarts); break;
        case kIdGuide: Send(kMenuIdGuide); break;
        case kIdSetupAgain:
            // One window at a time: this one closes, the tray opens the other.
            PostMessageW(g_hooks.tray, WM_COMMAND, kMenuIdSetup, 0);
            DestroyWindow(g_window);
            break;
        case kIdAutoDetect: Send(kMenuIdAutoDetect); break;
        case kIdHinglish: Send(kMenuIdHinglish); break;
        case kIdSpelling:
            if (code == CBN_SELCHANGE)
            {
                LRESULT index = SendMessageW(g_spelling, CB_GETCURSEL, 0, 0);
                if (index >= 0)
                    Send(kMenuIdSpellingBase + static_cast<UINT>(index));
            }
            break;
        case kIdLanguage:
            if (code == CBN_SELCHANGE)
            {
                LRESULT index = SendMessageW(g_rowLanguage.control, CB_GETCURSEL, 0, 0);
                if (index >= 0 && static_cast<size_t>(index) < g_languageChoices.size())
                {
                    Send(kMenuIdSelectBase + static_cast<UINT>(g_languageChoices[index]));
                }
            }
            break;
        case kIdLookFix:
        {
            BarLook::Choice choice = g_choice;
            choice.ownText = BarLook::ReadableOn(g_look.palette.background);
            PickLook(choice);
            break;
        }
        case kIdCompactSwitch:
        {
            LanguageState::BarStyle style = LanguageState::BarStyleSetting();
            style.compact = !style.compact;
            LanguageState::WriteBarStyle(style);
            UpdateStates();
            break;
        }
        case kIdMarginSwitch:
        {
            LanguageState::BarStyle style = LanguageState::BarStyleSetting();
            style.highlightMargin = !style.highlightMargin;
            LanguageState::WriteBarStyle(style);
            UpdateStates();
            break;
        }
        case kIdAppsSort:
            if (code == CBN_SELCHANGE)
            {
                WriteSortOrder(kSortAppsValue, SendMessageW(g_appsSort, CB_GETCURSEL, 0, 0) == 1
                    ? SortOrder::Alphabetical : SortOrder::Newest);
                FillApps();
            }
            break;
        case kIdWordsSort:
            if (code == CBN_SELCHANGE)
            {
                WriteSortOrder(kSortWordsValue, SendMessageW(g_wordsSort, CB_GETCURSEL, 0, 0) == 1
                    ? SortOrder::Alphabetical : SortOrder::Newest);
                FillWords();
            }
            break;
        case kIdWordsSearch:
            if (code == EN_CHANGE)
                FillWords();
            break;
        case kIdLanguageSearch:
            if (code == EN_CHANGE)
                PlaceLanguages();
            break;
        case kIdShortcutSearch:
            if (code == EN_CHANGE)
                FillShortcuts();
            break;
        case kIdKeysReset:
        {
            std::wstring failed;
            for (int i = 0; i < static_cast<int>(Shortcuts::Action::Count); ++i)
            {
                auto action = static_cast<Shortcuts::Action>(i);
                Shortcuts::Key key = Shortcuts::Default(action);
                bool ok = g_hooks.setShortcut != nullptr ? g_hooks.setShortcut(action, key) : (Shortcuts::Write(action, key), true);
                if (!ok)
                    failed = Shortcuts::Name(key, TrayText::German());
            }
            SetKeysMessage(failed.empty() ? Pick(L"The default keys are back.", L"Die Standardtasten sind zur\x00FC" L"ck.")
                : failed + Pick(L" is in use by another app.", L" ist von einer anderen App belegt."), !failed.empty());
            UpdateStates();
            break;
        }
        case kIdShortcutsOn:
            LanguageState::WriteShortcuts(!LanguageState::IsShortcutsSetting());
            UpdateStates();
            break;
        case kIdShortcutAdd: AddShortcut(); break;
        case kIdShortcutRemove: RemoveCheckedShortcuts(); break;
        case kIdShortcutRestore: RestoreShippedShortcuts(); break;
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
        case kIdDiagnostics: Send(kMenuIdDiagnostics); break;
        case kIdDiagnosticsOpen: Send(kMenuIdDiagnosticsOpen); break;
        case kIdDiagnosticsFolder: Send(kMenuIdDiagnosticsFolder); break;
        case kIdDiagnosticsClear: Send(kMenuIdDiagnosticsClear); break;
        case kIdSetupBack:
            if (g_page == kLanguage)
                DestroyWindow(g_window); // "Skip"
            else
                ShowPage(kLanguage);
            break;
        case IDOK: // Enter in a field
        case kIdSetupNext:
            if (!g_setup)
                break;
            if (g_page == kLanguage)
            {
                ShowPage(kAppearance);
                break;
            }
            if (SendMessageW(g_setupGuide, BM_GETCHECK, 0, 0) == BST_CHECKED)
                Send(kMenuIdGuide);
            DestroyWindow(g_window);
            break;
        case IDCANCEL:
            // Esc in a search field with text empties it, the next one closes.
            if (HWND focus = GetFocus(); (focus == g_wordsSearch || focus == g_shortcutSearch || focus == g_languageSearch) &&
                GetWindowTextLengthW(focus) > 0)
            {
                SetWindowTextW(focus, L"");
                break;
            }
            DestroyWindow(g_window);
            break;
        default:
            if (id >= kIdDesignBase && id < kIdDesignBase + BarLook::kDesignCount && code == BN_CLICKED)
            {
                BarLook::Choice choice = g_choice;
                choice.design = BarLook::kDesigns[id - kIdDesignBase].design;
                PickLook(choice);
            }
            if (id >= kIdColorBase && id < kIdColorBase + kColorCount && code == BN_CLICKED)
                PickColor(id - kIdColorBase);
            break;
        }
    }

    void MakeBrushes()
    {
        for (HBRUSH *brush : { &g_whiteBrush, &g_navBrush })
        {
            if (*brush != nullptr)
                DeleteObject(*brush);
        }
        g_whiteBrush = CreateSolidBrush(WindowColors::Back());
        g_navBrush = CreateSolidBrush(NavBackground());
    }

    // Which of the two steps this is, between the buttons.
    void DrawSetupDots(HDC dc)
    {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        for (int step = 0; step < 2; ++step)
        {
            const bool now = (g_page == kLanguage) == (step == 0);
            Gdiplus::SolidBrush brush(now ? Argb(Accent()) : Argb(WindowColors::Text(RGB(205, 205, 210))));
            const float size = static_cast<float>(Scale(8));
            graphics.FillEllipse(&brush, static_cast<float>(Scale(kSetupWidth / 2 - 12 + step * 16)),
                static_cast<float>(Scale(kSetupButtonsTop + 12)), size, size);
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
            if (header->hwndFrom == g_shortcutList && header->code == LVN_ITEMCHANGED && !g_filling)
            {
                auto *change = reinterpret_cast<NMLISTVIEW *>(lParam);
                bool checkChanged = (change->uChanged & LVIF_STATE) &&
                    ((change->uNewState ^ change->uOldState) & LVIS_STATEIMAGEMASK) && change->uOldState != 0;
                if (checkChanged && change->iItem >= 0 && static_cast<size_t>(change->iItem) < g_listedShortcuts.size())
                {
                    const ListedShortcut &shortcut = g_listedShortcuts[change->iItem];
                    std::erase(g_checkedShortcuts, shortcut);
                    if (ListView_GetCheckState(g_shortcutList, change->iItem))
                        g_checkedShortcuts.push_back(shortcut);
                    UpdateShortcutButtons();
                }
            }
            if (header->hwndFrom == g_shortcutList && header->code == NM_CLICK)
            {
                auto *click = reinterpret_cast<NMITEMACTIVATE *>(lParam);
                LVHITTESTINFO hit{};
                hit.pt = click->ptAction;
                int index = ListView_SubItemHitTest(g_shortcutList, &hit);
                if (index >= 0 && !(hit.flags & LVHT_ONITEMSTATEICON))
                    ListView_SetCheckState(g_shortcutList, index, !ListView_GetCheckState(g_shortcutList, index));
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
            else if (item->CtlID == kIdLookPreview)
                DrawLookPreview(item);
            else if (item->CtlID >= kIdDesignBase && item->CtlID < kIdDesignBase + BarLook::kDesignCount)
                DrawDesign(item, static_cast<int>(item->CtlID - kIdDesignBase));
            else if (item->CtlID >= kIdColorBase && item->CtlID < kIdColorBase + kColorCount)
                DrawColorButton(item, static_cast<int>(item->CtlID - kIdColorBase));
            else if (item->CtlID == kIdSetupAgain)
                DrawQuietLink(item);
            else if (item->CtlID == kIdCoffee || item->CtlID == kIdStar)
                DrawSupportButton(item);
            else
                DrawToggle(item);
            return TRUE;
        }

        case WM_HSCROLL:
            if (lParam != 0 && (reinterpret_cast<HWND>(lParam) == g_opacitySliders[0]
                || reinterpret_cast<HWND>(lParam) == g_opacitySliders[1]))
            {
                const BarLook::Opacity opacity{ static_cast<int>(SendMessageW(g_opacitySliders[0], TBM_GETPOS, 0, 0)),
                    static_cast<int>(SendMessageW(g_opacitySliders[1], TBM_GETPOS, 0, 0)) };
                if (opacity != g_opacity)
                {
                    LanguageState::BarStyle style = LanguageState::BarStyleSetting();
                    style.opacity = opacity;
                    LanguageState::WriteBarStyle(style);
                    ShowOpacity(opacity);
                }
                return 0;
            }
            break;

        // A contrast theme switched on, off or for another one.
        case WM_SYSCOLORCHANGE:
        case WM_SETTINGCHANGE:
            if (WindowColors::Refresh() || WindowColors::IsContrast() || msg == WM_SYSCOLORCHANGE)
            {
                MakeBrushes();
                // Windows' own controls hear of new colors only through us.
                if (msg == WM_SYSCOLORCHANGE)
                {
                    for (const Placed &control : g_controls)
                        SendMessageW(control.hwnd, WM_SYSCOLORCHANGE, 0, 0);
                }
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            }
            break;

        case WM_CTLCOLORSTATIC:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            HWND control = reinterpret_cast<HWND>(lParam);
            bool secondary = std::find(g_secondary.begin(), g_secondary.end(), control) != g_secondary.end();
            bool error = (control == g_keysMessage && g_keysMessageIsError) || (control == g_lookNote && g_lookNoteIsError);
            SetTextColor(dc, error ? ErrorText() : secondary ? SecondaryText() : WindowColors::Text());
            SetBkColor(dc, WindowColors::Back());
            return reinterpret_cast<LRESULT>(g_whiteBrush);
        }

        case WM_CTLCOLORLISTBOX:
            if (reinterpret_cast<HWND>(lParam) == g_nav)
            {
                SetBkColor(reinterpret_cast<HDC>(wParam), NavBackground());
                return reinterpret_cast<LRESULT>(g_navBrush);
            }
            break;

        case WM_ERASEBKGND:
        {
            HDC dc = reinterpret_cast<HDC>(wParam);
            RECT client{};
            GetClientRect(hwnd, &client);
            if (g_setup)
            {
                FillRect(dc, &client, g_whiteBrush);
                DrawSetupDots(dc);
                return 1;
            }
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
            StopRecording();
            ColorPicker::Close();
            g_window = nullptr;
            g_controls.clear();
            g_secondary.clear();
            g_listedApps.clear();
            g_listedWords.clear();
            g_checkedWords.clear();
            g_notInSetup.clear();
            g_setup = false;
            g_coffee = nullptr;
            g_star = nullptr;
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

namespace
{
    void Open(HINSTANCE instance, const SettingsWindow::Hooks &hooks, bool setup)
    {
        g_hooks = hooks;
        if (g_window != nullptr)
        {
            ShowWindow(g_window, SW_RESTORE);
            SetForegroundWindow(g_window);
            UpdateStates();
            return;
        }

        g_setup = setup;
        static bool registered = false;
        if (!registered)
        {
            INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_LINK_CLASS };
            InitCommonControlsEx(&controls);
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.lpfnWndProc = WindowProc;
            windowClass.hInstance = instance;
            windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
            windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            windowClass.lpszClassName = L"TapCorrectSettings";
            RegisterClassExW(&windowClass);
            WNDCLASSEXW fieldClass{};
            fieldClass.cbSize = sizeof(fieldClass);
            fieldClass.lpfnWndProc = KeyFieldProc;
            fieldClass.hInstance = instance;
            fieldClass.hCursor = LoadCursorW(nullptr, IDC_HAND);
            fieldClass.lpszClassName = kKeyFieldClass;
            RegisterClassExW(&fieldClass);
            registered = true;
        }
        WindowColors::Refresh();
        MakeBrushes();

        // On the monitor the mouse is on (the tray icon's), at its DPI.
        POINT cursor{};
        GetCursorPos(&cursor);
        HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO info{ sizeof(info) };
        GetMonitorInfoW(monitor, &info);
        UINT dpiX = 96, dpiY = 96;
        GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY);
        g_dpi = g_shotDpi != 0 ? g_shotDpi : dpiX;

        DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
        RECT frame{ 0, 0, Scale(setup ? kSetupWidth : kClientWidth), Scale(kClientHeight) };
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
        std::wstring title = std::wstring(Product::kDisplayName) + L" " +
            (setup ? Pick(L"setup", L"einrichten") : Pick(L"settings", L"Einstellungen"));
        g_window = CreateWindowExW(WS_EX_CONTROLPARENT, L"TapCorrectSettings", title.c_str(), style, x, y, width, height,
            nullptr, nullptr, instance, nullptr);
        if (g_window == nullptr)
        {
            g_setup = false;
            return;
        }
        // Created on the monitor's DPI already; a different one moves it there.
        g_dpi = g_shotDpi != 0 ? g_shotDpi : GetDpiForWindow(g_window);
        MakeFonts();
        CreateControls();
        SetFonts();
        Layout();
        ShowPage(setup ? kLanguage : kGeneral);
        if (g_offScreen)
        {
            ShowWindow(g_window, SW_SHOWNOACTIVATE);
            return;
        }
        ShowWindow(g_window, SW_SHOW);
        SetForegroundWindow(g_window);
        SetFocus(setup ? g_setupNext : g_nav);
    }
}

namespace SettingsWindow
{
    void Show(HINSTANCE instance, const Hooks &hooks) { Open(instance, hooks, false); }
    void ShowSetup(HINSTANCE instance, const Hooks &hooks, bool again)
    {
        if (g_window == nullptr)
            g_setupAgain = again;
        Open(instance, hooks, true);
    }

    void SystemLookChanged()
    {
        if (g_window != nullptr)
            ShowLook(LanguageState::BarStyleSetting().colors);
    }

    void Refresh()
    {
        if (g_window != nullptr)
            UpdateStates();
    }

    bool HandleDialogMessage(MSG *msg)
    {
        // Recording a key: every key goes to the field as it is, untranslated
        // (no Alt menu, no Tab to the next control, no characters).
        if (g_window != nullptr && g_recording >= 0 && msg->message >= WM_KEYFIRST && msg->message <= WM_KEYLAST)
        {
            SendMessageW(g_keyFields[g_recording].field, msg->message, msg->wParam, msg->lParam);
            return true;
        }
        if (ColorPicker::HandleDialogMessage(msg))
            return true;
        return g_window != nullptr && IsDialogMessageW(g_window, msg) != FALSE;
    }

    bool SaveScreenshots(HINSTANCE instance, const Hooks &hooks, const std::wstring &folder, unsigned dpi)
    {
        g_shotDpi = dpi;
        static const wchar_t *const kFiles[kPageCount] = { L"general", L"language", L"appearance", L"keys", L"shortcuts",
            L"apps", L"words", L"updates", L"diagnostics" };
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
        auto save = [&](const std::wstring &name, HWND window = nullptr)
        {
            if (window == nullptr)
                window = g_window;
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
            RECT client{};
            GetClientRect(window, &client);
            HDC screen = GetDC(nullptr);
            HDC memory = CreateCompatibleDC(screen);
            HBITMAP bitmap = CreateCompatibleBitmap(screen, client.right, client.bottom);
            HGDIOBJ old = SelectObject(memory, bitmap);
            // Drawn anew by the window itself. PW_RENDERFULLCONTENT would copy what
            // the compositor has, which for a window off the screen may be the
            // page drawn before.
            PrintWindow(window, memory, PW_CLIENTONLY);
            SelectObject(memory, old);
            Gdiplus::Bitmap image(bitmap, nullptr);
            std::wstring path = folder + L"\\" + name + L".png";
            saved = image.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok && saved;
            DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(nullptr, screen);
        };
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
            save(kFiles[page]);
            // And searching: umlauts found without typing them, the checked
            // words still counted on the button while they're hidden.
            if (page == kWords)
            {
                SetWindowTextW(g_wordsSearch, L"ko");
                save(L"words-search");
                SetWindowTextW(g_wordsSearch, L"qqq");
                save(L"words-search-none");
                SetWindowTextW(g_wordsSearch, L"");
                save(L"words-search-cleared");
            }
            // Every design, own colors that can't be read, and the color
            // picker; nothing of it is saved.
            if (page == kAppearance)
            {
                const BarLook::Choice before = g_choice;
                for (const BarLook::DesignInfo &info : BarLook::kDesigns)
                {
                    BarLook::Choice choice = before;
                    choice.design = info.design;
                    ShowLook(choice);
                    save(L"appearance-" + std::wstring(info.id, info.id + strlen(info.id)));
                }
                BarLook::Choice unreadable = before;
                unreadable.design = BarLook::kOwn;
                unreadable.ownBackground = { 70, 90, 120 };
                unreadable.ownText = { 90, 100, 110 };
                ShowLook(unreadable);
                save(L"appearance-unreadable");
                BarLook::Choice framed = before;
                framed.design = BarLook::kOwn;
                framed.ownFrame = Bar::Color{ 0, 103, 192 };
                ShowLook(framed);
                save(L"appearance-frame");
                for (BarLook::Opacity opacity : { BarLook::Opacity{ 50, 100 }, { 0, 100 }, { 100, 50 }, { 30, BarLook::kLeastWords } })
                {
                    ShowOpacity(opacity);
                    save(L"appearance-opacity-" + std::to_wstring(opacity.background) + L"-" + std::to_wstring(opacity.words));
                }
                ShowOpacity(LanguageState::BarStyleSetting().opacity);
                ShowLook(before);
                for (int i = 0; i < kColorCount; ++i)
                {
                    PickColor(i, true);
                    if (ColorPicker::Window() != nullptr)
                        save(L"color-picker-" + std::to_wstring(i), ColorPicker::Window());
                    ColorPicker::Close();
                }
            }
            if (page == kLanguage)
            {
                // By the name its own speakers use.
                SetWindowTextW(g_languageSearch, L"portugues");
                save(L"language-search");
                SetWindowTextW(g_languageSearch, L"english");
                save(L"language-search-english");
                SetWindowTextW(g_languageSearch, L"qqq");
                save(L"language-search-none");
            }
            if (page == kShortcuts)
            {
                SetWindowTextW(g_shortcutSearch, L"gru");
                save(L"shortcuts-search");
                SetWindowTextW(g_shortcutSearch, L"qqq");
                save(L"shortcuts-search-none");
            }
        }
        DestroyWindow(g_window);
        g_offScreen = true;
        ShowSetup(instance, hooks);
        g_offScreen = false;
        if (g_window == nullptr)
            return false;
        save(L"setup-1-language");
        ShowPage(kAppearance);
        save(L"setup-2-appearance");
        DestroyWindow(g_window);
        return saved;
    }
}
