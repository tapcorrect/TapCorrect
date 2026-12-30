// The desktop's accent color and whether it is dark, for the bar's look.
#pragma once

#include "bar_look.h"

#include <optional>
#include <string_view>

// From the settings' values: the GTK theme's name (Ubuntu's Yaru themes are
// one per color) and GNOME's accent-color (47 and later, else empty).
std::optional<Bar::Color> AccentOf(std::string_view gtkTheme, std::string_view accentColor);

// The current one; nothing on a desktop without GNOME's settings. Cheap
// enough to ask for every bar.
std::optional<Bar::Color> SystemAccent();

// Whether apps are dark: GNOME's color-scheme, or a GTK theme that is.
bool IsDark(std::string_view gtkTheme, std::string_view colorScheme);
bool SystemIsDark();

// The look the user picked, on this desktop as it is now.
BarLook::Look LookNow(const BarLook::Choice &choice);
