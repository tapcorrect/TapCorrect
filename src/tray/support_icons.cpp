#include "support_icons.h"

#include <algorithm>

using namespace Gdiplus;

namespace
{
    // Both symbols are described in a square of 24.
    constexpr float kBox = 24.0f;

    // The drawing area moved and scaled to the symbol, and back afterwards.
    class Symbol
    {
    public:
        Symbol(Graphics &graphics, float x, float y, float size) : _graphics(graphics), _state(graphics.Save())
        {
            graphics.SetSmoothingMode(SmoothingModeAntiAlias);
            graphics.SetPixelOffsetMode(PixelOffsetModeHalf);
            graphics.TranslateTransform(x, y);
            graphics.ScaleTransform(size / kBox, size / kBox);
        }
        ~Symbol() { _graphics.Restore(_state); }
        Symbol(const Symbol &) = delete;
        Symbol &operator=(const Symbol &) = delete;

    private:
        Graphics &_graphics;
        GraphicsState _state;
    };
}

void SupportIcons::DrawCup(Graphics &graphics, float x, float y, float size, Color color)
{
    Symbol symbol(graphics, x, y, size);
    Pen pen(color, 2.0f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    GraphicsPath cup;
    cup.AddLine(4.0f, 9.0f, 16.0f, 9.0f);
    cup.AddArc(6.0f, 9.0f, 10.0f, 10.0f, 0.0f, 90.0f);
    cup.AddArc(4.0f, 9.0f, 10.0f, 10.0f, 90.0f, 90.0f);
    cup.CloseFigure();
    graphics.DrawPath(&pen, &cup);
    GraphicsPath handle;
    handle.AddLine(16.0f, 10.5f, 17.5f, 10.5f);
    handle.AddArc(15.0f, 10.5f, 5.0f, 5.0f, -90.0f, 180.0f);
    handle.AddLine(17.5f, 15.5f, 16.0f, 15.5f);
    graphics.DrawPath(&pen, &handle);
    for (float steam : { 8.5f, 12.5f })
        graphics.DrawBezier(&pen, steam, 3.5f, steam, 4.7f, steam + 1.0f, 4.8f, steam + 1.0f, 6.0f);
}

void SupportIcons::DrawStar(Graphics &graphics, float x, float y, float size, Color color)
{
    Symbol symbol(graphics, x, y, size);
    static const PointF kPoints[] = { { 12.0f, 2.5f }, { 14.9f, 8.7f }, { 21.7f, 9.5f }, { 16.7f, 14.1f }, { 18.0f, 20.8f },
        { 12.0f, 17.4f }, { 6.0f, 20.8f }, { 7.3f, 14.1f }, { 2.3f, 9.5f }, { 9.1f, 8.7f } };
    SolidBrush brush(color);
    graphics.FillPolygon(&brush, kPoints, ARRAYSIZE(kPoints));
}

HBITMAP SupportIcons::MenuBitmap(bool cup, UINT dpi)
{
    int width = GetSystemMetricsForDpi(SM_CXMENUCHECK, dpi);
    int height = GetSystemMetricsForDpi(SM_CYMENUCHECK, dpi);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap == nullptr)
        return nullptr;
    // Menus want premultiplied alpha, top row first.
    Bitmap target(width, height, width * 4, PixelFormat32bppPARGB, static_cast<BYTE *>(bits));
    Graphics graphics(&target);
    float size = static_cast<float>((std::min)(width, height));
    float x = (width - size) / 2, y = (height - size) / 2;
    if (cup)
        DrawCup(graphics, x, y, size, Color(255, 168, 121, 0));
    else
        DrawStar(graphics, x, y, size, kStarColor);
    graphics.Flush(FlushIntentionSync);
    return bitmap;
}
