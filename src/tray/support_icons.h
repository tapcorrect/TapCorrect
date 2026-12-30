#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

// The cup and the star of the two ways to help (common/star_hint.h), drawn
// at any size: in the tray's menu and on the settings window's buttons.
namespace SupportIcons
{
    // The square the symbol fills.
    void DrawCup(Gdiplus::Graphics &graphics, float x, float y, float size, Gdiplus::Color color);
    void DrawStar(Gdiplus::Graphics &graphics, float x, float y, float size, Gdiplus::Color color);

    inline const Gdiplus::Color kStarColor(255, 240, 173, 0);

    // For a menu line, as large as a check mark. The caller deletes it.
    HBITMAP MenuBitmap(bool cup, UINT dpi);
}
