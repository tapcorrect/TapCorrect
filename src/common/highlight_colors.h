#pragma once

#include <windows.h>

#include <array>
#include <optional>

#include "../ui/highlight_palette.h"

// The colors of "Highlight color" (src/ui/highlight_palette.h) as Windows
// uses them: COLORREF values, and the accent color from Windows' settings.
// Shared by the tray (menu, settings) and the text service (drawing); the
// choice itself travels via LanguageState.
namespace HighlightColors
{
    struct Preset
    {
        const wchar_t *name;
        const wchar_t *germanName;
        COLORREF soft;
        COLORREF strong;
    };

    constexpr COLORREF ToColorRef(Bar::Color color) { return RGB(color.r, color.g, color.b); }

    // The index is what the setting stores. The tray saves the setting at
    // every start, so changing the default never changes the color of
    // someone who already uses the app.
    constexpr int kCount = HighlightPalette::kCount;
    constexpr int kAccent = HighlightPalette::kAccent;
    constexpr int kDefault = HighlightPalette::kDefault;
    constexpr bool kDefaultStrong = HighlightPalette::kDefaultStrong;

    inline const std::array<Preset, kCount> kPresets = []
    {
        std::array<Preset, kCount> presets{};
        for (int i = 0; i < kCount; ++i)
        {
            const HighlightPalette::Preset &preset = HighlightPalette::kPresets[i];
            presets[i] = { preset.name, preset.germanName, ToColorRef(preset.soft), ToColorRef(preset.strong) };
        }
        presets[kAccent].name = L"Windows accent color";
        presets[kAccent].germanName = L"Windows-Akzentfarbe";
        return presets;
    }();

    struct Colors
    {
        COLORREF fill;
        COLORREF text;
    };

    // Fill and text color for a preset (HighlightPalette::Resolve) with the
    // current Windows accent (DWM's AccentColor, 0xAABBGGRR). The
    // installer's preview does the same (packaging/color_page.iss,
    // ResolveColor).
    inline Colors Resolve(int preset, bool strong)
    {
        std::optional<Bar::Color> accent;
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (preset == kAccent && RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
        {
            accent = Bar::Color{ static_cast<unsigned char>(value & 0xFF), static_cast<unsigned char>((value >> 8) & 0xFF),
                static_cast<unsigned char>((value >> 16) & 0xFF) };
        }
        HighlightPalette::Colors colors = HighlightPalette::Resolve(preset, strong, accent);
        return { ToColorRef(colors.fill), ToColorRef(colors.text) };
    }
}
