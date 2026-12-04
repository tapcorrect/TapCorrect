#include "candidate_window.h"

#include <windowsx.h>
#include <shellscalingapi.h>
#include <algorithm>

namespace
{
    constexpr wchar_t kWindowClassName[] = L"PredictiveInputCandidateWindow";
    constexpr int kBasePointSize = 11;     // at 96 DPI
    constexpr int kBaseHintPointSize = 8;  // the key hints under the words
    constexpr COLORREF kHintColor = RGB(96, 96, 104);
    constexpr int kBasePaddingX = 14;      // at 96 DPI
    constexpr int kBasePaddingY = 10;
    constexpr int kBaseMinSegmentWidth = 52;
    constexpr int kBaseMargin = 10;        // gap between the bar and the caret
    constexpr int kBaseCornerRadius = 10;
    // Dark enough that the default highlight (plain white) stands out.
    constexpr COLORREF kBackgroundColor = RGB(224, 224, 227);
    constexpr COLORREF kBorderColor = RGB(210, 210, 214);
    constexpr COLORREF kTextColor = RGB(28, 28, 30);
    constexpr COLORREF kHoverColor = RGB(222, 233, 255);
    constexpr COLORREF kDividerColor = RGB(205, 205, 209);

    int Scale(int valueAt96Dpi, UINT dpi)
    {
        return MulDiv(valueAt96Dpi, static_cast<int>(dpi), 96);
    }

    // The bar is per-monitor DPI aware whatever the app it runs in is
    // (an app that only knows one DPI would put it on the wrong monitor): created and
    // placed under this context, in physical screen coordinates, so it lands
    // where the caret is on every monitor and is drawn at that monitor's
    // DPI. Its window procedure then runs in that context by itself.
    class PerMonitorDpiScope
    {
    public:
        PerMonitorDpiScope() : _previous(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {}
        ~PerMonitorDpiScope()
        {
            if (_previous != nullptr)
                SetThreadDpiAwarenessContext(_previous);
        }
        PerMonitorDpiScope(const PerMonitorDpiScope &) = delete;
        PerMonitorDpiScope &operator=(const PerMonitorDpiScope &) = delete;

    private:
        DPI_AWARENESS_CONTEXT _previous;
    };

    UINT DpiForRect(const RECT &rect)
    {
        HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
        UINT dpiX = 96, dpiY = 96;
        if (monitor == nullptr || FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)))
            return 96;
        return dpiX;
    }

    void RegisterWindowClassOnce()
    {
        static bool registered = false;
        if (registered)
            return;

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        wc.lpfnWndProc = CandidateWindow::WndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kWindowClassName;
        RegisterClassExW(&wc);
        registered = true;
    }
}

CandidateWindow::CandidateWindow()
    : _hwnd(nullptr)
    , _font(nullptr)
    , _fontDpi(0)
    , _candidates{L"hello", L"help", L"held"}
    , _middleActive(false)
    , _segmentRects{}
    , _barSize{}
    , _hoveredIndex(-1)
    , _trackingMouseLeave(false)
{
}

CandidateWindow::~CandidateWindow()
{
    if (_font != nullptr)
        DeleteObject(_font);
    if (_hintFont != nullptr)
        DeleteObject(_hintFont);
    if (_hwnd != nullptr)
        DestroyWindow(_hwnd);
}

void CandidateWindow::SetClickHandler(ClickHandler handler)
{
    _clickHandler = std::move(handler);
}

void CandidateWindow::SetCandidates(std::wstring left, std::wstring middle, std::wstring right, bool middleActive)
{
    _candidates[0] = std::move(left);
    _candidates[1] = std::move(middle);
    _candidates[2] = std::move(right);
    _middleActive = middleActive;
}

void CandidateWindow::SetKeyHints(std::wstring middle, std::wstring right)
{
    _hints[0].clear();
    _hints[1] = std::move(middle);
    _hints[2] = std::move(right);
}

void CandidateWindow::EnsureWindow()
{
    if (_hwnd != nullptr)
        return;

    RegisterWindowClassOnce();
    PerMonitorDpiScope perMonitor;

    // No WS_EX_TRANSPARENT here: this window needs to receive clicks. WS_EX_NOACTIVATE plus
    // the WM_MOUSEACTIVATE handler below still keep it from stealing focus.
    _hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kWindowClassName, L"", WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

    if (_hwnd != nullptr)
        SetWindowLongPtrW(_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

void CandidateWindow::UpdateFontForDpi(UINT dpi)
{
    if (_font != nullptr && _fontDpi == dpi)
        return;

    if (_font != nullptr)
        DeleteObject(_font);
    if (_hintFont != nullptr)
        DeleteObject(_hintFont);

    LOGFONTW lf{};
    lf.lfHeight = -MulDiv(kBasePointSize, static_cast<int>(dpi), 72);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");

    _font = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(kBaseHintPointSize, static_cast<int>(dpi), 72);
    _hintFont = CreateFontIndirectW(&lf);
    _fontDpi = dpi;
}

void CandidateWindow::Layout(UINT dpi)
{
    UpdateFontForDpi(dpi);

    int paddingX = Scale(kBasePaddingX, dpi);
    int paddingY = Scale(kBasePaddingY, dpi);
    int minSegmentWidth = Scale(kBaseMinSegmentWidth, dpi);

    HDC dc = GetDC(nullptr);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, _font));

    // The key hints, if any: a second, smaller line under the words.
    std::array<int, 3> hintWidths{};
    _hintHeight = 0;
    if (!_hints[1].empty() || !_hints[2].empty())
    {
        SelectObject(dc, _hintFont);
        for (int i = 0; i < 3; ++i)
        {
            SIZE hintSize{};
            GetTextExtentPoint32W(dc, L"Ag", 2, &hintSize);
            _hintHeight = hintSize.cy;
            if (!_hints[i].empty() &&
                GetTextExtentPoint32W(dc, _hints[i].c_str(), static_cast<int>(_hints[i].size()), &hintSize))
            {
                hintWidths[i] = hintSize.cx;
            }
        }
        SelectObject(dc, _font);
    }

    int x = 0;
    int maxHeight = 0;
    for (int i = 0; i < 3; ++i)
    {
        SIZE textSize{};
        GetTextExtentPoint32W(dc, _candidates[i].c_str(),
            static_cast<int>(_candidates[i].size()), &textSize);

        int contentWidth = (std::max)(static_cast<int>(textSize.cx), hintWidths[i]);
        int segmentWidth = (std::max)(contentWidth + paddingX * 2, minSegmentWidth);
        int segmentHeight = textSize.cy + paddingY * 2 + _hintHeight;
        maxHeight = (std::max)(maxHeight, segmentHeight);

        _segmentRects[i] = RECT{ x, 0, x + segmentWidth, 0 };
        x += segmentWidth;
    }

    for (auto &rect : _segmentRects)
        rect.bottom = maxHeight;

    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);

    _barSize = { x, maxHeight };
}

void CandidateWindow::ShowAt(const RECT &caretRect)
{
    EnsureWindow();
    if (_hwnd == nullptr)
        return;
    // caretRect is in physical coordinates (TextService converts the app's).
    PerMonitorDpiScope perMonitor;

    UINT dpi = DpiForRect(caretRect);
    Layout(dpi);

    int margin = Scale(kBaseMargin, dpi);

    HMONITOR monitor = MonitorFromRect(&caretRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{ sizeof(MONITORINFO) };
    GetMonitorInfoW(monitor, &monitorInfo);
    const RECT &workArea = monitorInfo.rcWork;

    int caretCenterX = (caretRect.left + caretRect.right) / 2;
    int x = caretCenterX - _barSize.cx / 2;
    int y = caretRect.top - _barSize.cy - margin;
    if (y < workArea.top)
        y = caretRect.bottom + margin; // no room above; drop below instead

    // Keep the whole bar on-screen horizontally too.
    x = (std::min)(x, static_cast<int>(workArea.right - _barSize.cx));
    x = (std::max)(x, static_cast<int>(workArea.left));

    SetWindowPos(_hwnd, HWND_TOPMOST, x, y, _barSize.cx, _barSize.cy,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);

    int cornerDiameter = 2 * Scale(kBaseCornerRadius, dpi);
    HRGN rounded = CreateRoundRectRgn(0, 0, _barSize.cx + 1, _barSize.cy + 1, cornerDiameter, cornerDiameter);
    SetWindowRgn(_hwnd, rounded, TRUE); // ownership of rounded transfers here

    InvalidateRect(_hwnd, nullptr, TRUE);
}

void CandidateWindow::Hide()
{
    if (_hwnd != nullptr)
        ShowWindow(_hwnd, SW_HIDE);
    SetHoveredIndex(-1);
}

void CandidateWindow::HideFromAnyThread()
{
    if (_hwnd != nullptr)
        ShowWindowAsync(_hwnd, SW_HIDE);
}

int CandidateWindow::HitTest(POINT clientPt) const
{
    for (int i = 0; i < 3; ++i)
    {
        if (PtInRect(&_segmentRects[i], clientPt))
            return i;
    }
    return -1;
}

void CandidateWindow::SetHoveredIndex(int index)
{
    if (_hoveredIndex == index)
        return;
    _hoveredIndex = index;
    if (_hwnd != nullptr)
        InvalidateRect(_hwnd, nullptr, FALSE);
}

void CandidateWindow::Paint(HDC hdc)
{
    RECT client;
    GetClientRect(_hwnd, &client);

    HBRUSH bg = CreateSolidBrush(kBackgroundColor);
    FillRect(hdc, &client, bg);
    DeleteObject(bg);

    HFONT oldFont = static_cast<HFONT>(SelectObject(hdc, _font));
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, kTextColor);

    for (int i = 0; i < 3; ++i)
    {
        const RECT &seg = _segmentRects[i];
        if (i == 1 && _middleActive)
        {
            // Persistent (not just on-hover) highlight for a live correction
            // Space will apply, in the color picked in the tray.
            HBRUSH activeBrush = CreateSolidBrush(_activeFill);
            FillRect(hdc, &seg, activeBrush);
            DeleteObject(activeBrush);
        }
        else if (i == _hoveredIndex)
        {
            HBRUSH hoverBrush = CreateSolidBrush(kHoverColor);
            FillRect(hdc, &seg, hoverBrush);
            DeleteObject(hoverBrush);
        }

        SetTextColor(hdc, (i == 1 && _middleActive) ? _activeText : kTextColor);
        RECT textRect = seg;
        if (_hintHeight > 0)
        {
            // The word a little higher, its key's name below it.
            int paddingY = Scale(kBasePaddingY, _fontDpi);
            RECT hintRect{ seg.left, seg.bottom - paddingY * 2 / 3 - _hintHeight, seg.right, seg.bottom - paddingY * 2 / 3 };
            textRect.bottom = hintRect.top + paddingY / 3;
            if (!_hints[i].empty())
            {
                HFONT wordFont = static_cast<HFONT>(SelectObject(hdc, _hintFont));
                SetTextColor(hdc, (i == 1 && _middleActive) ? _activeText : kHintColor);
                DrawTextW(hdc, _hints[i].c_str(), static_cast<int>(_hints[i].size()),
                    &hintRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
                SelectObject(hdc, wordFont);
                SetTextColor(hdc, (i == 1 && _middleActive) ? _activeText : kTextColor);
            }
        }
        DrawTextW(hdc, _candidates[i].c_str(), static_cast<int>(_candidates[i].size()),
            &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);

        if (i < 2)
        {
            HPEN dividerPen = CreatePen(PS_SOLID, 1, kDividerColor);
            HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, dividerPen));
            MoveToEx(hdc, seg.right, 0, nullptr);
            LineTo(hdc, seg.right, client.bottom);
            SelectObject(hdc, oldPen);
            DeleteObject(dividerPen);
        }
    }

    SelectObject(hdc, oldFont);

    // A subtle rounded border rather than a bold rectangle - the window's
    // own region (set in ShowAt) already clips it to the same rounded
    // shape, so this just needs to trace that same outline.
    int cornerDiameter = 2 * Scale(kBaseCornerRadius, _fontDpi);
    HPEN borderPen = CreatePen(PS_SOLID, 1, kBorderColor);
    HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, borderPen));
    HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
    RoundRect(hdc, 0, 0, client.right, client.bottom, cornerDiameter, cornerDiameter);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(borderPen);
}

LRESULT CandidateWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(_hwnd, &ps);

        // Double-buffer to avoid flicker on repaint.
        RECT client;
        GetClientRect(_hwnd, &client);
        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBitmap = CreateCompatibleBitmap(hdc, client.right, client.bottom);
        HBITMAP oldBitmap = static_cast<HBITMAP>(SelectObject(memDc, memBitmap));

        Paint(memDc);
        BitBlt(hdc, 0, 0, client.right, client.bottom, memDc, 0, 0, SRCCOPY);

        SelectObject(memDc, oldBitmap);
        DeleteObject(memBitmap);
        DeleteDC(memDc);

        EndPaint(_hwnd, &ps);
        return 0;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
    {
        if (!_trackingMouseLeave)
        {
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, _hwnd, 0 };
            TrackMouseEvent(&tme);
            _trackingMouseLeave = true;
        }
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        SetHoveredIndex(HitTest(pt));
        return 0;
    }
    case WM_MOUSELEAVE:
        _trackingMouseLeave = false;
        SetHoveredIndex(-1);
        return 0;
    case WM_LBUTTONDOWN:
    {
        POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        int index = HitTest(pt);
        if (index >= 0 && _clickHandler)
            _clickHandler(index);
        return 0;
    }
    case kSegmentQuery:
    {
        // For the typing tests (scripts\e2e_typing.ps1, ClickPopup): where
        // segment wParam is, so a test clicks it at any DPI - its left and
        // right client x, packed; 0 if there's no such segment. Read-only.
        size_t index = static_cast<size_t>(wParam);
        if (index >= _segmentRects.size())
            return 0;
        return MAKELRESULT(_segmentRects[index].left, _segmentRects[index].right);
    }
    default:
        return DefWindowProcW(_hwnd, msg, wParam, lParam);
    }
}

// Runs on the host app's thread: no exception may leave it (see
// text_service.cpp).
LRESULT CALLBACK CandidateWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
try
{
    // GWLP_USERDATA isn't set until EnsureWindow() returns from
    // CreateWindowExW, so messages that arrive during creation itself
    // (WM_NCCREATE, WM_CREATE, ...) fall through to DefWindowProcW here.
    CandidateWindow *self = reinterpret_cast<CandidateWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr)
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    return self->HandleMessage(msg, wParam, lParam);
}
catch (...)
{
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CandidateWindow::SetActiveColors(COLORREF fill, COLORREF text)
{
    if (fill == _activeFill && text == _activeText)
        return;
    _activeFill = fill;
    _activeText = text;
    if (_hwnd != nullptr)
        InvalidateRect(_hwnd, nullptr, FALSE);
}
