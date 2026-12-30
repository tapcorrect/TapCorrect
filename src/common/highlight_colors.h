#pragma once

#include <windows.h>

#include <array>
#include <optional>

#include "../ui/bar_look.h"

// The bar's look (src/ui/bar_look.h) as Windows uses it: COLORREF values,
// and the accent color and dark mode from Windows' settings.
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

    // Windows' accent color (DWM's AccentColor, 0xAABBGGRR), if it has one.
    inline std::optional<Bar::Color> SystemAccent()
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor", RRF_RT_REG_DWORD, nullptr,
                &value, &size) != ERROR_SUCCESS)
        {
            return std::nullopt;
        }
        return Bar::Color{ GetRValue(value), GetGValue(value), GetBValue(value) };
    }

    // Whether Windows' apps are dark. Asked at most every two seconds: this
    // runs with every key that shows the bar.
    inline bool AppsAreDark()
    {
        thread_local ULONGLONG askedAt = 0;
        thread_local bool dark = false;
        if (askedAt != 0 && GetTickCount64() - askedAt < 2000)
            return dark;
        DWORD light = 1, size = sizeof(light);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
        dark = light == 0;
        askedAt = GetTickCount64();
        return dark;
    }

    // How the bar looks now with this choice.
    inline BarLook::Look Resolve(const BarLook::Choice &choice)
    {
        return BarLook::Resolve(choice, choice.design == BarLook::kAuto && AppsAreDark(), SystemAccent());
    }
}
