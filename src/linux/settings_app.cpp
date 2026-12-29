// tapcorrect-settings: the settings window on Linux, in the desktop's own
// style (GTK 4 and libadwaita). The same pages and words as the Windows
// settings window, where they apply: General, Language, Appearance,
// Excluded apps, Shortcuts, Learned words. It writes the files the engine
// reads (linux_settings.h, excluded_apps.h); the
// engine picks a change up at its next key. Opened from the input source
// menu ("Settings...") or the app list.
//
// Usage: tapcorrect-settings                  (the window; a second start
//                                              shows the open one)
//        tapcorrect-settings --shots <folder> (every page as a PNG, 2x)
//        tapcorrect-settings --self-test      (works the controls, checks
//                                              the files; for the tests)
#include <adwaita.h>
#include <gio/gdesktopappinfo.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "excluded_apps.h"
#include "languages.h"
#include "learned_words.h"
#include "list_search.h"
#include "linux_settings.h"
#include "../common/star_hint.h"
#include "star_hint_file.h"
#include "system_accent.h"
#include "text_shortcuts.h"
#include "utf8.h"

namespace
{
    bool German()
    {
        const char *lang = std::getenv("LANG");
        return lang != nullptr && std::strncmp(lang, "de", 2) == 0;
    }
    const char *T(const char *english, const char *german) { return German() ? german : english; }

    std::string LanguageName(const Languages::Info &info)
    {
        return WideToUtf8(German() ? info.germanName : info.englishName);
    }

    enum Page
    {
        kGeneral,
        kLanguage,
        kAppearance,
        kApps,
        kShortcuts,
        kWords,
        kPageCount,
    };

    const char *PageId(int page)
    {
        static const char *ids[] = { "general", "language", "appearance", "apps", "shortcuts", "words" };
        return ids[page];
    }
    const char *PageName(int page)
    {
        switch (page)
        {
        case kGeneral: return T("General", "Allgemein");
        case kLanguage: return T("Language", "Sprache");
        case kAppearance: return T("Appearance", "Aussehen");
        case kApps: return T("Excluded apps", "Ausgeschlossene Apps");
        case kShortcuts: return T("Shortcuts", "K\xC3\xBCrzel");
        default: return T("Learned words", "Gelernte W\xC3\xB6rter");
        }
    }

    void Clear(AdwPreferencesGroup *group, std::vector<GtkWidget *> &rows)
    {
        for (GtkWidget *row : rows)
            adw_preferences_group_remove(group, row);
        rows.clear();
    }

    GtkWidget *TrashButton(const char *tooltip)
    {
        GtkWidget *button = gtk_button_new_from_icon_name("user-trash-symbolic");
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        gtk_widget_add_css_class(button, "flat");
        gtk_widget_set_tooltip_text(button, tooltip);
        return button;
    }

    struct Listed
    {
        std::wstring typed;
        std::wstring expansion;
        int kind = 0; // 0: the user's own; else 1 + the shipped list's language
    };

    struct InstalledApp
    {
        ExcludedApp app;
        GIcon *icon = nullptr; // the caller's to release; may be none
    };

    // The apps the desktop shows, A to Z, without terminals (always left
    // out) and this window.
    std::vector<InstalledApp> InstalledApps()
    {
        std::vector<InstalledApp> apps;
        std::map<std::string, int> perProgram;
        GList *all = g_app_info_get_all();
        auto program = [](GAppInfo *info) {
            const char *executable = g_app_info_get_executable(info);
            gchar *base = g_path_get_basename(executable != nullptr ? executable : "");
            std::string name = base;
            g_free(base);
            return name;
        };
        for (GList *one = all; one != nullptr; one = one->next)
            if (g_app_info_should_show(G_APP_INFO(one->data)))
                ++perProgram[program(G_APP_INFO(one->data))];
        for (GList *one = all; one != nullptr; one = one->next)
        {
            GAppInfo *info = G_APP_INFO(one->data);
            const char *id = g_app_info_get_id(info);
            if (!g_app_info_should_show(info) || id == nullptr)
                continue;
            InstalledApp app;
            app.app.name = g_app_info_get_display_name(info);
            app.app.ids.push_back(ExcludedApps::Normalized(id));
            const char *categories = nullptr;
            const char *windowClass = nullptr;
            if (G_IS_DESKTOP_APP_INFO(info))
            {
                categories = g_desktop_app_info_get_categories(G_DESKTOP_APP_INFO(info));
                windowClass = g_desktop_app_info_get_startup_wm_class(G_DESKTOP_APP_INFO(info));
            }
            if (windowClass != nullptr && *windowClass != '\0')
                app.app.ids.push_back(ExcludedApps::Normalized(windowClass));
            else
            {
                // Without a class of its own a window mostly has the
                // program's name; not one several apps start with, or one
                // that runs others.
                static const char *runners[] = { "", "env", "sh", "bash", "flatpak", "snap", "java", "python3", "python", "gjs", "wine" };
                std::string name = program(info);
                if (perProgram[name] == 1 && std::find(std::begin(runners), std::end(runners), name) == std::end(runners))
                    app.app.ids.push_back(ExcludedApps::Normalized(name));
            }
            bool terminal = ExcludedApps::IsTerminal(app.app.ids) ||
                            (categories != nullptr && std::strstr(categories, "TerminalEmulator") != nullptr);
            if (terminal || app.app.ids[0] == "com.tapcorrect.settings")
                continue;
            app.icon = g_app_info_get_icon(info);
            if (app.icon != nullptr)
                g_object_ref(app.icon);
            apps.push_back(std::move(app));
        }
        g_list_free_full(all, g_object_unref);
        std::sort(apps.begin(), apps.end(), [](const InstalledApp &a, const InstalledApp &b) {
            return g_utf8_collate(a.app.name.c_str(), b.app.name.c_str()) < 0;
        });
        return apps;
    }
}

class SettingsWindow
{
public:
    explicit SettingsWindow(GtkApplication *app)
    {
        _window = GTK_WINDOW(adw_application_window_new(app));
        gtk_window_set_title(_window, T("TapCorrect settings", "TapCorrect Einstellungen"));
        gtk_window_set_default_size(_window, 780, 560);
        g_object_set_data(G_OBJECT(_window), "settings-window", this);

        _stack = GTK_STACK(gtk_stack_new());
        for (int page = 0; page < kPageCount; ++page)
        {
            _pages[page] = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
            gtk_stack_add_named(_stack, GTK_WIDGET(_pages[page]), PageId(page));
        }
        BuildGeneral();
        BuildLanguage();
        BuildAppearance();
        BuildApps();
        BuildShortcuts();
        BuildWords();

        // The sidebar: one row per page.
        _sidebar = GTK_LIST_BOX(gtk_list_box_new());
        gtk_widget_add_css_class(GTK_WIDGET(_sidebar), "navigation-sidebar");
        for (int page = 0; page < kPageCount; ++page)
        {
            GtkWidget *label = gtk_label_new(PageName(page));
            gtk_label_set_xalign(GTK_LABEL(label), 0);
            gtk_widget_set_margin_start(label, 6);
            gtk_widget_set_margin_top(label, 6);
            gtk_widget_set_margin_bottom(label, 6);
            gtk_list_box_append(_sidebar, label);
        }
        g_signal_connect(_sidebar, "row-selected", G_CALLBACK(+[](GtkListBox *, GtkListBoxRow *row, gpointer self) {
            if (row != nullptr)
                static_cast<SettingsWindow *>(self)->ShowPage(gtk_list_box_row_get_index(row));
        }), this);

        GtkWidget *sidebarView = adw_toolbar_view_new();
        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(sidebarView), adw_header_bar_new());
        GtkWidget *sidebarScroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sidebarScroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sidebarScroll), GTK_WIDGET(_sidebar));
        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(sidebarView), sidebarScroll);
        AdwNavigationPage *sidebarPage = adw_navigation_page_new(sidebarView, "TapCorrect");

        GtkWidget *contentView = adw_toolbar_view_new();
        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(contentView), adw_header_bar_new());
        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(contentView), GTK_WIDGET(_stack));
        _contentPage = adw_navigation_page_new(contentView, PageName(kGeneral));

        AdwNavigationSplitView *split = ADW_NAVIGATION_SPLIT_VIEW(adw_navigation_split_view_new());
        adw_navigation_split_view_set_sidebar(split, sidebarPage);
        adw_navigation_split_view_set_content(split, _contentPage);
        adw_navigation_split_view_set_min_sidebar_width(split, 200);
        adw_application_window_set_content(ADW_APPLICATION_WINDOW(_window), GTK_WIDGET(split));

        Reload();
        gtk_list_box_select_row(_sidebar, gtk_list_box_get_row_at_index(_sidebar, 0));

        // Changed elsewhere too (the input source menu writes the same file).
        GFile *file = g_file_new_for_path(LinuxPaths::SettingsFile().c_str());
        _monitor = g_file_monitor_file(file, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
        g_object_unref(file);
        if (_monitor != nullptr)
            g_signal_connect(_monitor, "changed", G_CALLBACK(+[](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, gpointer self) {
                static_cast<SettingsWindow *>(self)->Reload();
            }), this);
    }

    ~SettingsWindow()
    {
        if (_monitor != nullptr)
            g_object_unref(_monitor);
    }

    GtkWindow *Window() const { return _window; }

    void ShowPage(int page)
    {
        // A search is for one visit to the page.
        if (page == kApps)
        {
            SearchApps("");
            FillApps();
        }
        if (page == kShortcuts)
            SearchShortcuts("");
        if (page == kWords)
            SearchWords("");
        gtk_stack_set_visible_child_name(_stack, PageId(page));
        adw_navigation_page_set_title(_contentPage, PageName(page));
        GtkListBoxRow *row = gtk_list_box_get_row_at_index(_sidebar, page);
        if (gtk_list_box_get_selected_row(_sidebar) != row)
            gtk_list_box_select_row(_sidebar, row);
    }

    // Everything from the files again.
    void Reload()
    {
        _settings = LinuxSettings::Load(LinuxPaths::SettingsFile());
        _filling = true;
        adw_switch_row_set_active(_enabled, _settings.enabled);
        adw_switch_row_set_active(_bar, _settings.bar);
        for (auto &[language, check] : _written)
            gtk_check_button_set_active(check, (_settings.languages & Languages::Bit(language)) != 0);
        adw_switch_row_set_active(_autoDetect, _settings.autoDetect);
        adw_switch_row_set_active(_hinglish, _settings.hinglish);
        gtk_drop_down_set_selected(_spelling, static_cast<guint>(_settings.spelling));
        adw_switch_row_set_active(_shortcutsOn, _settings.shortcuts);
        FillLanguageChoice();
        adw_switch_row_set_active(_strongColor, _settings.strongColor);
        gtk_toggle_button_set_active(_swatches[_settings.color], TRUE);
        ShowColor();
        _filling = false;
        ShowStarCard();
        FillApps();
        FillShortcuts();
        FillWords();
    }

    // For the self-test: the controls a person would use.
    bool StarCardShown() const { return gtk_widget_get_visible(_starCard); }
    void ClickStar(bool yes) { g_signal_emit_by_name(yes ? _star : _noStar, "clicked"); }
    void ClickStarLine() { g_signal_emit_by_name(_starLine, "activate-link", StarHint::kUrl, nullptr); }
    // The self-test opens no browser: the addresses that would open.
    bool opensPages = true;
    std::vector<std::string> opened;
    AdwSwitchRow *EnabledRow() const { return _enabled; }
    GtkCheckButton *WrittenCheck(Languages::Language language) const
    {
        for (const auto &[one, check] : _written)
            if (one == language)
                return check;
        return nullptr;
    }
    AdwComboRow *LanguageRow() const { return _language; }
    AdwSwitchRow *StrongColorRow() const { return _strongColor; }
    AdwSwitchRow *HinglishRow() const { return _hinglish; }
    GtkDropDown *SpellingChoice() const { return _spelling; }
    // What searching the languages leaves, by their codes.
    std::string LanguagesFound(const char *search)
    {
        gtk_editable_set_text(GTK_EDITABLE(_languageSearch), search);
        FindLanguages();
        std::string codes;
        for (auto &[language, row] : _languageRows)
            if (gtk_widget_get_visible(row))
                codes += (codes.empty() ? "" : ",") + WideToUtf8(Languages::InfoOf(language).shortCode);
        return codes;
    }
    GtkToggleButton *Swatch(int index) const { return _swatches[index]; }
    std::string ColorCaption() const { return gtk_label_get_text(_colorName); }
    const std::vector<Languages::Language> &LanguageChoices() const { return _languageChoices; }
    void TypeShortcut(const char *typed, const char *expansion)
    {
        gtk_editable_set_text(GTK_EDITABLE(_shortcutTyped), typed);
        gtk_editable_set_text(GTK_EDITABLE(_shortcutExpansion), expansion);
        g_signal_emit_by_name(_shortcutAdd, "clicked");
    }
    void SearchApps(const char *text) { gtk_editable_set_text(GTK_EDITABLE(_appSearch), text); }
    const std::vector<ExcludedApp> &ListedApps() const { return _listedApps; }
    GtkCheckButton *AppCheck(size_t index) const { return _appChecks[index]; }
    void SearchShortcuts(const char *text) { gtk_editable_set_text(GTK_EDITABLE(_shortcutSearch), text); }
    void SearchWords(const char *text) { gtk_editable_set_text(GTK_EDITABLE(_wordSearch), text); }
    const std::vector<Listed> &ListedShortcuts() const { return _listedShortcuts; }
    void ClickRemoveShortcut(size_t index) { g_signal_emit_by_name(_shortcutTrash[index], "clicked"); }
    const std::vector<std::wstring> &ListedWords() const { return _listedWords; }
    void ClickForgetWord(size_t index) { g_signal_emit_by_name(_wordTrash[index], "clicked"); }
    std::string ShortcutMessage() const { return gtk_label_get_text(_shortcutMessage); }

private:
    void Save()
    {
        if (_filling)
            return;
        if (!_settings.Save(LinuxPaths::SettingsFile()))
            g_warning("tapcorrect-settings: the settings file couldn't be written");
    }

    AdwSwitchRow *SwitchRow(AdwPreferencesGroup *group, const char *title, const char *subtitle, bool LinuxSettings::*field)
    {
        AdwSwitchRow *row = ADW_SWITCH_ROW(adw_switch_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        if (subtitle != nullptr)
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
        adw_preferences_group_add(group, GTK_WIDGET(row));
        struct Binding
        {
            SettingsWindow *self;
            bool LinuxSettings::*field;
        };
        Binding *binding = new Binding{ this, field };
        g_signal_connect_data(row, "notify::active", G_CALLBACK(+[](GObject *object, GParamSpec *, gpointer data) {
            Binding *b = static_cast<Binding *>(data);
            if (b->self->_filling)
                return;
            b->self->_settings.*(b->field) = adw_switch_row_get_active(ADW_SWITCH_ROW(object));
            b->self->Save();
            b->self->AfterSwitch(b->field);
        }), binding, +[](gpointer data, GClosure *) { delete static_cast<Binding *>(data); }, GConnectFlags(0));
        return row;
    }

    void AfterSwitch(bool LinuxSettings::*field)
    {
        if (field == &LinuxSettings::autoDetect)
            UpdateLanguageSubtitle();
        if (field == &LinuxSettings::strongColor)
            ShowColor();
    }

    AdwPreferencesGroup *Group(int page, const char *title, const char *description)
    {
        AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
        if (title != nullptr)
            adw_preferences_group_set_title(group, title);
        if (description != nullptr)
            adw_preferences_group_set_description(group, description);
        adw_preferences_page_add(_pages[page], group);
        return group;
    }

    // A search field above a list: the list follows with every letter, Esc
    // empties it.
    GtkWidget *SearchField(void (SettingsWindow::*fill)())
    {
        GtkWidget *entry = gtk_search_entry_new();
        gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(entry), T("Search", "Suchen"));
        // Parts of words, not prose: no bar over the list, no correction.
        gtk_search_entry_set_input_purpose(GTK_SEARCH_ENTRY(entry), GTK_INPUT_PURPOSE_NAME);
        gtk_widget_set_hexpand(entry, TRUE);
        struct Binding
        {
            SettingsWindow *self;
            void (SettingsWindow::*fill)();
        };
        g_signal_connect_data(entry, "changed", G_CALLBACK(+[](GtkEditable *, gpointer data) {
            Binding *b = static_cast<Binding *>(data);
            (b->self->*b->fill)();
        }), new Binding{ this, fill }, [](gpointer data, GClosure *) { delete static_cast<Binding *>(data); }, G_CONNECT_DEFAULT);
        g_signal_connect(entry, "stop-search", G_CALLBACK(+[](GtkSearchEntry *self, gpointer) {
            gtk_editable_set_text(GTK_EDITABLE(self), "");
        }), nullptr);
        return entry;
    }

    static std::wstring SearchOf(GtkWidget *entry) { return Utf8ToWide(gtk_editable_get_text(GTK_EDITABLE(entry))); }

    void AddNoneFound(AdwPreferencesGroup *group, std::vector<GtkWidget *> &rows, const char *text)
    {
        GtkWidget *row = adw_action_row_new();
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), text);
        gtk_widget_add_css_class(row, "dim-label");
        adw_preferences_group_add(group, row);
        rows.push_back(row);
    }

    void OpenPage(const char *address)
    {
        opened.push_back(address);
        if (!opensPages)
            return;
        GtkUriLauncher *launcher = gtk_uri_launcher_new(address);
        gtk_uri_launcher_launch(launcher, _window, nullptr, nullptr, nullptr);
        g_object_unref(launcher);
    }

    void ShowStarCard() { gtk_widget_set_visible(_starCard, StarHintFile::IsDue(StarHintFile::Now())); }

    // Either answer: the card and the menu's line don't come again.
    void AnswerStar(bool yes)
    {
        StarHintFile::SetAnswered();
        ShowStarCard();
        if (yes)
            OpenPage(StarHint::kUrl);
    }

    // The card about a star on GitHub (common/star_hint.h), shown after a
    // week of use until it's answered.
    void BuildStarCard()
    {
        AdwPreferencesGroup *group = Group(kGeneral, nullptr, nullptr);
        _starCard = GTK_WIDGET(group);
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_widget_add_css_class(card, "card");
        GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_widget_set_margin_start(inner, 14);
        gtk_widget_set_margin_end(inner, 14);
        gtk_widget_set_margin_top(inner, 12);
        gtk_widget_set_margin_bottom(inner, 12);
        gtk_box_append(GTK_BOX(card), inner);

        GtkWidget *title = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *icon = gtk_image_new_from_icon_name("starred-symbolic");
        gtk_widget_add_css_class(icon, "warning");
        gtk_box_append(GTK_BOX(title), icon);
        GtkWidget *question = gtk_label_new(T("Do you like TapCorrect?", "Gef\xC3\xA4llt dir TapCorrect?"));
        gtk_widget_add_css_class(question, "heading");
        gtk_box_append(GTK_BOX(title), question);
        gtk_box_append(GTK_BOX(inner), title);
        GtkWidget *text = gtk_label_new(T("A star on GitHub helps others find it.",
            "Ein Stern auf GitHub hilft anderen, es zu finden."));
        gtk_label_set_xalign(GTK_LABEL(text), 0);
        gtk_label_set_wrap(GTK_LABEL(text), TRUE);
        gtk_widget_add_css_class(text, "dim-label");
        gtk_box_append(GTK_BOX(inner), text);

        GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_halign(buttons, GTK_ALIGN_END);
        _noStar = gtk_button_new_with_label(T("No thanks", "Nein danke"));
        _star = gtk_button_new_with_label(T("Give a star", "Stern geben"));
        gtk_widget_add_css_class(_star, "suggested-action");
        g_signal_connect(_noStar, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) {
            static_cast<SettingsWindow *>(self)->AnswerStar(false);
        }), this);
        g_signal_connect(_star, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) {
            static_cast<SettingsWindow *>(self)->AnswerStar(true);
        }), this);
        gtk_box_append(GTK_BOX(buttons), _noStar);
        gtk_box_append(GTK_BOX(buttons), _star);
        gtk_box_append(GTK_BOX(inner), buttons);
        adw_preferences_group_add(group, card);
    }

    // The quiet line at the end of the General page, always there (Linux
    // has no Updates page: apt updates).
    void BuildStarLine()
    {
        std::string text = T("Free and open source.", "Kostenlos und quelloffen.");
        text += " <a href=\"" + std::string(StarHint::kUrl) + "\">" + T("Give a star on GitHub", "Stern auf GitHub geben") + "</a>";
        _starLine = gtk_label_new(nullptr);
        gtk_label_set_markup(GTK_LABEL(_starLine), text.c_str());
        gtk_label_set_xalign(GTK_LABEL(_starLine), 0);
        gtk_widget_add_css_class(_starLine, "dim-label");
        gtk_widget_add_css_class(_starLine, "caption");
        g_signal_connect(_starLine, "activate-link", G_CALLBACK(+[](GtkLabel *, const char *, gpointer self) -> gboolean {
            static_cast<SettingsWindow *>(self)->AnswerStar(true);
            return TRUE;
        }), this);
        adw_preferences_group_add(Group(kGeneral, nullptr, nullptr), _starLine);
    }

    void BuildGeneral()
    {
        AdwPreferencesGroup *group = Group(kGeneral, nullptr, nullptr);
        _enabled = SwitchRow(group, T("Enabled", "Aktiviert"), T("Corrects as you type in every app.",
            "Korrigiert beim Tippen in jeder App."), &LinuxSettings::enabled);
        _bar = SwitchRow(group, T("Show the bar", "Leiste anzeigen"), T("The three words above the cursor. Without it, Space still corrects.",
            "Die drei W\xC3\xB6rter \xC3\xBC" "ber dem Cursor. Ohne Leiste korrigiert die Leertaste trotzdem."), &LinuxSettings::bar);

        AdwPreferencesGroup *guideGroup = Group(kGeneral, nullptr, nullptr);
        GtkWidget *guide = gtk_button_new_with_label(T("Open the quick guide", "Kurzanleitung \xC3\xB6" "ffnen"));
        gtk_widget_set_halign(guide, GTK_ALIGN_START);
        g_signal_connect(guide, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer) {
            GtkUriLauncher *launcher = gtk_uri_launcher_new(German() ? "https://tapcorrect.com/anleitung" : "https://tapcorrect.com/en/guide");
            GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(button));
            gtk_uri_launcher_launch(launcher, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : nullptr, nullptr, nullptr, nullptr);
            g_object_unref(launcher);
        }), nullptr);
        adw_preferences_group_add(guideGroup, guide);
        BuildStarCard();
        BuildStarLine();
    }

    void BuildLanguage()
    {
        AdwPreferencesGroup *written = Group(kLanguage, T("I write in", "Ich schreibe auf"), nullptr);
        _languageSearch = SearchField(&SettingsWindow::FindLanguages);
        gtk_widget_set_margin_bottom(_languageSearch, 12);
        adw_preferences_group_add(written, _languageSearch);
        // Those written first, the rest by name.
        unsigned ticked = LinuxSettings::Load(LinuxPaths::SettingsFile()).languages;
        std::vector<Languages::Info> order(Languages::kTable.begin(), Languages::kTable.end());
        auto rest = std::stable_partition(order.begin(), order.end(),
            [&](const Languages::Info &info) { return (ticked & Languages::Bit(info.language)) != 0; });
        std::sort(rest, order.end(), [](const Languages::Info &a, const Languages::Info &b) { return LanguageName(a) < LanguageName(b); });
        for (const Languages::Info &info : order)
        {
            GtkWidget *row = adw_action_row_new();
            _languageRows.push_back({ info.language, row });
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), LanguageName(info).c_str());
            GtkWidget *check = gtk_check_button_new();
            adw_action_row_add_prefix(ADW_ACTION_ROW(row), check);
            adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), check);
            adw_preferences_group_add(written, row);
            g_object_set_data(G_OBJECT(check), "language", GINT_TO_POINTER(static_cast<int>(info.language)));
            g_signal_connect(check, "toggled", G_CALLBACK(+[](GtkCheckButton *button, gpointer self) {
                static_cast<SettingsWindow *>(self)->WrittenToggled(button);
            }), this);
            _written.push_back({ info.language, GTK_CHECK_BUTTON(check) });
            if (!info.hasSpellings)
                continue;
            const char *names[] = { T("Both spellings", "Beide Schreibweisen"), T("American (color)", "Amerikanisch (color)"),
                T("British (colour)", "Britisch (colour)"), nullptr };
            _spelling = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(names));
            gtk_widget_set_valign(GTK_WIDGET(_spelling), GTK_ALIGN_CENTER);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), GTK_WIDGET(_spelling));
            g_object_bind_property(check, "active", _spelling, "sensitive", G_BINDING_SYNC_CREATE);
            g_signal_connect(_spelling, "notify::selected", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer self) {
                static_cast<SettingsWindow *>(self)->SpellingPicked();
            }), this);
        }

        AdwPreferencesGroup *choice = Group(kLanguage, nullptr, nullptr);
        _autoDetect = SwitchRow(choice, T("Detect the language", "Sprache automatisch erkennen"), T("From the last words you typed, among the ticked languages.",
            "An den zuletzt getippten W\xC3\xB6rtern, unter den angekreuzten Sprachen."), &LinuxSettings::autoDetect);
        _hinglish = SwitchRow(choice, T("Hinglish", "Hinglisch"), T("Words of Hindi in Latin letters stay as typed.",
            "Hindi in lateinischer Schrift: diese W\xC3\xB6rter bleiben wie getippt."), &LinuxSettings::hinglish);
        _language = ADW_COMBO_ROW(adw_combo_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(_language), T("Language", "Sprache"));
        adw_preferences_group_add(choice, GTK_WIDGET(_language));
        g_signal_connect(_language, "notify::selected", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer self) {
            static_cast<SettingsWindow *>(self)->LanguagePicked();
        }), this);
    }

    static std::string ColorName(int index)
    {
        const HighlightPalette::Preset &preset = HighlightPalette::kPresets[index];
        return WideToUtf8(German() ? preset.germanName : preset.name);
    }

    // The color of the word Space takes, as swatches in one row, above
    // them the bar as it will look.
    void BuildAppearance()
    {
        AdwPreferencesGroup *group = Group(kAppearance, T("Color of the word Space takes",
            "Farbe des Worts, das die Leertaste nimmt"), nullptr);
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
        gtk_widget_set_margin_top(box, 8);

        GtkWidget *preview = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 1);
        gtk_widget_add_css_class(preview, "tc-bar");
        gtk_widget_set_halign(preview, GTK_ALIGN_CENTER);
        gtk_widget_set_overflow(preview, GTK_OVERFLOW_HIDDEN);
        const char *words[] = { T("\"teh\"", "\"sch\xC3\xB6m\""), T("the", "sch\xC3\xB6n"), T("tech", "sch\xC3\xB6ne") };
        for (int i = 0; i < 3; ++i)
        {
            GtkWidget *word = gtk_label_new(words[i]);
            if (i == 1)
                gtk_widget_add_css_class(word, "tc-active");
            gtk_box_append(GTK_BOX(preview), word);
        }
        gtk_box_append(GTK_BOX(box), preview);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
        gtk_widget_set_halign(row, GTK_ALIGN_CENTER);
        for (int i = 0; i < HighlightPalette::kCount; ++i)
        {
            GtkWidget *swatch = gtk_toggle_button_new();
            gtk_widget_add_css_class(swatch, "tc-swatch");
            gtk_widget_add_css_class(swatch, ("tc-swatch-" + std::to_string(i)).c_str());
            gtk_widget_set_tooltip_text(swatch, ColorName(i).c_str());
            gtk_accessible_update_property(GTK_ACCESSIBLE(swatch), GTK_ACCESSIBLE_PROPERTY_LABEL, ColorName(i).c_str(), -1);
            if (i > 0)
                gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(swatch), _swatches[0]);
            _swatches[i] = GTK_TOGGLE_BUTTON(swatch);
            g_object_set_data(G_OBJECT(swatch), "color", GINT_TO_POINTER(i));
            g_signal_connect(swatch, "toggled", G_CALLBACK(+[](GtkToggleButton *button, gpointer self) {
                if (gtk_toggle_button_get_active(button))
                    static_cast<SettingsWindow *>(self)->ColorPicked(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "color")));
            }), this);
            gtk_box_append(GTK_BOX(row), swatch);
        }
        gtk_box_append(GTK_BOX(box), row);

        _colorName = GTK_LABEL(gtk_label_new(nullptr));
        gtk_widget_add_css_class(GTK_WIDGET(_colorName), "dim-label");
        gtk_box_append(GTK_BOX(box), GTK_WIDGET(_colorName));
        adw_preferences_group_add(group, box);

        AdwPreferencesGroup *strong = Group(kAppearance, nullptr, nullptr);
        _strongColor = SwitchRow(strong, T("Strong colors", "Kr\xC3\xA4" "ftige Farben"), T("The full color with white text instead of a light tint.",
            "Die volle Farbe mit wei\xC3\x9F" "er Schrift statt eines hellen Tons."), &LinuxSettings::strongColor);

        _colorCss = gtk_css_provider_new();
        gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(_colorCss),
            GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }

    void ColorPicked(int index)
    {
        if (_filling)
            return;
        _settings.color = index;
        Save();
        ShowColor();
    }

    // The preview, the swatches and the name after the settings.
    void ShowColor()
    {
        auto css = [](Bar::Color c) {
            char text[8];
            std::snprintf(text, sizeof(text), "#%02x%02x%02x", c.r, c.g, c.b);
            return std::string(text);
        };
        std::optional<Bar::Color> accent = SystemAccent();
        HighlightPalette::Colors active = HighlightPalette::Resolve(_settings.color, _settings.strongColor, accent);
        std::string style =
            ".tc-bar { background: " + css(Bar::kDivider) + "; border: 1px solid " + css(Bar::kBorder) + "; border-radius: 10px; }"
            ".tc-bar label { background: " + css(Bar::kBackground) + "; color: " + css(Bar::kText) + "; padding: 10px 14px; min-width: 24px; }"
            ".tc-bar label.tc-active { background: " + css(active.fill) + "; color: " + css(active.text) + "; }"
            "button.tc-swatch { min-width: 30px; min-height: 30px; padding: 0; border-radius: 99px; border: 1px solid alpha(black, 0.25);"
            " outline: 2px solid transparent; outline-offset: 2px; }"
            "button.tc-swatch:checked { outline-color: @window_fg_color; }";
        for (int i = 0; i < HighlightPalette::kCount; ++i)
            style += "button.tc-swatch-" + std::to_string(i) + " { background: "
                + css(HighlightPalette::Resolve(i, _settings.strongColor, accent).fill) + "; }";
        gtk_css_provider_load_from_string(_colorCss, style.c_str());
        gtk_label_set_text(_colorName, ColorName(_settings.color).c_str());
        // White has no strong version.
        gtk_widget_set_sensitive(GTK_WIDGET(_strongColor), _settings.color != 0);
    }

    void FindLanguages()
    {
        std::wstring search = SearchOf(_languageSearch);
        for (auto &[language, row] : _languageRows)
            gtk_widget_set_visible(row, ListSearch::MatchesLanguage(search, Languages::InfoOf(language)));
    }

    void SpellingPicked()
    {
        if (_filling)
            return;
        _settings.spelling = Languages::SpellingFromValue(static_cast<long>(gtk_drop_down_get_selected(_spelling)));
        Save();
    }

    void WrittenToggled(GtkCheckButton *button)
    {
        if (_filling)
            return;
        auto language = static_cast<Languages::Language>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "language")));
        unsigned bit = Languages::Bit(language);
        if (gtk_check_button_get_active(button))
            _settings.languages |= bit;
        else if ((_settings.languages & ~bit) != 0)
        {
            _settings.languages &= ~bit;
            // The language it starts with is always one of them.
            if (_settings.language == language)
            {
                for (const Languages::Info &info : Languages::kTable)
                    if ((_settings.languages & Languages::Bit(info.language)) != 0)
                    {
                        _settings.language = info.language;
                        break;
                    }
            }
        }
        else
        {
            // At least one: the last tick stays.
            _filling = true;
            gtk_check_button_set_active(button, TRUE);
            _filling = false;
            return;
        }
        Save();
        _filling = true;
        FillLanguageChoice();
        _filling = false;
        FillShortcuts();
    }

    void FillLanguageChoice()
    {
        bool wasFilling = _filling;
        _filling = true;
        _languageChoices.clear();
        GtkStringList *names = gtk_string_list_new(nullptr);
        guint selected = 0;
        for (const Languages::Info &info : Languages::kTable)
        {
            if ((_settings.languages & Languages::Bit(info.language)) == 0)
                continue;
            if (info.language == _settings.language)
                selected = static_cast<guint>(_languageChoices.size());
            _languageChoices.push_back(info.language);
            gtk_string_list_append(names, LanguageName(info).c_str());
        }
        adw_combo_row_set_model(_language, G_LIST_MODEL(names));
        g_object_unref(names);
        adw_combo_row_set_selected(_language, selected);
        UpdateLanguageSubtitle();
        _filling = wasFilling;
    }

    void UpdateLanguageSubtitle()
    {
        adw_action_row_set_subtitle(ADW_ACTION_ROW(_language), _settings.autoDetect
            ? T("Where it starts, until three words you type say otherwise.", "Damit f\xC3\xA4ngt es an, bis drei getippte W\xC3\xB6rter etwas anderes zeigen.")
            : T("Always this one.", "Gilt immer."));
    }

    void LanguagePicked()
    {
        if (_filling)
            return;
        guint selected = adw_combo_row_get_selected(_language);
        if (selected >= _languageChoices.size())
            return;
        _settings.language = _languageChoices[selected];
        Save();
    }

    void BuildApps()
    {
        AdwPreferencesGroup *head = Group(kApps, nullptr, T("TapCorrect does nothing in checked apps. Terminals and password fields are always left out.",
            "In abgehakten Apps macht TapCorrect nichts. Terminals und Passwortfelder sind immer ausgenommen."));
        _appSearch = SearchField(&SettingsWindow::FillApps);
        adw_preferences_group_add(head, _appSearch);
        _appGroup = Group(kApps, nullptr, nullptr);
    }

    GtkWidget *AppRow(const ExcludedApp &app, GIcon *icon, bool excluded)
    {
        GtkWidget *row = adw_action_row_new();
        gchar *title = g_markup_escape_text(app.name.c_str(), -1);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
        g_free(title);
        if (icon != nullptr)
        {
            GtkWidget *image = gtk_image_new_from_gicon(icon);
            gtk_image_set_pixel_size(GTK_IMAGE(image), 32);
            adw_action_row_add_prefix(ADW_ACTION_ROW(row), image);
        }
        GtkWidget *check = gtk_check_button_new();
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check), excluded);
        // Prefixes go in front of those already there.
        adw_action_row_add_prefix(ADW_ACTION_ROW(row), check);
        adw_action_row_set_activatable_widget(ADW_ACTION_ROW(row), check);
        g_object_set_data(G_OBJECT(check), "index", GSIZE_TO_POINTER(_listedApps.size()));
        g_signal_connect(check, "toggled", G_CALLBACK(+[](GtkCheckButton *button, gpointer self) {
            static_cast<SettingsWindow *>(self)->AppToggled(button);
        }), this);
        _listedApps.push_back(app);
        _appChecks.push_back(GTK_CHECK_BUTTON(check));
        return row;
    }

    // The installed apps, the excluded ones first; the excluded ones this
    // PC doesn't have folded away below.
    void FillApps()
    {
        Clear(_appGroup, _appRows);
        _listedApps.clear();
        _appChecks.clear();
        ExcludedApps excluded = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
        std::wstring search = SearchOf(_appSearch);
        auto found = [&](const std::string &name) { return ListSearch::Matches(search, Utf8ToWide(name)); };
        std::vector<InstalledApp> installed = InstalledApps();
        std::vector<ExcludedApp> missing;
        auto addMissing = [&](const std::vector<ExcludedApp> &apps) {
            for (const ExcludedApp &app : apps)
            {
                bool here = std::any_of(installed.begin(), installed.end(), [&](const InstalledApp &one) {
                    return std::any_of(one.app.ids.begin(), one.app.ids.end(), [&](const std::string &id) {
                        return std::find(app.ids.begin(), app.ids.end(), id) != app.ids.end();
                    });
                });
                if (!here && found(app.name))
                    missing.push_back(app);
            }
        };
        addMissing(ExcludedApps::Defaults());
        addMissing(excluded.Added());
        for (bool first : { true, false })
        {
            for (const InstalledApp &one : installed)
            {
                if (excluded.Excludes(one.app.ids) != first || !found(one.app.name))
                    continue;
                GtkWidget *row = AppRow(one.app, one.icon, first);
                adw_preferences_group_add(_appGroup, row);
                _appRows.push_back(row);
            }
        }
        for (const InstalledApp &one : installed)
            if (one.icon != nullptr)
                g_object_unref(one.icon);
        if (!missing.empty())
        {
            GtkWidget *more = adw_expander_row_new();
            std::string title = std::string(T("Not installed", "Nicht installiert")) + " (" + std::to_string(missing.size()) + ")";
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(more), title.c_str());
            for (const ExcludedApp &app : missing)
                adw_expander_row_add_row(ADW_EXPANDER_ROW(more), AppRow(app, nullptr, excluded.Excludes(app.ids)));
            adw_expander_row_set_expanded(ADW_EXPANDER_ROW(more), !search.empty());
            adw_preferences_group_add(_appGroup, more);
            _appRows.push_back(more);
        }
        if (_listedApps.empty())
            AddNoneFound(_appGroup, _appRows, T("No app found.", "Keine App gefunden."));
    }

    // The list keeps its order until the page is opened again, so a row
    // doesn't jump away under the mouse.
    void AppToggled(GtkCheckButton *button)
    {
        const ExcludedApp &app = _listedApps[GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "index"))];
        ExcludedApps apps = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
        apps.Set(app, gtk_check_button_get_active(button));
        if (!apps.Save(LinuxPaths::ExcludedAppsFile()))
            g_warning("tapcorrect-settings: the list of excluded apps couldn't be written");
    }

    void BuildShortcuts()
    {
        AdwPreferencesGroup *on = Group(kShortcuts, nullptr, nullptr);
        _shortcutsOn = SwitchRow(on, T("Write out shortcuts", "K\xC3\xBCrzel ausschreiben"),
            T("Space turns \"mfg\" into \"Mit freundlichen Gr\xC3\xBC\xC3\x9F" "en\". Backspace right after brings the shortcut back.",
                "Leertaste macht aus \xE2\x80\x9Emfg\xE2\x80\x9C \xE2\x80\x9EMit freundlichen Gr\xC3\xBC\xC3\x9F" "en\xE2\x80\x9C. R\xC3\xBC" "cktaste direkt danach holt das K\xC3\xBCrzel zur\xC3\xBC" "ck."),
            &LinuxSettings::shortcuts);

        AdwPreferencesGroup *add = Group(kShortcuts, T("New shortcut", "Neues K\xC3\xBCrzel"), nullptr);
        _shortcutTyped = ADW_ENTRY_ROW(adw_entry_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(_shortcutTyped), T("Shortcut", "K\xC3\xBCrzel"));
        gtk_editable_set_max_width_chars(GTK_EDITABLE(_shortcutTyped), static_cast<int>(kMaxShortcutTypedLength));
        adw_preferences_group_add(add, GTK_WIDGET(_shortcutTyped));
        _shortcutExpansion = ADW_ENTRY_ROW(adw_entry_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(_shortcutExpansion), T("becomes", "wird zu"));
        adw_preferences_group_add(add, GTK_WIDGET(_shortcutExpansion));
        _shortcutAdd = gtk_button_new_with_label(T("Add", "Hinzuf\xC3\xBCgen"));
        gtk_widget_add_css_class(_shortcutAdd, "suggested-action");
        gtk_widget_set_halign(_shortcutAdd, GTK_ALIGN_START);
        gtk_widget_set_margin_top(_shortcutAdd, 12);
        g_signal_connect(_shortcutAdd, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) {
            static_cast<SettingsWindow *>(self)->AddShortcut();
        }), this);
        g_signal_connect(_shortcutExpansion, "entry-activated", G_CALLBACK(+[](AdwEntryRow *, gpointer self) {
            static_cast<SettingsWindow *>(self)->AddShortcut();
        }), this);
        adw_preferences_group_add(add, _shortcutAdd);
        _shortcutMessage = GTK_LABEL(gtk_label_new(""));
        gtk_label_set_xalign(_shortcutMessage, 0);
        gtk_label_set_wrap(_shortcutMessage, TRUE);
        gtk_widget_add_css_class(GTK_WIDGET(_shortcutMessage), "dim-label");
        gtk_widget_set_margin_top(GTK_WIDGET(_shortcutMessage), 6);
        adw_preferences_group_add(add, GTK_WIDGET(_shortcutMessage));

        AdwPreferencesGroup *head = Group(kShortcuts, T("Shortcuts", "K\xC3\xBCrzel"), nullptr);
        _shortcutSearch = SearchField(&SettingsWindow::FillShortcuts);
        adw_preferences_group_add(head, _shortcutSearch);
        _shortcutList = Group(kShortcuts, nullptr, nullptr);
        _shortcutRestore = gtk_button_new_with_label(T("Restore the shipped ones", "Mitgelieferte zur\xC3\xBC" "ckholen"));
        gtk_widget_add_css_class(_shortcutRestore, "flat");
        g_signal_connect(_shortcutRestore, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) {
            static_cast<SettingsWindow *>(self)->RestoreShipped();
        }), this);
        adw_preferences_group_set_header_suffix(head, _shortcutRestore);
    }

    UserShortcuts ReadUser() const
    {
        UserShortcuts user;
        user.Parse(ReadWholeFile(LinuxPaths::ShortcutsFile()));
        return user;
    }

    bool WriteUser(const UserShortcuts &user)
    {
        if (WriteWholeFile(LinuxPaths::ShortcutsFile(), user.Serialize()))
            return true;
        gtk_label_set_text(_shortcutMessage, T("Couldn't save. Try again.", "Konnte nicht speichern. Versuch es noch mal."));
        return false;
    }

    void FillShortcuts()
    {
        Clear(_shortcutList, _shortcutRows);
        _shortcutTrash.clear();
        _listedShortcuts.clear();
        UserShortcuts user = ReadUser();
        auto isOwn = [&](const std::wstring &typed) {
            return std::any_of(user.own.begin(), user.own.end(), [&](const TextShortcut &own) { return own.typed == typed; });
        };
        for (const TextShortcut &own : user.own)
            _listedShortcuts.push_back({ own.typed, own.expansion, 0 });
        // The shipped ones of the languages the user writes in.
        std::wstring folder = Utf8ToWide(LinuxPaths::DictionaryFolder().string() + "/");
        for (const Languages::Info &info : Languages::kTable)
        {
            if ((_settings.languages & Languages::Bit(info.language)) == 0)
                continue;
            for (const TextShortcut &one : LoadShortcutList(folder + info.code + L"_shortcuts.txt"))
                if (!user.IsRemoved(one.typed) && !isOwn(one.typed))
                    _listedShortcuts.push_back({ one.typed, one.expansion, 1 + static_cast<int>(info.language) });
        }
        std::wstring search = SearchOf(_shortcutSearch);
        std::erase_if(_listedShortcuts, [&](const Listed &one) {
            return !ListSearch::Matches(search, one.typed) && !ListSearch::Matches(search, one.expansion);
        });
        if (_listedShortcuts.empty() && !search.empty())
            AddNoneFound(_shortcutList, _shortcutRows, T("No shortcut found.", "Kein K\xC3\xBCrzel gefunden."));
        for (size_t i = 0; i < _listedShortcuts.size(); ++i)
        {
            const Listed &shortcut = _listedShortcuts[i];
            GtkWidget *row = adw_action_row_new();
            gchar *title = g_markup_escape_text(WideToUtf8(shortcut.typed).c_str(), -1);
            gchar *subtitle = g_markup_escape_text(WideToUtf8(shortcut.expansion).c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
            g_free(title);
            g_free(subtitle);
            std::string kind = T("your own", "eigenes");
            if (shortcut.kind != 0)
            {
                const Languages::Info &info = Languages::InfoOf(Languages::FromValue(shortcut.kind - 1));
                std::string code = WideToUtf8(info.shortCode);
                for (char &c : code)
                    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                kind = German() ? "mitgeliefert, " + code : "shipped, " + WideToUtf8(info.englishName);
            }
            GtkWidget *label = gtk_label_new(kind.c_str());
            gtk_widget_add_css_class(label, "dim-label");
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), label);
            GtkWidget *trash = TrashButton(T("Remove", "Entfernen"));
            g_object_set_data(G_OBJECT(trash), "index", GSIZE_TO_POINTER(i));
            g_signal_connect(trash, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer self) {
                static_cast<SettingsWindow *>(self)->RemoveShortcut(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "index")));
            }), this);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), trash);
            adw_preferences_group_add(_shortcutList, row);
            _shortcutRows.push_back(row);
            _shortcutTrash.push_back(trash);
        }
        gtk_widget_set_visible(_shortcutRestore, !user.removed.empty());
    }

    void AddShortcut()
    {
        std::wstring typed = LowerShortcut(Utf8ToWide(gtk_editable_get_text(GTK_EDITABLE(_shortcutTyped))));
        std::wstring expansion = Utf8ToWide(gtk_editable_get_text(GTK_EDITABLE(_shortcutExpansion)));
        if (!IsValidShortcutTyped(typed))
        {
            gtk_label_set_text(_shortcutMessage, T("A shortcut is 2 to 20 letters, no digits or spaces.",
                "Ein K\xC3\xBCrzel hat 2 bis 20 Buchstaben, keine Ziffern oder Leerzeichen."));
            return;
        }
        if (!IsValidShortcutExpansion(expansion))
        {
            gtk_label_set_text(_shortcutMessage, T("Enter what it becomes.", "Gib ein, was daraus werden soll."));
            return;
        }
        UserShortcuts user = ReadUser();
        user.Set(typed, expansion);
        if (!WriteUser(user))
            return;
        gtk_label_set_text(_shortcutMessage, "");
        gtk_editable_set_text(GTK_EDITABLE(_shortcutTyped), "");
        gtk_editable_set_text(GTK_EDITABLE(_shortcutExpansion), "");
        SearchShortcuts(""); // so the new one shows
        FillShortcuts();
    }

    void RemoveShortcut(size_t index)
    {
        if (index >= _listedShortcuts.size())
            return;
        UserShortcuts user = ReadUser();
        user.Remove(_listedShortcuts[index].typed, _listedShortcuts[index].kind != 0);
        if (WriteUser(user))
            FillShortcuts();
    }

    void RestoreShipped()
    {
        UserShortcuts user = ReadUser();
        user.removed.clear();
        if (WriteUser(user))
            FillShortcuts();
    }

    void BuildWords()
    {
        AdwPreferencesGroup *head = Group(kWords, nullptr, T("Words you kept (Backspace right after a correction) or typed three times. Forgotten words are corrected again.",
            "W\xC3\xB6rter, die du dreimal behalten (R\xC3\xBC" "cktaste direkt nach einer Korrektur) oder dreimal getippt hast. Vergessene W\xC3\xB6rter werden wieder korrigiert."));
        const char *orders[] = { T("Newest first", "Neueste zuerst"), T("A to Z", "A bis Z"), nullptr };
        _sort = GTK_DROP_DOWN(gtk_drop_down_new_from_strings(orders));
        gtk_widget_set_valign(GTK_WIDGET(_sort), GTK_ALIGN_CENTER);
        g_signal_connect(_sort, "notify::selected", G_CALLBACK(+[](GObject *, GParamSpec *, gpointer self) {
            static_cast<SettingsWindow *>(self)->FillWords();
        }), this);
        _wordSearch = SearchField(&SettingsWindow::FillWords);
        GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        gtk_box_append(GTK_BOX(line), _wordSearch);
        gtk_box_append(GTK_BOX(line), GTK_WIDGET(_sort));
        adw_preferences_group_add(head, line);
        _wordGroup = Group(kWords, nullptr, nullptr);

        AdwPreferencesGroup *all = Group(kWords, nullptr, nullptr);
        _forgetAll = gtk_button_new_with_label(T("Forget all...", "Alle vergessen..."));
        gtk_widget_add_css_class(_forgetAll, "destructive-action");
        gtk_widget_set_halign(_forgetAll, GTK_ALIGN_START);
        g_signal_connect(_forgetAll, "clicked", G_CALLBACK(+[](GtkButton *, gpointer self) {
            static_cast<SettingsWindow *>(self)->AskForgetAll();
        }), this);
        adw_preferences_group_add(all, _forgetAll);
    }

    LearnedWords ReadLearned() const
    {
        LearnedWords words;
        words.Parse(ReadWholeFile(LinuxPaths::LearnedWordsFile()));
        return words;
    }

    void FillWords()
    {
        Clear(_wordGroup, _wordRows);
        _wordTrash.clear();
        _listedWords.clear();
        LearnedWords learned = ReadLearned();
        for (const LearnedWords::Entry &entry : learned.Entries())
            if (entry.timesKept >= LearnedWords::kTimesToLearn)
                _listedWords.push_back(entry.word);
        _learnedCount = _listedWords.size();
        std::wstring search = SearchOf(_wordSearch);
        std::erase_if(_listedWords, [&](const std::wstring &word) { return !ListSearch::Matches(search, word); });
        if (gtk_drop_down_get_selected(_sort) == 1)
        {
            std::sort(_listedWords.begin(), _listedWords.end(), [](const std::wstring &a, const std::wstring &b) {
                gchar *ka = g_utf8_collate_key(WideToUtf8(a).c_str(), -1);
                gchar *kb = g_utf8_collate_key(WideToUtf8(b).c_str(), -1);
                bool less = std::strcmp(ka, kb) < 0;
                g_free(ka);
                g_free(kb);
                return less;
            });
        }
        else
            std::reverse(_listedWords.begin(), _listedWords.end());

        if (_listedWords.empty())
        {
            AddNoneFound(_wordGroup, _wordRows, _learnedCount > 0
                ? T("No learned word found.", "Kein gelerntes Wort gefunden.")
                : T("No learned words yet.", "Noch keine gelernten W\xC3\xB6rter."));
        }
        for (size_t i = 0; i < _listedWords.size(); ++i)
        {
            GtkWidget *row = adw_action_row_new();
            gchar *title = g_markup_escape_text(WideToUtf8(_listedWords[i]).c_str(), -1);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            g_free(title);
            GtkWidget *trash = TrashButton(T("Forget", "Vergessen"));
            g_object_set_data(G_OBJECT(trash), "index", GSIZE_TO_POINTER(i));
            g_signal_connect(trash, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer self) {
                static_cast<SettingsWindow *>(self)->Forget(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(button), "index")));
            }), this);
            adw_action_row_add_suffix(ADW_ACTION_ROW(row), trash);
            adw_preferences_group_add(_wordGroup, row);
            _wordRows.push_back(row);
            _wordTrash.push_back(trash);
        }
        gtk_widget_set_sensitive(_forgetAll, _learnedCount > 0); // all, whatever the search shows
    }

    // Forgetting appends take-back lines instead of rewriting the file:
    // the engine appends to it at any moment, and an append can't lose
    // one of its lines. Every casing of the word goes.
    void ForgetWords(const std::vector<std::wstring> &words, bool all)
    {
        LearnedWords learned = ReadLearned();
        std::string lines;
        for (const LearnedWords::Entry &entry : learned.Entries())
        {
            bool match = all;
            for (const std::wstring &word : words)
            {
                gchar *a = g_utf8_casefold(WideToUtf8(word).c_str(), -1);
                gchar *b = g_utf8_casefold(WideToUtf8(entry.word).c_str(), -1);
                match = match || std::strcmp(a, b) == 0;
                g_free(a);
                g_free(b);
            }
            if (match)
                for (int i = 0; i < entry.timesKept; ++i)
                    lines += LearnedWords::TakeBackLine(entry.word);
        }
        if (!lines.empty() && !AppendToFile(LinuxPaths::LearnedWordsFile(), lines))
            g_warning("tapcorrect-settings: the learned words file couldn't be written");
        FillWords();
    }

    void Forget(size_t index)
    {
        if (index < _listedWords.size())
            ForgetWords({ _listedWords[index] }, false);
    }

    void AskForgetAll()
    {
        size_t count = _learnedCount;
        std::string heading = German()
            ? "Alle " + std::to_string(count) + (count == 1 ? " gelernte Wort vergessen?" : " gelernten W\xC3\xB6rter vergessen?")
            : "Forget all " + std::to_string(count) + (count == 1 ? " learned word?" : " learned words?");
        AdwAlertDialog *dialog = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading.c_str(),
            T("They'll be corrected again like any word the dictionary doesn't know.",
                "Sie werden dann wieder korrigiert wie jedes Wort, das das W\xC3\xB6rterbuch nicht kennt.")));
        adw_alert_dialog_add_responses(dialog, "cancel", T("Cancel", "Abbrechen"), "forget", T("Forget all", "Alle vergessen"), nullptr);
        adw_alert_dialog_set_response_appearance(dialog, "forget", ADW_RESPONSE_DESTRUCTIVE);
        adw_alert_dialog_set_default_response(dialog, "cancel");
        adw_alert_dialog_set_close_response(dialog, "cancel");
        g_signal_connect(dialog, "response", G_CALLBACK(+[](AdwAlertDialog *, const char *response, gpointer self) {
            if (std::strcmp(response, "forget") == 0)
                static_cast<SettingsWindow *>(self)->ForgetWords({}, true);
        }), this);
        adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(_window));
    }

    GtkWindow *_window = nullptr;
    GtkStack *_stack = nullptr;
    GtkListBox *_sidebar = nullptr;
    AdwNavigationPage *_contentPage = nullptr;
    AdwPreferencesPage *_pages[kPageCount] = {};
    GFileMonitor *_monitor = nullptr;
    LinuxSettings _settings;
    bool _filling = false;

    AdwSwitchRow *_enabled = nullptr;
    AdwSwitchRow *_bar = nullptr;
    GtkWidget *_starCard = nullptr;
    GtkWidget *_star = nullptr;
    GtkWidget *_noStar = nullptr;
    GtkWidget *_starLine = nullptr;
    std::vector<std::pair<Languages::Language, GtkCheckButton *>> _written;
    AdwSwitchRow *_autoDetect = nullptr;
    AdwSwitchRow *_hinglish = nullptr;
    GtkDropDown *_spelling = nullptr;
    GtkWidget *_languageSearch = nullptr;
    std::vector<std::pair<Languages::Language, GtkWidget *>> _languageRows;
    AdwComboRow *_language = nullptr;
    std::vector<Languages::Language> _languageChoices;

    AdwSwitchRow *_strongColor = nullptr;
    GtkToggleButton *_swatches[HighlightPalette::kCount] = {};
    GtkLabel *_colorName = nullptr;
    GtkCssProvider *_colorCss = nullptr;

    GtkWidget *_appSearch = nullptr;
    AdwPreferencesGroup *_appGroup = nullptr;
    std::vector<GtkWidget *> _appRows;
    std::vector<ExcludedApp> _listedApps; // as shown, with their ticks
    std::vector<GtkCheckButton *> _appChecks;

    AdwSwitchRow *_shortcutsOn = nullptr;
    AdwEntryRow *_shortcutTyped = nullptr;
    AdwEntryRow *_shortcutExpansion = nullptr;
    GtkWidget *_shortcutAdd = nullptr;
    GtkLabel *_shortcutMessage = nullptr;
    AdwPreferencesGroup *_shortcutList = nullptr;
    GtkWidget *_shortcutRestore = nullptr;
    std::vector<GtkWidget *> _shortcutRows;
    std::vector<GtkWidget *> _shortcutTrash;
    std::vector<Listed> _listedShortcuts;

    AdwPreferencesGroup *_wordGroup = nullptr;
    GtkDropDown *_sort = nullptr;
    GtkWidget *_forgetAll = nullptr;
    std::vector<GtkWidget *> _wordRows;
    std::vector<GtkWidget *> _wordTrash;
    std::vector<std::wstring> _listedWords; // those the search finds
    size_t _learnedCount = 0;               // all of them
    GtkWidget *_wordSearch = nullptr;
    GtkWidget *_shortcutSearch = nullptr;
};

namespace
{
    SettingsWindow *g_window = nullptr;
    std::string g_shots;
    bool g_selfTest = false;
    int g_result = 0;

    // Lets the main loop draw for a moment.
    void Pump(int milliseconds)
    {
        gint64 end = g_get_monotonic_time() + milliseconds * 1000;
        while (g_get_monotonic_time() < end)
            g_main_context_iteration(nullptr, FALSE);
    }

    // The window as it looks now, at twice its size (sharp on any screen).
    bool SaveShot(GtkWindow *window, const std::string &path)
    {
        int width = gtk_widget_get_width(GTK_WIDGET(window));
        int height = gtk_widget_get_height(GTK_WIDGET(window));
        GdkPaintable *paintable = gtk_widget_paintable_new(GTK_WIDGET(window));
        GtkSnapshot *snapshot = gtk_snapshot_new();
        gtk_snapshot_scale(snapshot, 2, 2);
        gdk_paintable_snapshot(paintable, snapshot, width, height);
        GskRenderNode *node = gtk_snapshot_free_to_node(snapshot);
        bool saved = false;
        if (node != nullptr)
        {
            graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, 2.0f * width, 2.0f * height);
            GdkTexture *texture = gsk_renderer_render_texture(gtk_native_get_renderer(GTK_NATIVE(window)), node, &bounds);
            saved = gdk_texture_save_to_png(texture, path.c_str());
            g_object_unref(texture);
            gsk_render_node_unref(node);
        }
        g_object_unref(paintable);
        return saved;
    }

    void Check(const char *what, bool ok, const std::string &detail = "")
    {
        std::printf("%s  settings: %s%s%s\n", ok ? "PASS" : "FAIL", what, ok || detail.empty() ? "" : ": ", ok ? "" : detail.c_str());
        if (!ok)
            ++g_result;
    }

    std::string SettingsText() { return ReadWholeFile(LinuxPaths::SettingsFile()); }

    // Works the controls as a person would and reads back the files.
    void SelfTest(SettingsWindow &window)
    {
        adw_switch_row_set_active(window.EnabledRow(), FALSE);
        Check("off writes enabled=0", SettingsText().find("enabled=0") != std::string::npos, SettingsText());
        adw_switch_row_set_active(window.EnabledRow(), TRUE);
        Check("on writes enabled=1", SettingsText().find("enabled=1") != std::string::npos, SettingsText());

        GtkCheckButton *spanish = window.WrittenCheck(Languages::Language::Spanish);
        gtk_check_button_set_active(spanish, TRUE);
        Check("ticking Spanish adds it", SettingsText().find(",es") != std::string::npos, SettingsText());
        const auto &choices = window.LanguageChoices();
        auto at = std::find(choices.begin(), choices.end(), Languages::Language::Spanish);
        Check("Spanish can be picked", at != choices.end());
        if (at != choices.end())
        {
            adw_combo_row_set_selected(window.LanguageRow(), static_cast<guint>(at - choices.begin()));
            Check("picking Spanish writes language=es", SettingsText().find("language=es") != std::string::npos, SettingsText());
        }
        gtk_check_button_set_active(spanish, FALSE);
        Check("unticking the picked language moves the pick", SettingsText().find("language=es") == std::string::npos
            && SettingsText().find("es\n") == std::string::npos, SettingsText());
        for (const Languages::Info &info : Languages::kTable)
            gtk_check_button_set_active(window.WrittenCheck(info.language), FALSE);
        Check("the last language stays ticked", SettingsText().find("languages=\n") == std::string::npos, SettingsText());
        for (const Languages::Info &info : Languages::kTable)
            gtk_check_button_set_active(window.WrittenCheck(info.language), info.tickedByDefault);
        Check("Hinglish is off outside India", SettingsText().find("hinglish=0") != std::string::npos, SettingsText());
        adw_switch_row_set_active(window.HinglishRow(), TRUE);
        Check("Hinglish on writes hinglish=1", SettingsText().find("hinglish=1") != std::string::npos, SettingsText());
        Check("the engine reads it", LinuxSettings::Load(LinuxPaths::SettingsFile()).hinglish);
        adw_switch_row_set_active(window.HinglishRow(), FALSE);
        Check("a language is found by its own name", window.LanguagesFound("espanol") == "es", window.LanguagesFound("espanol"));
        Check("an empty search shows every language",
            std::ranges::count(window.LanguagesFound(""), ',') == Languages::kCount - 1, window.LanguagesFound(""));
        gtk_drop_down_set_selected(window.SpellingChoice(), 2);
        Check("picking British writes it", SettingsText().find("spelling=british") != std::string::npos, SettingsText());
        Check("the engine reads the spelling",
            LinuxSettings::Load(LinuxPaths::SettingsFile()).spelling == Languages::Spelling::British);
        gtk_drop_down_set_selected(window.SpellingChoice(), 0);
        Check("both spellings again", SettingsText().find("spelling=both") != std::string::npos, SettingsText());

        Check("a new user gets the strong accent", SettingsText().find("color=accent\nstrongcolor=1") != std::string::npos, SettingsText());
        gtk_toggle_button_set_active(window.Swatch(2), TRUE);
        Check("picking green writes it", SettingsText().find("\ncolor=green\n") != std::string::npos, SettingsText());
        Check("its name shows", window.ColorCaption() == T("Green", "Gr\xC3\xBCn"), window.ColorCaption());
        adw_switch_row_set_active(window.StrongColorRow(), FALSE);
        Check("light tints write strongcolor=0", SettingsText().find("strongcolor=0") != std::string::npos, SettingsText());
        gtk_toggle_button_set_active(window.Swatch(0), TRUE);
        Check("white has no strong version", !gtk_widget_get_sensitive(GTK_WIDGET(window.StrongColorRow())));
        LinuxSettings read = LinuxSettings::Load(LinuxPaths::SettingsFile());
        Check("the engine reads what was picked", read.color == 0 && !read.strongColor);
        gtk_toggle_button_set_active(window.Swatch(HighlightPalette::kAccent), TRUE);
        adw_switch_row_set_active(window.StrongColorRow(), TRUE);

        auto accentIs = [](std::string_view theme, std::string_view accent, Bar::Color color) {
            std::optional<Bar::Color> found = AccentOf(theme, accent);
            return found && found->r == color.r && found->g == color.g && found->b == color.b;
        };
        Check("Ubuntu's accent is its orange", accentIs("Yaru", "", { 233, 84, 32 }));
        Check("Ubuntu's dark blue theme is blue", accentIs("Yaru-blue-dark", "", { 0, 115, 229 }));
        Check("GNOME's accent by its name", accentIs("Adwaita", "green", { 58, 148, 74 }));
        Check("GNOME without a choice is blue", accentIs("Adwaita", "", { 53, 132, 228 }));

        // Excluded apps: the names an app goes by, then the page.
        ExcludedApps none;
        Check("a browser isn't excluded", !none.Excludes({ "firefox_firefox.desktop", "firefox_firefox" }));
        Check("nothing known: not excluded", !none.Excludes({}));
        Check("VS Code is, by its window class", none.Excludes({ "Code" }));
        Check("a password manager is, by its desktop file", none.Excludes({ "org.keepassxc.KeePassXC.desktop" }));
        Check("a terminal always is", none.Excludes({ "org.gnome.Terminal.desktop" }));
        for (const ExcludedApp &app : ExcludedApps::Defaults())
            for (const std::string &id : app.ids)
                if (ExcludedApps::Normalized(id) != id || ExcludedApps::IsTerminal({ id }))
                    Check("the default's name is stored as compared", false, id);
        auto listOnDisk = [] { return ReadWholeFile(LinuxPaths::ExcludedAppsFile()); };
        auto tick = [&](const char *name, bool on) {
            window.SearchApps(name);
            const auto &apps = window.ListedApps();
            for (size_t i = 0; i < apps.size(); ++i)
                if (apps[i].name == name)
                {
                    bool was = gtk_check_button_get_active(window.AppCheck(i));
                    gtk_check_button_set_active(window.AppCheck(i), on);
                    return was != on;
                }
            return false;
        };
        Check("Bitwarden is ticked, and can be unticked", tick("Bitwarden", false), listOnDisk());
        Check("the engine's list follows", !ExcludedApps::Load(LinuxPaths::ExcludedAppsFile()).Excludes({ "Bitwarden" })
            && ExcludedApps::Load(LinuxPaths::ExcludedAppsFile()).Excludes({ "keepassxc" }), listOnDisk());
        Check("ticked again, nothing differs from the defaults", tick("Bitwarden", true) && listOnDisk().empty(), listOnDisk());
        // Installed for the test by settings.sh.
        Check("an installed app can be ticked", tick("Fjord Notes", true), std::to_string(window.ListedApps().size()));
        ExcludedApps stored = ExcludedApps::Load(LinuxPaths::ExcludedAppsFile());
        Check("it is excluded by its desktop file and its window class", stored.Excludes({ "com.example.Fjord.desktop" })
            && stored.Excludes({ "fjord-notes" }) && !stored.Excludes({ "com.example.Other" }), listOnDisk());
        window.SearchApps("");
        window.ShowPage(kApps);
        Check("excluded ones come first", !window.ListedApps().empty() && window.ListedApps()[0].name == "Fjord Notes");
        window.SearchApps("Fjord Terminal");
        Check("terminals aren't offered", window.ListedApps().empty());
        Check("and unticked again", tick("Fjord Notes", false) && listOnDisk().empty(), listOnDisk());
        window.SearchApps("");
        window.ShowPage(kGeneral);

        // The star: a week after the start, until either answer.
        window.opensPages = false;
        std::filesystem::path starFile = LinuxPaths::DataFolder() / "star_hint.txt";
        long long now = StarHintFile::Now();
        constexpr long long day = 24 * 60 * 60;
        auto startedAgo = [&](long long seconds) {
            WriteWholeFile(starFile, "since=" + std::to_string(now - seconds) + "\n");
            StarHintFile::NoteStart(now); // as at every start: changes nothing
            window.Reload();
        };
        Check("no star card for a new user", !window.StarCardShown(), ReadWholeFile(starFile));
        startedAgo(6 * day);
        Check("no star card after six days", !window.StarCardShown());
        startedAgo(8 * day);
        Check("the star card after a week", window.StarCardShown(), ReadWholeFile(starFile));
        window.ClickStar(false);
        window.Reload();
        Check("no thanks: gone for good, nothing opened", !window.StarCardShown() && window.opened.empty()
            && !StarHintFile::IsDue(now + 1000 * day), ReadWholeFile(starFile));
        startedAgo(8 * day);
        window.ClickStar(true);
        Check("a star: the project's page opens, the card goes", !window.StarCardShown() && window.opened.size() == 1
            && window.opened[0] == StarHint::kUrl);
        startedAgo(8 * day);
        window.ClickStarLine();
        Check("the quiet line does the same", !window.StarCardShown() && window.opened.size() == 2);
        std::filesystem::path marker = LinuxPaths::ConfigFolder() / "setup-done";
        std::error_code error;
        bool hadMarker = std::filesystem::exists(marker, error);
        std::filesystem::remove(starFile, error);
        AppendToFile(marker, "1\n");
        std::filesystem::last_write_time(marker, std::filesystem::file_time_type::clock::now() - std::chrono::hours(24 * 9), error);
        StarHintFile::NoteStart(now);
        Check("a user from before counts from the setup", StarHintFile::IsDue(now), ReadWholeFile(starFile));
        if (!hadMarker)
            std::filesystem::remove(marker, error);
        std::filesystem::remove(starFile, error);
        window.Reload();

        window.TypeShortcut("x1", "nope");
        Check("a shortcut with a digit is refused", !window.ShortcutMessage().empty(), window.ShortcutMessage());
        window.TypeShortcut("Hlw", "Hallo Welt");
        std::string user = ReadWholeFile(LinuxPaths::ShortcutsFile());
        Check("an own shortcut is saved, lowercase", user.find("hlw\tHallo Welt") != std::string::npos, user);
        const auto &listed = window.ListedShortcuts();
        Check("it is listed first", !listed.empty() && listed[0].typed == L"hlw");
        window.SearchShortcuts("welt");
        Check("searching finds a shortcut by what it becomes", listed.size() == 1 && listed[0].typed == L"hlw", std::to_string(listed.size()));
        window.SearchShortcuts("qqq");
        Check("a search without a match lists nothing", listed.empty());
        window.TypeShortcut("hlt", "Hallo Test");
        Check("adding one empties the search", listed.size() > 2, std::to_string(listed.size()));
        window.SearchShortcuts("hlt");
        if (listed.size() == 1)
            window.ClickRemoveShortcut(0);
        user = ReadWholeFile(LinuxPaths::ShortcutsFile());
        Check("removing a found one removes that one", user.find("hlt") == std::string::npos && user.find("hlw") != std::string::npos, user);
        window.SearchShortcuts("");
        size_t shipped = listed.size();
        for (size_t i = 0; i < listed.size(); ++i)
            if (listed[i].kind != 0)
            {
                shipped = i;
                break;
            }
        Check("shipped ones are listed", shipped < listed.size());
        if (shipped < listed.size())
        {
            std::wstring typed = listed[shipped].typed;
            window.ClickRemoveShortcut(shipped);
            user = ReadWholeFile(LinuxPaths::ShortcutsFile());
            Check("removing a shipped one marks it", user.find("-" + WideToUtf8(typed)) != std::string::npos, user);
        }
        window.ClickRemoveShortcut(0);
        user = ReadWholeFile(LinuxPaths::ShortcutsFile());
        Check("removing an own one deletes it", user.find("hlw") == std::string::npos, user);

        std::string learned;
        for (int i = 0; i < LearnedWords::kTimesToLearn; ++i)
            learned += "Qwzxvy\nhehr\n";
        WriteWholeFile(LinuxPaths::LearnedWordsFile(), learned);
        window.Reload();
        const auto &words = window.ListedWords();
        Check("learned words are listed", words.size() == 2, std::to_string(words.size()));
        window.SearchWords("HEH");
        Check("searching finds a learned word", words.size() == 1 && words[0] == L"hehr", std::to_string(words.size()));
        window.SearchWords("");
        Check("an empty search shows them all again", words.size() == 2, std::to_string(words.size()));
        window.SearchWords("zxv");
        auto qw = std::find(words.begin(), words.end(), L"Qwzxvy");
        if (qw != words.end())
            window.ClickForgetWord(static_cast<size_t>(qw - words.begin()));
        LearnedWords after;
        after.Parse(ReadWholeFile(LinuxPaths::LearnedWordsFile()));
        Check("forgetting a word takes it back", after.TimesKept(L"Qwzxvy") == 0 && after.TimesKept(L"hehr") == LearnedWords::kTimesToLearn);
        window.SearchWords("");
        Check("the list follows", window.ListedWords().size() == 1);
        std::printf("%d failed\n", g_result);
    }

    void Activate(GtkApplication *app, gpointer)
    {
        if (g_window != nullptr)
        {
            gtk_window_present(g_window->Window());
            return;
        }
        StarHintFile::NoteStart(StarHintFile::Now());
        g_window = new SettingsWindow(app);
        gtk_window_present(g_window->Window());
        if (g_shots.empty() && !g_selfTest)
            return;
        Pump(800);
        if (g_selfTest)
            SelfTest(*g_window);
        if (!g_shots.empty())
        {
            for (int page = 0; page < kPageCount; ++page)
            {
                g_window->ShowPage(page);
                Pump(400);
                std::string path = g_shots + "/settings-" + PageId(page) + ".png";
                if (SaveShot(g_window->Window(), path))
                    std::printf("saved %s\n", path.c_str());
                else
                    ++g_result;
            }
        }
        g_application_quit(G_APPLICATION(app));
    }
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--shots") == 0 && i + 1 < argc)
            g_shots = argv[++i];
        else if (std::strcmp(argv[i], "--self-test") == 0)
            g_selfTest = true;
    }
    bool once = !g_shots.empty() || g_selfTest;
    AdwApplication *app = adw_application_new("com.tapcorrect.Settings", once ? G_APPLICATION_NON_UNIQUE : G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(Activate), nullptr);
    int status = g_application_run(G_APPLICATION(app), 1, argv);
    g_object_unref(app);
    return once ? g_result : status;
}
