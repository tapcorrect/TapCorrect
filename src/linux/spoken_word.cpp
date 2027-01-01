#include "spoken_word.h"

#include "focused_app.h"
#include "gnome_settings.h"
#include "../prediction/utf8.h"

#include <cstring>

void SpokenWord::Say(const std::wstring &text)
{
    static GSettings *const settings = SettingsIfInstalled("org.gnome.desktop.a11y.applications");
    if (settings == nullptr || !g_settings_get_boolean(settings, "screen-reader-enabled"))
        return;
    std::string word = WideToUtf8(text);
    g_strstrip(word.data());
    word.resize(strlen(word.c_str()));
    // A mark or a space alone is no word.
    bool letters = false;
    for (const char *at = word.c_str(); *at != '\0' && !letters; at = g_utf8_next_char(at))
        letters = g_unichar_isalpha(g_utf8_get_char(at));
    if (!letters)
        return;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (bus == nullptr)
        return;
    // To one receiver: what somebody writes is never broadcast.
    g_dbus_connection_emit_signal(bus, "org.gnome.Shell", FocusedApp::kPath, FocusedApp::kName, "WordReplaced",
        g_variant_new("(s)", word.c_str()), nullptr);
    g_object_unref(bus);
}
