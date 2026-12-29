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

    // Whether Windows apps are currently set to dark mode, cached per thread
    // for two seconds so typing and painting stay lock-free and avoid
    // polling the registry on every keystroke.
    inline bool SystemUsesDarkMode()
    {
        thread_local ULONGLONG lastCheck = 0;
        thread_local bool dark = false;
        ULONGLONG now = GetTickCount64();
        if (lastCheck != 0 && now - lastCheck < 2000)
            return dark;

        DWORD appsUseLight = 1;
        DWORD size = sizeof(appsUseLight);
        if (RegGetValueW(HKEY_CURRENT_USER,
                L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &appsUseLight, &size) == ERROR_SUCCESS)
        {
            dark = (appsUseLight == 0);
        }
        else
        {
            dark = false;
        }
        lastCheck = now;
        return dark;
    }

    // Theme-aware highlight colors for the suggestion bar. In dark mode,
    // neutral ("White") uses an elevated dark fill with white text, strong
    // colors pick dark or light text from their luminance (so strong yellow
    // stays readable), and soft tints blend onto the dark bar surface.
    inline Colors ResolveForTheme(int preset, bool strong, bool darkMode)
    {
        if (!darkMode)
        {
            Colors light = Resolve(preset, strong);
            if (strong && preset > 0 && preset < kCount && preset != kAccent)
            {
                Bar::Color fill{ GetRValue(light.fill), GetGValue(light.fill), GetBValue(light.fill) };
                light.text = ToColorRef(HighlightPalette::TextOn(fill));
            }
            return light;
        }

        if (preset <= 0 || preset >= kCount)
            return { RGB(54, 54, 64), RGB(255, 255, 255) };

        Bar::Color base = HighlightPalette::kPresets[preset].strong;
        if (preset == kAccent)
        {
            DWORD value = 0;
            DWORD size = sizeof(value);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                    RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS)
            {
                base = Bar::Color{
                    static_cast<unsigned char>(value & 0xFF),
                    static_cast<unsigned char>((value >> 8) & 0xFF),
                    static_cast<unsigned char>((value >> 16) & 0xFF)
                };
            }
        }

        if (strong)
        {
            Bar::Color text = HighlightPalette::TextOn(base);
            bool darkText = text.r == Bar::kText.r && text.g == Bar::kText.g && text.b == Bar::kText.b;
            return { ToColorRef(base), darkText ? RGB(20, 20, 24) : RGB(255, 255, 255) };
        }

        auto blendDark = [](unsigned char c, int bg) -> unsigned char
        {
            return static_cast<unsigned char>(bg + (static_cast<int>(c) - bg) * 34 / 100);
        };
        auto lighten = [](unsigned char c) -> unsigned char
        {
            return static_cast<unsigned char>(c + (255 - static_cast<int>(c)) * 66 / 100);
        };
        COLORREF softFill = RGB(blendDark(base.r, 26), blendDark(base.g, 26), blendDark(base.b, 31));
        COLORREF softText = RGB(lighten(base.r), lighten(base.g), lighten(base.b));
        return { softFill, softText };
    }
}
