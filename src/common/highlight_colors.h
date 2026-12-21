#pragma once

#include <windows.h>

// The colors the user can pick in the tray's "Highlight color" menu for the
// suggestion bar's active middle slot (the one Space applies), each in a
// soft tint (dark text) and a strong version (white text). Shared by the
// tray (menu) and the text service (drawing); the choice itself travels via
// LanguageState.
namespace HighlightColors
{
    struct Preset
    {
        const wchar_t *name;
        const wchar_t *germanName;
        COLORREF soft;
        COLORREF strong;
    };

    // The index is what the setting stores. The last entry follows the
    // Windows accent color instead of its fixed values (see Resolve).
    inline const Preset kPresets[] = {
        { L"White", L"Wei\x00DF", RGB(255, 255, 255), RGB(255, 255, 255) },
        { L"Blue", L"Blau", RGB(207, 225, 255), RGB(10, 100, 216) },
        { L"Green", L"Gr\x00FCn", RGB(205, 236, 207), RGB(31, 138, 60) },
        { L"Yellow", L"Gelb", RGB(255, 241, 168), RGB(201, 148, 0) },
        { L"Orange", L"Orange", RGB(255, 217, 184), RGB(217, 98, 11) },
        { L"Purple", L"Lila", RGB(228, 215, 255), RGB(107, 63, 209) },
        { L"Windows accent color", L"Windows-Akzentfarbe", RGB(207, 227, 245), RGB(0, 120, 212) },
    };
    constexpr int kCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
    constexpr int kAccent = kCount - 1;

    // For a user without a color setting: a first install that didn't ask.
    // The tray saves the setting at every start, so changing this never
    // changes the color of someone who already uses the app.
    constexpr int kDefault = kAccent;
    constexpr bool kDefaultStrong = true;

    struct Colors
    {
        COLORREF fill;
        COLORREF text;
    };

    // White or dark text on a fill nobody picked for white text (Windows
    // lets the accent be yellow): the weighting Windows' own title bars use.
    constexpr COLORREF kDarkText = RGB(28, 28, 30);
    constexpr COLORREF TextOn(COLORREF fill)
    {
        int brightness = (fill >> 8 & 0xFF) * 5 + (fill & 0xFF) * 2 + (fill >> 16 & 0xFF);
        return brightness > 8 * 128 ? kDarkText : RGB(255, 255, 255);
    }

    // Fill and text color for a preset; out-of-range falls back to white,
    // which has no strong version. The accent entry reads the current
    // Windows accent (DWM's AccentColor, 0xAABBGGRR) and tints it toward
    // white for the soft version. The installer's preview does the same
    // (packaging/color_page.iss, ResolveColor).
    inline Colors Resolve(int preset, bool strong)
    {
        if (preset < 0 || preset >= kCount)
            preset = 0;
        if (preset == 0)
            return { kPresets[0].soft, kDarkText };

        COLORREF strongColor = kPresets[preset].strong;
        COLORREF softColor = kPresets[preset].soft;
        if (preset == kAccent)
        {
            DWORD accent = 0;
            DWORD size = sizeof(accent);
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AccentColor",
                    RRF_RT_REG_DWORD, nullptr, &accent, &size) == ERROR_SUCCESS)
            {
                strongColor = RGB(accent & 0xFF, (accent >> 8) & 0xFF, (accent >> 16) & 0xFF);
                auto tint = [](BYTE c) { return static_cast<BYTE>(c + (255 - c) * 3 / 4); };
                softColor = RGB(tint(GetRValue(strongColor)), tint(GetGValue(strongColor)), tint(GetBValue(strongColor)));
            }
        }
        COLORREF onStrong = preset == kAccent ? TextOn(strongColor) : RGB(255, 255, 255);
        return strong ? Colors{ strongColor, onStrong } : Colors{ softColor, kDarkText };
    }
}
