// GNOME's settings, read and changed through GSettings, without aborting
// on a system that doesn't have GNOME's schemas installed.
#pragma once

#include <gio/gio.h>

#include <string>
#include <utility>
#include <vector>

// A settings object for the schema, or null when the schema isn't
// installed (g_settings_new would abort the process). The caller owns it.
GSettings *SettingsIfInstalled(const char *schema);

// An input source list (type a(ss)), as in
// org.gnome.desktop.input-sources: ("xkb", "de"), ("ibus", "tapcorrect").
using InputSources = std::vector<std::pair<std::string, std::string>>;
InputSources ReadInputSources(GSettings *settings, const char *key);
void WriteInputSources(GSettings *settings, const char *key, const InputSources &sources);
