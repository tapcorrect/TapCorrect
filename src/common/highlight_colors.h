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
        COLORREF soft;
        COLORREF strong;
    };

    // Index 0 is the default. The last entry follows the Windows accent
    // color instead of its fixed values (see Resolve).
    inline const Preset kPresets[] = {
        { L"White", RGB(255, 255, 255), RGB(255, 255, 255) },
        { L"Blue", RGB(207, 225, 255), RGB(10, 100, 216) },
        { L"Green", RGB(205, 236, 207), RGB(31, 138, 60) },
        { L"Yellow", RGB(255, 241, 168), RGB(201, 148, 0) },
        { L"Orange", RGB(255, 217, 184), RGB(217, 98, 11) },
        { L"Purple", RGB(228, 215, 255), RGB(107, 63, 209) },
        { L"Windows accent color", RGB(207, 227, 245), RGB(0, 120, 212) },
    };
    constexpr int kCount = static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));
    constexpr int kAccent = kCount - 1;

    struct Colors
    {
        COLORREF fill;
        COLORREF text;
    };

    // Fill and text color for a preset; out-of-range falls back to the
    // default. White has no strong version. The accent entry reads the
    // current Windows accent (DWM's AccentColor, 0xAABBGGRR) and tints it
    // toward white for the soft version.
    inline Colors Resolve(int preset, bool strong)
    {
        if (preset < 0 || preset >= kCount)
            preset = 0;
        const COLORREF darkText = RGB(28, 28, 30);
        if (preset == 0)
            return { kPresets[0].soft, darkText };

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
        return strong ? Colors{ strongColor, RGB(255, 255, 255) } : Colors{ softColor, darkText };
    }
}
