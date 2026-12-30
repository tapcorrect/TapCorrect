#include "desktop_setup.h"

#include <ibus.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "gnome_settings.h"
#include "keyboard_rows.h"
#include "linux_settings.h"

namespace
{
    constexpr const char *kEngine = "tapcorrect";
    constexpr const char *kExtension = "tapcorrect@tapcorrect.com";

    bool IsOurs(const std::pair<std::string, std::string> &source)
    {
        return source.first == "ibus" && source.second == kEngine;
    }

    std::string XkbId(const XkbName &name)
    {
        if (name.layout.empty())
            return "us";
        return name.variant.empty() ? name.layout : name.layout + "+" + name.variant;
    }

    void AddInputSource()
    {
        GSettings *settings = SettingsIfInstalled("org.gnome.desktop.input-sources");
        if (settings == nullptr)
            return;
        InputSources sources = ReadInputSources(settings, "sources");
        if (std::none_of(sources.begin(), sources.end(), IsOurs))
        {
            // An empty list means "the system's layout"; with only
            // TapCorrect in it there would be no layout to keep.
            bool hasLayout = std::any_of(sources.begin(), sources.end(), [] (const auto &source) { return source.first == "xkb"; });
            if (!hasLayout)
                sources.insert(sources.begin(), { "xkb", XkbId(CurrentXkbName()) });
            sources.emplace_back("ibus", kEngine);
            WriteInputSources(settings, "sources", sources);
            std::puts("tapcorrect: added as an input source");
        }
        // Current from the next start of the shell on; a shell already
        // running reads the list only at its start, so the GNOME extension
        // catches up with it once it is switched on.
        InputSources recent = ReadInputSources(settings, "mru-sources");
        recent.erase(std::remove_if(recent.begin(), recent.end(), IsOurs), recent.end());
        recent.insert(recent.begin(), { "ibus", kEngine });
        WriteInputSources(settings, "mru-sources", recent);
        g_object_unref(settings);
    }

    // Adds or removes a value of a string list setting; true when it changed.
    bool SetInList(GSettings *settings, const char *key, const char *value, bool present)
    {
        gchar **list = g_settings_get_strv(settings, key);
        GPtrArray *changed = g_ptr_array_new();
        bool found = false;
        for (gchar **item = list; *item != nullptr; ++item)
        {
            if (g_strcmp0(*item, value) == 0)
            {
                found = true;
                if (!present)
                    continue;
            }
            g_ptr_array_add(changed, *item);
        }
        bool change = found != present;
        if (change)
        {
            if (present)
                g_ptr_array_add(changed, const_cast<gchar *>(value));
            g_ptr_array_add(changed, nullptr);
            g_settings_set_strv(settings, key, reinterpret_cast<const gchar *const *>(changed->pdata));
        }
        g_ptr_array_free(changed, TRUE);
        g_strfreev(list);
        return change;
    }

    void EnableExtension()
    {
        GSettings *settings = SettingsIfInstalled("org.gnome.shell");
        if (settings == nullptr)
            return;
        bool changed = SetInList(settings, "enabled-extensions", kExtension, true);
        changed = SetInList(settings, "disabled-extensions", kExtension, false) || changed;
        if (changed)
            std::puts("tapcorrect: GNOME extension switched on");
        g_object_unref(settings);
    }

    void WriteDetectedLanguages()
    {
        if (!ReadWholeFile(LinuxPaths::SettingsFile()).empty())
            return;
        std::vector<std::string> layouts{ XkbId(CurrentXkbName()) };
        if (GSettings *settings = SettingsIfInstalled("org.gnome.desktop.input-sources"))
        {
            for (const auto &[kind, id] : ReadInputSources(settings, "sources"))
                if (kind == "xkb")
                    layouts.push_back(id);
            g_object_unref(settings);
        }
        LinuxSettings settings = LinuxSettings::Defaults();
        settings.languages = LinuxSettings::Detected(std::getenv("LANG"), layouts);
        // The one it starts with is always one of them.
        for (const Languages::Info &info : Languages::kTable)
        {
            if ((settings.languages & Languages::Bit(settings.language)) == 0 && (settings.languages & Languages::Bit(info.language)) != 0)
                settings.language = info.language;
        }
        settings.Save(LinuxPaths::SettingsFile());
    }

    void OpenSetupWindow()
    {
        std::error_code error;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
        std::string program = (self.parent_path() / "tapcorrect-settings").string();
        std::string welcome = "--welcome";
        if (error || !std::filesystem::exists(program, error))
            return;
        gchar *command[] = { program.data(), welcome.data(), nullptr };
        g_spawn_async(nullptr, command, nullptr, G_SPAWN_DEFAULT, nullptr, nullptr, nullptr, nullptr);
    }

    // A daemon started before the install reads its engines only at its
    // start.
    void RestartIBusIfEngineUnknown()
    {
        ibus_init();
        IBusBus *bus = ibus_bus_new();
        if (!ibus_bus_is_connected(bus))
        {
            g_object_unref(bus);
            return;
        }
        const gchar *names[] = { kEngine, nullptr };
        IBusEngineDesc **engines = ibus_bus_get_engines_by_names(bus, names);
        bool known = engines != nullptr && engines[0] != nullptr;
        if (engines != nullptr)
        {
            for (IBusEngineDesc **engine = engines; *engine != nullptr; ++engine)
                g_object_unref(*engine);
            g_free(engines);
        }
        if (!known)
        {
            std::puts("tapcorrect: restarting the IBus daemon to load the engine");
            ibus_bus_exit(bus, TRUE);
        }
        g_object_unref(bus);
    }
}

void SetUpDesktop(bool force)
{
    std::filesystem::path marker = LinuxPaths::ConfigFolder() / "setup-done";
    std::error_code error;
    if (!force && std::filesystem::exists(marker, error))
        return;
    if (!force)
        WriteDetectedLanguages();
    AddInputSource();
    EnableExtension();
    g_settings_sync();
    RestartIBusIfEngineUnknown();
    AppendToFile(marker, "1\n");
    if (!force)
        OpenSetupWindow();
}
