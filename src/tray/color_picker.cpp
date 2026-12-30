#include "color_picker.h"
#include "tray_text.h"
#include "window_colors.h"
#include "../common/highlight_colors.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <string>
#include <vector>

namespace
{
    using TrayText::Pick;

    enum ControlId
    {
        kIdHex = 1000,
        kIdDone,
        kIdAccent,
        kIdField,
        kIdStrip,
        kIdQuickBase = 1100,
    };

    // Sizes at 96 DPI.
    constexpr int kPad = 14;
    constexpr int kInner = 272;
    constexpr int kFieldHeight = 140;
    constexpr int kStripHeight = 16;
    constexpr int kKnob = 16;

    ColorPicker::Request g_request;
    HWND g_window = nullptr;
    HWND g_field, g_strip, g_hex;
    BarLook::Hsv g_hsv;
    bool g_filling = false; // the number is being set, not typed
    bool g_cancelled = false;
    HBRUSH g_whiteBrush = nullptr;

    int Scale(int value) { return MulDiv(value, static_cast<int>(g_request.dpi), 96); }

    // The quick picks: the strong presets without white, which has no
    // color, and the accent, which has a button of its own.
    constexpr int kQuickCount = HighlightPalette::kCount - 2;
    Bar::Color QuickColor(int index) { return HighlightPalette::kPresets[index + 1].strong; }

    void Show(Bar::Color color, bool typed)
    {
        // A gray has no hue and black no saturation: the knobs stay where
        // they were instead of jumping to the left.
        BarLook::Hsv hsv = BarLook::ToHsv(color);
        if (hsv.saturation == 0)
            hsv.hue = g_hsv.hue;
        if (hsv.value == 0)
            hsv.saturation = g_hsv.saturation;
        g_hsv = hsv;
        if (!typed)
        {
            std::string hex = BarLook::ToHex(color);
            g_filling = true;
            SetWindowTextW(g_hex, std::wstring(hex.begin(), hex.end()).c_str());
            g_filling = false;
        }
        InvalidateRect(g_window, nullptr, FALSE);
        InvalidateRect(g_field, nullptr, FALSE);
        InvalidateRect(g_strip, nullptr, FALSE);
    }

    void Changed(std::optional<Bar::Color> color)
    {
        if (g_request.changed)
            g_request.changed(color);
    }

    // Moved in the field or on the strip. The hue and the saturation are
    // kept as moved: the color itself may not hold them (black).
    void Moved()
    {
        BarLook::Hsv moved = g_hsv;
        Bar::Color color = BarLook::FromHsv(moved);
        Show(color, false);
        g_hsv = moved;
        Changed(color);
    }

    void DrawKnob(HDC dc, int x, int y, COLORREF fill, bool focus)
    {
        int radius = Scale(kKnob) / 2;
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
        auto circle = [&](int size, COLORREF color)
        {
            SetDCBrushColor(dc, color);
            SetDCPenColor(dc, color);
            Ellipse(dc, x - size, y - size, x + size + 1, y + size + 1);
        };
        circle(radius, focus ? RGB(0, 103, 192) : RGB(90, 90, 96));
        circle(radius - (std::max)(1, Scale(focus ? 2 : 1)), RGB(255, 255, 255));
        circle(radius - Scale(4), fill);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
    }

    COLORREF Rgb(Bar::Color color) { return RGB(color.r, color.g, color.b); }

    // The field (white to the hue, down to black) or the strip of all
    // hues, with its knob. The knobs stay inside: half a knob is left free
    // around the colors.
    void PaintColors(HWND hwnd, bool field)
    {
        PAINTSTRUCT paint;
        HDC target = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const int width = client.right, height = client.bottom;
        HDC dc = CreateCompatibleDC(target);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void *bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(target, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (dc != nullptr && bitmap != nullptr)
        {
            HGDIOBJ old = SelectObject(dc, bitmap);
            auto *pixels = static_cast<DWORD *>(bits);
            auto pack = [](Bar::Color c) { return static_cast<DWORD>(c.r << 16 | c.g << 8 | c.b); };
            if (field)
            {
                const Bar::Color hue = BarLook::FromHsv({ g_hsv.hue, 1, 1 });
                std::vector<Bar::Color> top(width);
                for (int x = 0; x < width; ++x)
                    top[x] = BarLook::Mix(HighlightPalette::kWhite, hue, 100 * x / (std::max)(1, width - 1));
                for (int y = 0; y < height; ++y)
                {
                    const int light = 256 * (height - 1 - y) / (std::max)(1, height - 1);
                    for (int x = 0; x < width; ++x)
                    {
                        auto shade = [light](int c) { return static_cast<unsigned char>((std::min)(255, c * light / 256)); };
                        pixels[y * width + x] = pack({ shade(top[x].r), shade(top[x].g), shade(top[x].b) });
                    }
                }
            }
            else
            {
                for (int x = 0; x < width; ++x)
                {
                    DWORD color = pack(BarLook::FromHsv({ 359.9 * x / (std::max)(1, width - 1), 1, 1 }));
                    for (int y = 0; y < height; ++y)
                        pixels[y * width + x] = color;
                }
            }
            GdiFlush();
            const int half = Scale(kKnob) / 2;
            auto at = [half](double part, int length) { return half + static_cast<int>(part * (length - 1 - 2 * half)); };
            const bool focus = GetFocus() == hwnd;
            if (field)
                DrawKnob(dc, at(g_hsv.saturation, width), at(1 - g_hsv.value, height), Rgb(BarLook::FromHsv(g_hsv)), focus);
            else
                DrawKnob(dc, at(g_hsv.hue / 359.9, width), height / 2, Rgb(BarLook::FromHsv({ g_hsv.hue, 1, 1 })), focus);
            BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
            SelectObject(dc, old);
        }
        if (bitmap != nullptr)
            DeleteObject(bitmap);
        if (dc != nullptr)
            DeleteDC(dc);
        EndPaint(hwnd, &paint);
    }

    LRESULT CALLBACK ColorsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        const bool field = GetDlgCtrlID(hwnd) == kIdField;
        switch (msg)
        {
        case WM_PAINT:
            PaintColors(hwnd, field);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;
        case WM_LBUTTONDOWN:
            SetFocus(hwnd);
            SetCapture(hwnd);
            [[fallthrough]];
        case WM_MOUSEMOVE:
        {
            if (GetCapture() != hwnd)
                return 0;
            RECT client{};
            GetClientRect(hwnd, &client);
            const int half = Scale(kKnob) / 2;
            auto part = [half](int at, int length)
            { return std::clamp(static_cast<double>(at - half) / (std::max)(1, length - 1 - 2 * half), 0.0, 1.0); };
            if (field)
            {
                g_hsv.saturation = part(GET_X_LPARAM(lParam), client.right);
                g_hsv.value = 1 - part(GET_Y_LPARAM(lParam), client.bottom);
            }
            else
            {
                g_hsv.hue = 359.9 * part(GET_X_LPARAM(lParam), client.right);
            }
            Moved();
            return 0;
        }
        case WM_LBUTTONUP:
            if (GetCapture() == hwnd)
                ReleaseCapture();
            return 0;
        case WM_KEYDOWN:
        {
            const int right = wParam == VK_RIGHT ? 1 : wParam == VK_LEFT ? -1 : 0;
            const int up = wParam == VK_UP ? 1 : wParam == VK_DOWN ? -1 : 0;
            if (right == 0 && up == 0)
                break;
            if (field)
            {
                g_hsv.saturation = std::clamp(g_hsv.saturation + right * 0.02, 0.0, 1.0);
                g_hsv.value = std::clamp(g_hsv.value + up * 0.02, 0.0, 1.0);
            }
            else
            {
                g_hsv.hue = std::clamp(g_hsv.hue + (right + up) * 3.0, 0.0, 359.9);
            }
            Moved();
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_COMMAND:
        {
            const int id = LOWORD(wParam);
            if (id == kIdHex && HIWORD(wParam) == EN_CHANGE && !g_filling)
            {
                wchar_t typed[16] = {};
                GetWindowTextW(g_hex, typed, ARRAYSIZE(typed));
                std::string text;
                for (const wchar_t *c = typed; *c != 0; ++c)
                    text += *c < 128 ? static_cast<char>(*c) : '?';
                // Half typed is no color yet: nothing changes.
                if (std::optional<Bar::Color> color = BarLook::FromHex(text))
                {
                    Show(*color, true);
                    Changed(color);
                }
            }
            else if (id == kIdAccent)
            {
                Show(HighlightColors::SystemAccent().value_or(HighlightPalette::kPresets[HighlightPalette::kAccent].strong), false);
                Changed(std::nullopt);
            }
            else if (id >= kIdQuickBase && id < kIdQuickBase + kQuickCount)
            {
                Show(QuickColor(id - kIdQuickBase), false);
                Changed(QuickColor(id - kIdQuickBase));
            }
            else if (id == kIdDone || id == IDOK || id == IDCANCEL)
            {
                g_cancelled = id == IDCANCEL;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_DRAWITEM:
        {
            auto *item = reinterpret_cast<const DRAWITEMSTRUCT *>(lParam);
            RECT r = item->rcItem;
            FillRect(item->hDC, &r, g_whiteBrush);
            HGDIOBJ oldBrush = SelectObject(item->hDC, GetStockObject(DC_BRUSH));
            HGDIOBJ oldPen = SelectObject(item->hDC, GetStockObject(DC_PEN));
            const bool focus = (item->itemState & ODS_FOCUS) != 0;
            SetDCBrushColor(item->hDC, Rgb(QuickColor(static_cast<int>(item->CtlID) - kIdQuickBase)));
            SetDCPenColor(item->hDC, WindowColors::Text(focus ? RGB(0, 0, 0) : RGB(150, 150, 156)));
            RoundRect(item->hDC, r.left, r.top, r.right, r.bottom, Scale(8), Scale(8));
            SelectObject(item->hDC, oldPen);
            SelectObject(item->hDC, oldBrush);
            return TRUE;
        }
        case WM_PAINT:
        {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(hwnd, &paint);
            HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
            HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
            SetDCBrushColor(dc, Rgb(BarLook::FromHsv(g_hsv)));
            SetDCPenColor(dc, WindowColors::Text(RGB(150, 150, 156)));
            const int top = kPad + kFieldHeight + 12 + kStripHeight + 14;
            RoundRect(dc, Scale(kPad), Scale(top), Scale(kPad + 48), Scale(top + 30), Scale(8), Scale(8));
            SelectObject(dc, oldPen);
            SelectObject(dc, oldBrush);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
        {
            RECT client{};
            GetClientRect(hwnd, &client);
            FillRect(reinterpret_cast<HDC>(wParam), &client, g_whiteBrush);
            return 1;
        }
        case WM_ACTIVATE:
            // Clicked elsewhere: done. Posted, for the click to arrive first.
            if (LOWORD(wParam) == WA_INACTIVE && !g_request.offScreen)
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
        {
            g_window = nullptr;
            auto closed = std::move(g_request.closed);
            bool cancelled = g_cancelled;
            g_request = {};
            if (closed)
                closed(cancelled);
            return 0;
        }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

namespace ColorPicker
{
    HWND Window() { return g_window; }

    void Close()
    {
        if (g_window != nullptr)
            DestroyWindow(g_window);
    }

    bool HandleDialogMessage(MSG *msg)
    {
        return g_window != nullptr && (msg->hwnd == g_window || IsChild(g_window, msg->hwnd)) &&
            IsDialogMessageW(g_window, msg) != FALSE;
    }

    void Open(HINSTANCE instance, const Request &request)
    {
        Close();
        if (g_whiteBrush != nullptr)
            DeleteObject(g_whiteBrush);
        g_whiteBrush = CreateSolidBrush(WindowColors::Back());
        static bool registered = false;
        if (!registered)
        {
            WNDCLASSEXW windowClass{};
            windowClass.cbSize = sizeof(windowClass);
            windowClass.style = CS_DROPSHADOW;
            windowClass.lpfnWndProc = WindowProc;
            windowClass.hInstance = instance;
            windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            windowClass.lpszClassName = L"TapCorrectColorPicker";
            RegisterClassExW(&windowClass);
            windowClass.style = 0;
            windowClass.lpfnWndProc = ColorsProc;
            windowClass.hCursor = LoadCursorW(nullptr, IDC_CROSS);
            windowClass.lpszClassName = L"TapCorrectColors";
            RegisterClassExW(&windowClass);
            registered = true;
        }
        g_request = request;
        g_cancelled = false;
        g_hsv = {};

        const int fieldTop = kPad;
        const int stripTop = fieldTop + kFieldHeight + 12;
        const int numberTop = stripTop + kStripHeight + 14;
        const int quickTop = numberTop + 30 + 12;
        const int width = Scale(kInner + 2 * kPad) + 2;
        const int height = Scale((request.forHighlight ? quickTop + 28 : numberTop + 30) + kPad) + 2;

        MONITORINFO monitor{ sizeof(monitor) };
        GetMonitorInfoW(MonitorFromRect(&request.anchor, MONITOR_DEFAULTTONEAREST), &monitor);
        const RECT &work = monitor.rcWork;
        int x = request.anchor.left;
        int y = request.anchor.bottom + Scale(6);
        if (!request.offScreen)
        {
            if (y + height > work.bottom)
                y = request.anchor.top - Scale(6) - height;
            x = (std::max)(static_cast<int>(work.left), (std::min)(x, static_cast<int>(work.right) - width));
            y = (std::max)(static_cast<int>(work.top), y);
        }
        g_window = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_TOOLWINDOW, L"TapCorrectColorPicker", request.title,
            WS_POPUP | WS_BORDER | WS_CLIPCHILDREN, x, y, width, height, request.owner, nullptr, instance, nullptr);
        if (g_window == nullptr)
        {
            g_request = {};
            return;
        }
        DWORD corner = 2; // DWMWCP_ROUND; unknown to Windows 10, which keeps them square
        DwmSetWindowAttribute(g_window, 33, &corner, sizeof(corner));

        auto add = [&](const wchar_t *type, const wchar_t *text, DWORD style, int id, int left, int top, int w, int h, HFONT font)
        {
            HWND control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, Scale(left), Scale(top),
                Scale(w), Scale(h), g_window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            return control;
        };
        g_field = add(L"TapCorrectColors", Pick(L"Saturation and brightness", L"S\x00E4ttigung und Helligkeit"), 0, kIdField, kPad,
            fieldTop, kInner, kFieldHeight, request.font);
        g_strip = add(L"TapCorrectColors", Pick(L"Hue", L"Farbton"), 0, kIdStrip, kPad, stripTop, kInner, kStripHeight, request.font);
        g_hex = add(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | ES_CENTER, kIdHex, kPad + 58, numberTop + 1, 96, 28, request.font);
        SendMessageW(g_hex, EM_SETLIMITTEXT, 7, 0);
        add(L"BUTTON", Pick(L"Done", L"Fertig"), BS_DEFPUSHBUTTON, kIdDone, kPad + kInner - 100, numberTop, 100, 30, request.font);
        if (request.forHighlight)
        {
            add(L"BUTTON", Pick(L"Windows accent", L"Windows-Akzent"), BS_PUSHBUTTON, kIdAccent, kPad, quickTop, 118, 28, request.smallFont);
            for (int i = 0; i < kQuickCount; ++i)
            {
                const HighlightPalette::Preset &preset = HighlightPalette::kPresets[i + 1];
                add(L"BUTTON", TrayText::German() ? preset.germanName : preset.name, BS_OWNERDRAW, kIdQuickBase + i,
                    kPad + kInner - (kQuickCount - i) * 30 + 2, quickTop, 28, 28, request.font);
            }
        }
        Show(request.color, false);
        ShowWindow(g_window, request.offScreen ? SW_SHOWNOACTIVATE : SW_SHOW);
        if (!request.offScreen)
            SetFocus(g_field);
    }
}
