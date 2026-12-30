#include "system_accent.h"

#include "gnome_settings.h"

#include <string>

namespace
{
    struct Named
    {
        std::string_view name;
        Bar::Color color;
    };

    // Ubuntu's themes, each also with "-dark" at the end.
    constexpr Named kYaru[] = {
        { "Yaru", { 0xE9, 0x54, 0x20 } },
        { "Yaru-bark", { 0x78, 0x78, 0x59 } },
        { "Yaru-blue", { 0x00, 0x73, 0xE5 } },
        { "Yaru-magenta", { 0xB3, 0x4C, 0xB3 } },
        { "Yaru-olive", { 0x4B, 0x85, 0x01 } },
        { "Yaru-prussiangreen", { 0x30, 0x82, 0x80 } },
        { "Yaru-purple", { 0x77, 0x64, 0xD8 } },
        { "Yaru-red", { 0xDA, 0x34, 0x50 } },
        { "Yaru-sage", { 0x65, 0x7B, 0x69 } },
        { "Yaru-viridian", { 0x03, 0x87, 0x5B } },
    };

    // libadwaita's accent colors.
    constexpr Named kGnome[] = {
        { "blue", { 0x35, 0x84, 0xE4 } },
        { "teal", { 0x21, 0x90, 0xA4 } },
        { "green", { 0x3A, 0x94, 0x4A } },
        { "yellow", { 0xC8, 0x88, 0x00 } },
        { "orange", { 0xED, 0x5B, 0x00 } },
        { "red", { 0xE6, 0x2D, 0x42 } },
        { "pink", { 0xD5, 0x61, 0x99 } },
        { "purple", { 0x91, 0x41, 0xAC } },
        { "slate", { 0x6F, 0x83, 0x96 } },
    };

    GSettings *Interface()
    {
        static GSettings *settings = SettingsIfInstalled("org.gnome.desktop.interface");
        return settings;
    }

    std::string Read(GSettings *settings, const char *key)
    {
        GSettingsSchema *schema = nullptr;
        g_object_get(settings, "settings-schema", &schema, nullptr);
        bool known = g_settings_schema_has_key(schema, key);
        g_settings_schema_unref(schema);
        if (!known)
            return {};
        gchar *value = g_settings_get_string(settings, key);
        std::string text = value;
        g_free(value);
        return text;
    }
}

std::optional<Bar::Color> AccentOf(std::string_view gtkTheme, std::string_view accentColor)
{
    constexpr std::string_view kDark = "-dark";
    if (gtkTheme.ends_with(kDark))
        gtkTheme.remove_suffix(kDark.size());
    for (const Named &theme : kYaru)
        if (theme.name == gtkTheme)
            return theme.color;
    for (const Named &accent : kGnome)
        if (accent.name == accentColor)
            return accent.color;
    // GNOME before it had a choice: its blue.
    return kGnome[0].color;
}

bool IsDark(std::string_view gtkTheme, std::string_view colorScheme)
{
    if (colorScheme == "prefer-dark")
        return true;
    return colorScheme != "prefer-light" && gtkTheme.ends_with("-dark");
}

bool SystemIsDark()
{
    GSettings *settings = Interface();
    return settings != nullptr && IsDark(Read(settings, "gtk-theme"), Read(settings, "color-scheme"));
}

BarLook::Look LookNow(const BarLook::Choice &choice)
{
    return BarLook::Resolve(choice, SystemIsDark(), SystemAccent());
}

std::optional<Bar::Color> SystemAccent()
{
    GSettings *settings = Interface();
    if (settings == nullptr)
        return std::nullopt;
    return AccentOf(Read(settings, "gtk-theme"), Read(settings, "accent-color"));
}
