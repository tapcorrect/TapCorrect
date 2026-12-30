// The colors the user can pick for the bar's middle segment while Space
// takes it, each in a soft tint (dark text) and a strong version (white
// text). The same on every system; what the system's own accent color is
// comes from the caller. Plain C++, nothing from any system.
#pragma once

#include "bar_geometry.h"

#include <optional>

namespace HighlightPalette
{
    struct Preset
    {
        const char *id; // in the Linux settings file
        const wchar_t *name;
        const wchar_t *germanName;
        Bar::Color soft;
        Bar::Color strong;
    };

    // The last one follows the system's accent color; its own values are
    // for a system that has none.
    inline constexpr Preset kPresets[] = {
        { "white", L"White", L"Wei\x00DF", { 255, 255, 255 }, { 255, 255, 255 } },
        { "blue", L"Blue", L"Blau", { 207, 225, 255 }, { 10, 100, 216 } },
        { "green", L"Green", L"Gr\x00FCn", { 205, 236, 207 }, { 31, 138, 60 } },
        { "yellow", L"Yellow", L"Gelb", { 255, 241, 168 }, { 201, 148, 0 } },
        { "orange", L"Orange", L"Orange", { 255, 217, 184 }, { 217, 98, 11 } },
        { "purple", L"Purple", L"Lila", { 228, 215, 255 }, { 107, 63, 209 } },
        { "accent", L"System accent color", L"Akzentfarbe des Systems", { 207, 227, 245 }, { 0, 120, 212 } },
    };
    constexpr int kCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
    constexpr int kAccent = kCount - 1;
    // Stored instead of a preset for a color of the user's own (bar_look.h).
    constexpr int kOwnColor = kCount;

    // For a user who never picked a color.
    constexpr int kDefault = kAccent;
    constexpr bool kDefaultStrong = true;

    struct Colors
    {
        Bar::Color fill;
        Bar::Color text;

        bool operator==(const Colors &) const = default;
    };

    constexpr Bar::Color kWhite{ 255, 255, 255 };

    // White or dark text on a fill nobody picked for white text (an accent
    // can be yellow): the weighting Windows' own title bars use.
    constexpr Bar::Color TextOn(Bar::Color fill)
    {
        return fill.g * 5 + fill.r * 2 + fill.b > 8 * 128 ? Bar::kText : kWhite;
    }

    // Fill and text color for a preset; out-of-range falls back to white,
    // which has no strong version. An accent is tinted toward white for
    // its soft version.
    constexpr Colors Resolve(int preset, bool strong, std::optional<Bar::Color> accent)
    {
        if (preset <= 0 || preset >= kCount)
            return { kPresets[0].soft, Bar::kText };
        Bar::Color strongColor = kPresets[preset].strong;
        Bar::Color softColor = kPresets[preset].soft;
        if (preset == kAccent && accent)
        {
            auto tint = [](unsigned char c) { return static_cast<unsigned char>(c + (255 - c) * 3 / 4); };
            strongColor = *accent;
            softColor = { tint(accent->r), tint(accent->g), tint(accent->b) };
        }
        if (!strong)
            return { softColor, Bar::kText };
        return { strongColor, preset == kAccent ? TextOn(strongColor) : kWhite };
    }
}
