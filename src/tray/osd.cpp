#include "osd.h"

#include <shellscalingapi.h>

namespace
{
    constexpr wchar_t kWindowClassName[] = L"PredictiveInputOsd";
    constexpr UINT_PTR kHideTimerId = 1;
    constexpr UINT kVisibleMilliseconds = 1300;

    // All at 96 DPI, scaled to the target monitor's DPI.
    constexpr int kBasePointSize = 13;
    constexpr int kBasePaddingX = 22;
    constexpr int kBasePaddingY = 12;
    constexpr int kBaseCornerRadius = 10;
    constexpr int kBaseBottomMargin = 96;   // above the work area's bottom (taskbar)

    constexpr COLORREF kBackground = RGB(32, 32, 32);
    constexpr COLORREF kForeground = RGB(255, 255, 255);
    constexpr BYTE kOpacity = 235;

    int Scale(int valueAt96Dpi, UINT dpi)
    {
        return MulDiv(valueAt96Dpi, static_cast<int>(dpi), 96);
    }
}

Osd::~Osd()
{
    if (_font != nullptr)
        DeleteObject(_font);
    if (_hwnd != nullptr)
        DestroyWindow(_hwnd);
}

void Osd::EnsureWindow()
{
    if (_hwnd != nullptr)
        return;

    static bool registered = false;
    if (!registered)
    {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWindowClassName;
        RegisterClassExW(&wc);
        registered = true;
    }

    // WS_EX_TRANSPARENT + WS_EX_LAYERED: clicks go straight through to
    // whatever is underneath. WS_EX_NOACTIVATE: never steals focus from the
    // app the user was typing in when they pressed the shortcut.
    _hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT,
        kWindowClassName, L"", WS_POPUP,
        0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    if (_hwnd != nullptr)
        SetLayeredWindowAttributes(_hwnd, 0, kOpacity, LWA_ALPHA);
}

void Osd::Show(const std::wstring &text)
{
    EnsureWindow();
    if (_hwnd == nullptr)
        return;
    _text = text;
    // Never displayed (no caption, no taskbar entry), but makes the current
    // message readable from outside - scripts/e2e_hotkeys.ps1 checks it.
    SetWindowTextW(_hwnd, _text.c_str());

    // The monitor the user is working on: the one with the foreground
    // window, not necessarily the primary one.
    HMONITOR monitor = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    UINT dpiX = 96, dpiY = 96;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
        dpiX = 96;
    _dpi = dpiX;

    if (_font == nullptr || _fontDpi != _dpi)
    {
        if (_font != nullptr)
            DeleteObject(_font);
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(kBasePointSize, static_cast<int>(_dpi), 72);
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfCharSet = DEFAULT_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcscpy_s(lf.lfFaceName, L"Segoe UI");
        _font = CreateFontIndirectW(&lf);
        _fontDpi = _dpi;
    }

    SIZE textSize{};
    HDC hdc = GetDC(_hwnd);
    HGDIOBJ oldFont = SelectObject(hdc, _font);
    GetTextExtentPoint32W(hdc, _text.c_str(), static_cast<int>(_text.size()), &textSize);
    SelectObject(hdc, oldFont);
    ReleaseDC(_hwnd, hdc);

    int width = textSize.cx + 2 * Scale(kBasePaddingX, _dpi);
    int height = textSize.cy + 2 * Scale(kBasePaddingY, _dpi);
    const RECT &work = info.rcWork;
    int x = work.left + (work.right - work.left - width) / 2;
    int y = work.bottom - Scale(kBaseBottomMargin, _dpi) - height;

    int cornerDiameter = 2 * Scale(kBaseCornerRadius, _dpi);
    HRGN rounded = CreateRoundRectRgn(0, 0, width + 1, height + 1, cornerDiameter, cornerDiameter);
    SetWindowRgn(_hwnd, rounded, FALSE); // ownership of rounded transfers here

    SetWindowPos(_hwnd, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(_hwnd, nullptr, TRUE);
    UpdateWindow(_hwnd);

    SetTimer(_hwnd, kHideTimerId, kVisibleMilliseconds, nullptr); // restarts if already running
}

void Osd::Paint(HDC hdc)
{
    RECT client{};
    GetClientRect(_hwnd, &client);

    HBRUSH background = CreateSolidBrush(kBackground);
    FillRect(hdc, &client, background);
    DeleteObject(background);

    HGDIOBJ oldFont = SelectObject(hdc, _font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kForeground);
    DrawTextW(hdc, _text.c_str(), static_cast<int>(_text.size()), &client,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(hdc, oldFont);
}

LRESULT CALLBACK Osd::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE)
    {
        auto *create = reinterpret_cast<CREATESTRUCTW *>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto *self = reinterpret_cast<Osd *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        if (self != nullptr)
            self->Paint(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1; // Paint fills everything
    case WM_TIMER:
        if (wParam == kHideTimerId)
        {
            KillTimer(hwnd, kHideTimerId);
            ShowWindow(hwnd, SW_HIDE);
        }
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}
