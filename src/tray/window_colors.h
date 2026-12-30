#pragma once

#include <windows.h>

// The colors of the tray's own windows: the light ones they are drawn in,
// or, while a contrast theme of Windows is on, that theme's. Each function
// takes the normal color and names what it is used for.
namespace WindowColors
{
    inline bool g_contrast = false;

    // Asks Windows; true if that changed anything.
    inline bool Refresh()
    {
        HIGHCONTRASTW value{};
        value.cbSize = sizeof(value);
        const bool on = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(value), &value, 0) &&
            (value.dwFlags & HCF_HIGHCONTRASTON) != 0;
        const bool changed = on != g_contrast;
        g_contrast = on;
        return changed;
    }

    inline bool IsContrast() { return g_contrast; }
    inline COLORREF System(int index, COLORREF normal) { return g_contrast ? GetSysColor(index) : normal; }

    inline COLORREF Back(COLORREF normal = RGB(255, 255, 255)) { return System(COLOR_WINDOW, normal); }
    // Writing, and lines around something.
    inline COLORREF Text(COLORREF normal = RGB(26, 26, 26)) { return System(COLOR_WINDOWTEXT, normal); }
    // What is on or picked, and what is written on it.
    inline COLORREF Accent(COLORREF normal = RGB(0, 103, 192)) { return System(COLOR_HIGHLIGHT, normal); }
    inline COLORREF OnAccent(COLORREF normal = RGB(255, 255, 255)) { return System(COLOR_HIGHLIGHTTEXT, normal); }
}
