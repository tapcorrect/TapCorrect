#include "tray_icon.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Gdiplus;

namespace
{
    // The design is drawn on a 32-unit grid; Px converts to whole
    // pixels at the actual size so every edge lands on the pixel grid.
    int Px(double units, int size)
    {
        return static_cast<int>(std::lround(units * size / 32.0));
    }

    void AddRoundedRect(GraphicsPath &path, REAL x, REAL y, REAL width, REAL height, REAL radius)
    {
        REAL d = (std::min)(radius * 2, (std::min)(width, height));
        if (d <= 0)
        {
            path.AddRectangle(RectF(x, y, width, height));
            return;
        }
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + width - d, y, d, d, 270, 90);
        path.AddArc(x + width - d, y + height - d, d, d, 0, 90);
        path.AddArc(x, y + height - d, d, d, 90, 90);
        path.CloseFigure();
    }

}

namespace TrayIcon
{
    Bitmap *Render(int size, Style style, bool enabled)
    {
        auto *bitmap = new Bitmap(size, size, PixelFormat32bppARGB);
        Graphics g(bitmap);
        g.Clear(Color(0, 0, 0, 0));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        // Whole-number coordinates are pixel edges, so the rectangles above
        // fill exact pixels instead of straddling two.
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);

        // The logo: a lemon tile with a dark space key, the same on light
        // and dark taskbars and in the .exe icon. Off: the tile goes gray,
        // like a key that isn't lit.
        (void)style;
        const Color tileColor = enabled ? Color(255, 0xFF, 0xE1, 0x4D) : Color(255, 0xB4, 0xB4, 0xB4);
        const Color keyColor = enabled ? Color(255, 0x0F, 0x23, 0x40) : Color(255, 0x55, 0x55, 0x55);
        SolidBrush tile(tileColor);
        GraphicsPath tilePath;
        AddRoundedRect(tilePath, 0, 0, static_cast<REAL>(size), static_cast<REAL>(size),
            static_cast<REAL>(size) * 9.0f / 32.0f);
        g.FillPath(&tile, &tilePath);

        // Whole pixels, centered: the key stays crisp at 16 pixels.
        int keyWidth = (std::max)(4, Px(16, size));
        if ((size - keyWidth) % 2 != 0)
            ++keyWidth;
        const int keyHeight = (std::max)(2, Px(5, size));
        const int keyTop = Px(20, size);
        SolidBrush key(keyColor);
        GraphicsPath keyPath;
        AddRoundedRect(keyPath, static_cast<REAL>((size - keyWidth) / 2), static_cast<REAL>(keyTop),
            static_cast<REAL>(keyWidth), static_cast<REAL>(keyHeight), static_cast<REAL>(keyHeight) / 2.0f);
        g.FillPath(&key, &keyPath);
        return bitmap;
    }

    HICON Create(int size, Style style, bool enabled)
    {
        Bitmap *bitmap = Render(size, style, enabled);

        // Straight-alpha 32-bit DIB + an (ignored) mask: the reliable way
        // to get per-pixel alpha into an HICON.
        BITMAPV5HEADER header{};
        header.bV5Size = sizeof(header);
        header.bV5Width = size;
        header.bV5Height = -size; // top-down
        header.bV5Planes = 1;
        header.bV5BitCount = 32;
        header.bV5Compression = BI_BITFIELDS;
        header.bV5RedMask = 0x00FF0000;
        header.bV5GreenMask = 0x0000FF00;
        header.bV5BlueMask = 0x000000FF;
        header.bV5AlphaMask = 0xFF000000;
        void *bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO *>(&header), DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);

        HICON icon = nullptr;
        BitmapData data{};
        Rect all(0, 0, size, size);
        if (color != nullptr && mask != nullptr &&
            bitmap->LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &data) == Ok)
        {
            for (int y = 0; y < size; ++y)
            {
                memcpy(static_cast<BYTE *>(bits) + y * size * 4,
                    static_cast<BYTE *>(data.Scan0) + y * data.Stride, size * 4);
            }
            bitmap->UnlockBits(&data);

            ICONINFO info{};
            info.fIcon = TRUE;
            info.hbmColor = color;
            info.hbmMask = mask;
            icon = CreateIconIndirect(&info);
        }
        if (color != nullptr)
            DeleteObject(color);
        if (mask != nullptr)
            DeleteObject(mask);
        delete bitmap;
        return icon;
    }

    bool TaskbarUsesLightTheme()
    {
        DWORD value = 0; // missing: older Windows, dark taskbar
        DWORD bytes = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &bytes);
        return value != 0;
    }

    int NotificationAreaIconSize()
    {
        HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
        UINT dpi = taskbar != nullptr ? GetDpiForWindow(taskbar) : 0;
        if (dpi == 0)
            dpi = GetDpiForSystem();
        return GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    }
}
