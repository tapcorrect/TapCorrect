#include "candidate_window.h"
#include "spoken_word.h"

#include "bar_alpha.h"
#include "bar_geometry.h"

#include <windowsx.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cstdint>
#include <vector>

namespace
{
    constexpr wchar_t kWindowClassName[] = L"PredictiveInputCandidateWindow";

    // Long enough for a browser to lay out a letter (HideSoon).
    constexpr UINT_PTR kHideTimer = 1;
    constexpr UINT kHideDelayMs = 250;
    // The look and the geometry are shared with the other systems
    // (bar_geometry.h); only the drawing is Windows'.
    constexpr COLORREF ToColorRef(Bar::Color color)
    {
        return RGB(color.r, color.g, color.b);
    }

    int Scale(int valueAt96Dpi, UINT dpi)
    {
        return Bar::Scale(valueAt96Dpi, static_cast<int>(dpi));
    }

    RECT ToRect(const Bar::Rect &rect)
    {
        return RECT{ rect.left, rect.top, rect.right, rect.bottom };
    }

    // A picture in memory to paint on.
    class Canvas
    {
    public:
        Canvas(int width, int height) : _dc(CreateCompatibleDC(nullptr))
        {
            BITMAPINFO info{};
            info.bmiHeader = { sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB };
            void *bits = nullptr;
            _bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (_bitmap != nullptr)
                _old = SelectObject(_dc, _bitmap);
            pixels = static_cast<uint32_t *>(bits);
        }
        ~Canvas()
        {
            if (_bitmap != nullptr)
            {
                SelectObject(_dc, _old);
                DeleteObject(_bitmap);
            }
            DeleteDC(_dc);
        }
        Canvas(const Canvas &) = delete;
        Canvas &operator=(const Canvas &) = delete;

        HDC Dc() const { return _dc; }
        uint32_t *pixels = nullptr; // null when there was no memory

    private:
        HDC _dc;
        HBITMAP _bitmap = nullptr;
        HGDIOBJ _old = nullptr;
    };

    // A filled rectangle with smooth round corners; GDI's have steps.
    void FillRounded(uint32_t *pixels, int stride, const Bar::Rect &rect, int radius, Bar::Color color)
    {
        const int width = rect.right - rect.left, height = rect.bottom - rect.top;
        for (int y = 0; y < height; ++y)
        {
            uint32_t *row = pixels + static_cast<ptrdiff_t>(rect.top + y) * stride + rect.left;
            for (int x = 0; x < width; ++x)
            {
                const double part = BarAlpha::Coverage(x, y, width, height, radius);
                auto mix = [part](int below, int above) { return static_cast<uint32_t>(below + (above - below) * part + 0.5); };
                const uint32_t pixel = row[x];
                row[x] = mix(pixel >> 16 & 0xFF, color.r) << 16 | mix(pixel >> 8 & 0xFF, color.g) << 8 | mix(pixel & 0xFF, color.b);
            }
        }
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

    // The class belongs to the module this code is in, never to the app: two
    // versions of the text service can be in one app, and the second would
    // otherwise get windows run by the first one's code.
    HINSTANCE OwnModule()
    {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&CandidateWindow::WndProc), &self);
        return self;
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
        wc.hInstance = OwnModule();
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
    if (_hwnd != nullptr)
        DestroyWindow(_hwnd);
    if (_speaker != nullptr)
        DestroyWindow(_speaker);
}

void CandidateWindow::SetClickHandler(ClickHandler handler)
{
    _clickHandler = std::move(handler);
}

void CandidateWindow::SetCandidates(std::wstring left, std::wstring middle, std::wstring right, bool middleActive,
    bool mirrored)
{
    _candidates[0] = std::move(left);
    _candidates[1] = std::move(middle);
    _candidates[2] = std::move(right);
    _middleActive = middleActive;
    _mirrored = mirrored;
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
        nullptr, nullptr, OwnModule(), nullptr);

    if (_hwnd != nullptr)
        SetWindowLongPtrW(_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

void CandidateWindow::UpdateFont(UINT dpi)
{
    if (_font != nullptr && _fontDpi == dpi && _fontCompact == _compact)
        return;

    if (_font != nullptr)
        DeleteObject(_font);

    LOGFONTW lf{};
    lf.lfHeight = -Bar::FontPixels(static_cast<int>(dpi), _compact);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, L"Segoe UI");

    _font = CreateFontIndirectW(&lf);
    _fontDpi = dpi;
    _fontCompact = _compact;
}

void CandidateWindow::Layout(UINT dpi)
{
    UpdateFont(dpi);

    HDC dc = GetDC(nullptr);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, _font));
    std::array<Bar::Size, 3> textSizes{};
    for (int i = 0; i < 3; ++i)
    {
        SIZE textSize{};
        GetTextExtentPoint32W(dc, _candidates[i].c_str(),
            static_cast<int>(_candidates[i].size()), &textSize);
        textSizes[i] = { static_cast<int>(textSize.cx), static_cast<int>(textSize.cy) };
    }
    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);

    _layout = Bar::LayOut(textSizes, static_cast<int>(dpi), _mirrored, _compact);
    for (int i = 0; i < 3; ++i)
        _segmentRects[i] = ToRect(_layout.segments[i]);
    _barSize = { _layout.size.width, _layout.size.height };
}

void CandidateWindow::ShowAt(const RECT &caretRect)
{
    EnsureWindow();
    if (_hwnd == nullptr)
        return;
    KillTimer(_hwnd, kHideTimer);
    // caretRect is in physical coordinates (TextService converts the app's).
    PerMonitorDpiScope perMonitor;

    UINT dpi = DpiForRect(caretRect);
    Layout(dpi);

    HMONITOR monitor = MonitorFromRect(&caretRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{ sizeof(MONITORINFO) };
    GetMonitorInfoW(monitor, &monitorInfo);
    const RECT &workArea = monitorInfo.rcWork;

    Bar::Point place = Bar::Place(
        Bar::Rect{ caretRect.left, caretRect.top, caretRect.right, caretRect.bottom },
        Bar::Size{ _barSize.cx, _barSize.cy },
        Bar::Rect{ workArea.left, workArea.top, workArea.right, workArea.bottom },
        static_cast<int>(dpi), _compact);
    int x = place.x;
    int y = place.y;

    // Off again clears what a see-through bar left (its next drawing sets
    // the whole picture anew).
    const LONG_PTR style = GetWindowLongPtrW(_hwnd, GWL_EXSTYLE);
    const LONG_PTR wanted = IsSeeThrough() ? style | WS_EX_LAYERED : style & ~static_cast<LONG_PTR>(WS_EX_LAYERED);
    if (style != wanted)
        SetWindowLongPtrW(_hwnd, GWL_EXSTYLE, wanted);

    if (IsSeeThrough())
    {
        // Its corners come with the picture, drawn before it is shown.
        SetWindowRgn(_hwnd, nullptr, FALSE);
        SetWindowPos(_hwnd, HWND_TOPMOST, x, y, _barSize.cx, _barSize.cy, SWP_NOACTIVATE | SWP_NOREDRAW);
        PresentSeeThrough();
        ShowWindow(_hwnd, SW_SHOWNOACTIVATE);
        return;
    }

    SetWindowPos(_hwnd, HWND_TOPMOST, x, y, _barSize.cx, _barSize.cy,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);

    int cornerDiameter = 2 * Scale(Bar::kCornerRadius, dpi);
    HRGN rounded = CreateRoundRectRgn(0, 0, _barSize.cx + 1, _barSize.cy + 1, cornerDiameter, cornerDiameter);
    SetWindowRgn(_hwnd, rounded, TRUE); // ownership of rounded transfers here

    // At once: a paint message waits until the app has nothing else to do,
    // and a bar that grew would stand there half empty until then.
    RedrawWindow(_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
}

void CandidateWindow::Hide()
{
    if (_hwnd != nullptr)
    {
        KillTimer(_hwnd, kHideTimer);
        ShowWindow(_hwnd, SW_HIDE);
    }
    SetHoveredIndex(-1);
}

void CandidateWindow::HideSoon()
{
    if (!IsVisible())
        return;
    if (SetTimer(_hwnd, kHideTimer, kHideDelayMs, nullptr) == 0)
        Hide();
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
    Redraw();
}

void CandidateWindow::Redraw()
{
    if (_hwnd == nullptr || !IsWindowVisible(_hwnd))
        return;
    if (IsSeeThrough())
        PresentSeeThrough();
    else
        InvalidateRect(_hwnd, nullptr, FALSE);
}

void CandidateWindow::PresentSeeThrough()
{
    if (_barSize.cx <= 0 || _barSize.cy <= 0)
        return;
    Canvas canvas(_barSize.cx, _barSize.cy);
    if (canvas.pixels == nullptr)
        return;
    DrawSeeThrough(canvas.Dc(), canvas.pixels);

    POINT source{};
    SIZE size{ _barSize };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(_hwnd, nullptr, nullptr, &size, canvas.Dc(), &source, 0, &blend, ULW_ALPHA);
}

std::vector<uint32_t> CandidateWindow::Picture(UINT dpi, SIZE &size)
{
    Layout(dpi);
    size = _barSize;
    Canvas canvas(size.cx, size.cy);
    if (canvas.pixels == nullptr)
        return {};
    if (IsSeeThrough())
        DrawSeeThrough(canvas.Dc(), canvas.pixels);
    else
        Paint(canvas.Dc(), canvas.pixels, Part::Whole);
    GdiFlush();
    return { canvas.pixels, canvas.pixels + static_cast<size_t>(size.cx) * static_cast<size_t>(size.cy) };
}

void CandidateWindow::DrawSeeThrough(HDC hdc, uint32_t *pixels)
{
    const int width = _barSize.cx, height = _barSize.cy;
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);

    auto picture = [&](uint32_t start, Part part)
    {
        std::fill(pixels, pixels + count, start);
        Paint(hdc, pixels, part);
        GdiFlush();
        return std::vector<uint32_t>(pixels, pixels + count);
    };
    const std::vector<uint32_t> bare = picture(0, Part::Bare);
    const std::vector<uint32_t> onBlack = picture(0, Part::Words);
    const std::vector<uint32_t> onWhite = picture(0xFFFFFF, Part::Words);
    BarAlpha::Compose(bare.data(), onBlack.data(), onWhite.data(), pixels, width, height, _opacity.background,
        _opacity.words, Scale(Bar::kCornerRadius, _fontDpi),
        static_cast<uint32_t>(_look.palette.text.r << 16 | _look.palette.text.g << 8 | _look.palette.text.b));
}

void CandidateWindow::Paint(HDC hdc, uint32_t *pixels, Part part)
{
    const RECT client{ 0, 0, _barSize.cx, _barSize.cy };
    const BarLook::Palette &palette = _look.palette;

    // Persistent (not just under the mouse) for a live correction Space will
    // apply, in the color picked in the settings.
    const int active = _middleActive ? 1 : -1;
    const int hovered = _hoveredIndex != active ? _hoveredIndex : -1;
    auto mark = [&](int index, Bar::Color color)
    {
        if (index < 0)
            return;
        GdiFlush();
        const Bar::Mark place = Bar::Highlight(_layout, index, static_cast<int>(_fontDpi), _highlightMargin);
        FillRounded(pixels, _barSize.cx, place.rect, place.radius, color);
    };

    auto outline = [&](COLORREF color)
    {
        const int cornerDiameter = 2 * Scale(Bar::kCornerRadius, _fontDpi);
        HPEN pen = CreatePen(PS_SOLID, 1, color);
        HGDIOBJ oldPen = SelectObject(hdc, pen);
        HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        RoundRect(hdc, 0, 0, client.right, client.bottom, cornerDiameter, cornerDiameter);
        SelectObject(hdc, oldBrush);
        SelectObject(hdc, oldPen);
        DeleteObject(pen);
    };

    if (part != Part::Words)
    {
        HBRUSH bg = CreateSolidBrush(ToColorRef(palette.background));
        FillRect(hdc, &client, bg);
        DeleteObject(bg);

        HPEN dividerPen = CreatePen(PS_SOLID, 1, ToColorRef(palette.divider));
        HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, dividerPen));
        for (int divider : _layout.dividers)
        {
            MoveToEx(hdc, divider, 0, nullptr);
            LineTo(hdc, divider, client.bottom);
        }

        // A subtle rounded border rather than a bold rectangle - the window's
        // own region (set in ShowAt) already clips it to the same rounded
        // shape, so this just needs to trace that same outline.
        outline(ToColorRef(palette.border));
        SelectObject(hdc, oldPen);
        DeleteObject(dividerPen);
    }
    if (part == Part::Bare)
        return;

    mark(hovered, palette.hover);
    mark(active, _look.active.fill);
    // The round corners again, over an outer field under the mouse. Where
    // only the words are drawn, their place stays as empty as the corner is.
    outline(part == Part::Whole ? ToColorRef(palette.border) : GetPixel(hdc, 0, 0));

    HFONT oldFont = static_cast<HFONT>(SelectObject(hdc, _font));
    SetBkMode(hdc, TRANSPARENT);
    for (int i = 0; i < 3; ++i)
    {
        SetTextColor(hdc, ToColorRef(i == active ? _look.active.text : palette.text));
        RECT textRect = _segmentRects[i];
        DrawTextW(hdc, _candidates[i].c_str(), static_cast<int>(_candidates[i].size()),
            &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }
    SelectObject(hdc, oldFont);
}

void CandidateWindow::SayAloud(const std::wstring &before, const std::wstring &after)
{
    if (!SpokenWord::IsWanted())
        return;
    std::wstring word = SpokenWord::ToSay(before, after);
    if (word.empty())
        return;
    EnsureWindow();
    if (_hwnd == nullptr)
        return;
    _toSay.push_back(std::move(word));
    PostMessageW(_hwnd, kSayAloud, 0, 0);
}

LRESULT CandidateWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(_hwnd, &ps);
        if (IsSeeThrough())
        {
            EndPaint(_hwnd, &ps); // drawn by PresentSeeThrough
            return 0;
        }

        // Double-buffer to avoid flicker on repaint.
        Canvas canvas(_barSize.cx, _barSize.cy);
        if (canvas.pixels != nullptr)
        {
            Paint(canvas.Dc(), canvas.pixels, Part::Whole);
            BitBlt(hdc, 0, 0, _barSize.cx, _barSize.cy, canvas.Dc(), 0, 0, SRCCOPY);
        }

        EndPaint(_hwnd, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wParam != kHideTimer)
            return DefWindowProcW(_hwnd, msg, wParam, lParam);
        Hide();
        return 0;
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
    case kSayAloud:
    {
        // Taken out first: what is said can let other messages in.
        std::vector<std::wstring> words;
        words.swap(_toSay);
        if (_speaker == nullptr)
            _speaker = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, OwnModule(), nullptr);
        for (const std::wstring &word : words)
            SpokenWord::Say(_speaker, word);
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

void CandidateWindow::SetAppearance(const BarLook::Look &look, bool compact, BarLook::Opacity opacity, bool highlightMargin)
{
    _look = look;
    _compact = compact;
    _highlightMargin = highlightMargin;
    _opacity = BarLook::Limited(opacity.background, opacity.words);
}
