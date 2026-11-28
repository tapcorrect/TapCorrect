#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

// The logo: a lemon-yellow rounded tile with a dark space key, as on
// tapcorrect.com. Drawn in code rather than loaded from a file, so the tray
// gets it pixel-exact at whatever size the taskbar's DPI asks for, and gray
// when the feature is off. The same drawing produces the .exe's icon file
// (src/test_app/icon_gen.cpp). GDI+ must be started by the caller.
namespace TrayIcon
{
    // The tile reads on light and dark backgrounds alike, so every style
    // draws the same; the styles stay for the callers and the preview sheet.
    enum class Style
    {
        DarkTaskbar,
        LightTaskbar,
        Tile, // the .exe icon
    };

    // size x size pixels, 32-bit ARGB. Caller owns the result.
    Gdiplus::Bitmap *Render(int size, Style style, bool enabled);

    // The same as an HICON (caller destroys it with DestroyIcon).
    HICON Create(int size, Style style, bool enabled);

    // Whether the taskbar uses the light theme (Settings > Personalization
    // > Colors > "Choose your default Windows mode").
    bool TaskbarUsesLightTheme();

    // The icon size the notification area wants, in pixels: the small-icon
    // size at the taskbar's DPI (16 at 100%, 24 at 150%, 32 at 200%).
    int NotificationAreaIconSize();
}
