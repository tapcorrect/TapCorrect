#include "candidate_window.h"

#include "bar_geometry.h"

#include <windowsx.h>
#include <shellscalingapi.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace
{
    constexpr wchar_t kWindowClassName[] = L"PredictiveInputCandidateWindow";

    // Windows 11 DWM attribute constants, loaded dynamically from dwmapi.dll
    // so Windows 10 falls back to a rounded region and border without extra imports.
    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
    constexpr DWORD kDwmwaWindowCornerPreference = 33;
    constexpr DWORD kDwmwaBorderColor = 34;
    constexpr DWORD kDwmwcpRound = 2;
    using DwmSetWindowAttributeFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);

    DwmSetWindowAttributeFn LoadDwmSetWindowAttribute()
    {
        static DwmSetWindowAttributeFn fn = []() -> DwmSetWindowAttributeFn
        {
            HMODULE mod = GetModuleHandleW(L"dwmapi.dll");
            if (mod == nullptr)
                mod = LoadLibraryW(L"dwmapi.dll");
            if (mod == nullptr)
                return nullptr;
            return reinterpret_cast<DwmSetWindowAttributeFn>(GetProcAddress(mod, "DwmSetWindowAttribute"));
        }();
        return fn;
    }

    const wchar_t *PreferredFontFace()
    {
        static const wchar_t *face = []() -> const wchar_t *
        {
            HDC dc = GetDC(nullptr);
            if (dc == nullptr)
                return L"Segoe UI";
            LOGFONTW query{};
            query.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(query.lfFaceName, L"Segoe UI Variable Text");
            bool found = false;
            EnumFontFamiliesExW(dc, &query,
                [](const LOGFONTW *, const TEXTMETRICW *, DWORD, LPARAM param) -> int
                {
                    *reinterpret_cast<bool *>(param) = true;
                    return 0;
                },
                reinterpret_cast<LPARAM>(&found), 0);
            ReleaseDC(nullptr, dc);
            return found ? L"Segoe UI Variable Text" : L"Segoe UI";
        }();
        return face;
    }

    bool IsHighContrast()
    {
        thread_local ULONGLONG lastCheck = 0;
        thread_local bool highContrast = false;
        ULONGLONG now = GetTickCount64();
        if (lastCheck != 0 && now - lastCheck < 2000)
            return highContrast;

        HIGHCONTRASTW hc{};
        hc.cbSize = sizeof(hc);
        highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) != FALSE &&
            (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
        lastCheck = now;
        return highContrast;
    }

    struct ThemePalette
    {
        COLORREF background;
        COLORREF border;
        COLORREF translucentBorder;
        COLORREF text;
        COLORREF typedText;
        COLORREF secondaryText;
        COLORREF hoverFill;
        COLORREF divider;
    };

    constexpr ThemePalette kDarkPalette{
        RGB(24, 24, 29),     // background
        RGB(58, 58, 68),     // 1px border when opaque
        RGB(76, 76, 92),     // slightly brighter edge when translucent
        RGB(244, 244, 249),  // primary text
        RGB(172, 172, 186),  // left typed word (readable even at 80% opacity)
        RGB(224, 224, 236),  // right suggestion
        RGB(46, 46, 58),     // hover pill
        RGB(56, 56, 68)      // vertical divider
    };

    constexpr ThemePalette kLightPalette{
        RGB(247, 247, 250),  // background
        RGB(214, 214, 222),  // 1px border when opaque
        RGB(194, 194, 206),  // border when translucent
        RGB(22, 22, 26),     // primary text
        RGB(100, 100, 112),  // left typed word
        RGB(44, 44, 52),     // right suggestion
        RGB(230, 232, 240),  // hover pill
        RGB(218, 218, 226)   // vertical divider
    };

    ThemePalette HighContrastPalette()
    {
        COLORREF bg = GetSysColor(COLOR_WINDOW);
        COLORREF fg = GetSysColor(COLOR_WINDOWTEXT);
        COLORREF frame = GetSysColor(COLOR_WINDOWFRAME);
        COLORREF muted = GetSysColor(COLOR_GRAYTEXT);
        return { bg, frame, frame, fg, muted, fg, GetSysColor(COLOR_HIGHLIGHT), frame };
    }

    int Scale(int valueAt96Dpi, UINT dpi)
    {
        return Bar::Scale(valueAt96Dpi, static_cast<int>(dpi));
    }

    uint32_t PackBgra(COLORREF color)
    {
        return 0xFF000000u |
            (static_cast<uint32_t>(GetRValue(color)) << 16) |
            (static_cast<uint32_t>(GetGValue(color)) << 8) |
            static_cast<uint32_t>(GetBValue(color));
    }

    COLORREF LiftColor(COLORREF color, int delta)
    {
        auto clampByte = [](int v) -> BYTE
        {
            return static_cast<BYTE>((std::max)(0, (std::min)(255, v)));
        };
        return RGB(
            clampByte(static_cast<int>(GetRValue(color)) + delta),
            clampByte(static_cast<int>(GetGValue(color)) + delta),
            clampByte(static_cast<int>(GetBValue(color)) + delta));
    }

    // Blends a single pixel in a top-down 32-bit BGRA DIB with alpha in [0, 1].
    inline void BlendPixel(uint32_t &dst, int sr, int sg, int sb, float alpha)
    {
        if (alpha <= 0.0f)
            return;
        if (alpha >= 0.999f)
        {
            dst = 0xFF000000u | (static_cast<uint32_t>(sr) << 16) |
                (static_cast<uint32_t>(sg) << 8) | static_cast<uint32_t>(sb);
            return;
        }
        int dr = static_cast<int>((dst >> 16) & 0xFFu);
        int dg = static_cast<int>((dst >> 8) & 0xFFu);
        int db = static_cast<int>(dst & 0xFFu);
        int r = static_cast<int>(dr + (sr - dr) * alpha + 0.5f);
        int g = static_cast<int>(dg + (sg - dg) * alpha + 0.5f);
        int b = static_cast<int>(db + (sb - db) * alpha + 0.5f);
        dst = 0xFF000000u | (static_cast<uint32_t>(r) << 16) |
            (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    }

    // Anti-aliased rounded rectangle into a top-down 32-bit BGRA DIB.
    // Interior pixels take a direct fill; only the four corner boxes compute
    // Euclidean distance.
    void FillRoundPill(uint32_t *pixels, int width, int height, const RECT &rect,
        float radius, COLORREF fillColor, bool innerRim, COLORREF rimColor, float rimAlpha)
    {
        int x0 = (std::max)(0, static_cast<int>(rect.left));
        int y0 = (std::max)(0, static_cast<int>(rect.top));
        int x1 = (std::min)(width, static_cast<int>(rect.right));
        int y1 = (std::min)(height, static_cast<int>(rect.bottom));
        if (x0 >= x1 || y0 >= y1)
            return;

        float w = static_cast<float>(rect.right - rect.left);
        float h = static_cast<float>(rect.bottom - rect.top);
        float r = (std::min)(radius, 0.5f * (std::min)(w, h));
        float cx = 0.5f * static_cast<float>(rect.left + rect.right);
        float cy = 0.5f * static_cast<float>(rect.top + rect.bottom);
        float hx = 0.5f * w - r;
        float hy = 0.5f * h - r;

        int fr = GetRValue(fillColor), fg = GetGValue(fillColor), fb = GetBValue(fillColor);
        int er = GetRValue(rimColor), eg = GetGValue(rimColor), eb = GetBValue(rimColor);
        uint32_t fillPacked = PackBgra(fillColor);

        for (int py = y0; py < y1; ++py)
        {
            float dy = std::fabs((static_cast<float>(py) + 0.5f) - cy) - hy;
            uint32_t *row = pixels + py * width;
            for (int px = x0; px < x1; ++px)
            {
                float dx = std::fabs((static_cast<float>(px) + 0.5f) - cx) - hx;
                if (dx <= 0.0f && dy <= 0.0f)
                {
                    row[px] = fillPacked;
                    continue;
                }

                float dist = (dx > 0.0f && dy > 0.0f)
                    ? (std::sqrt(dx * dx + dy * dy) - r)
                    : ((std::max)(dx, dy) - r);

                if (dist <= -1.4f)
                {
                    row[px] = fillPacked;
                    continue;
                }

                float cov = std::clamp(0.5f - dist, 0.0f, 1.0f);
                if (cov > 0.0f)
                {
                    BlendPixel(row[px], fr, fg, fb, cov);
                    if (innerRim && dist > -1.4f)
                    {
                        float rim = cov * std::clamp(1.0f - std::fabs(dist + 0.5f), 0.0f, 1.0f) * rimAlpha;
                        if (rim > 0.0f)
                            BlendPixel(row[px], er, eg, eb, rim);
                    }
                }
            }
        }
    }

    void DrawVerticalDivider(uint32_t *pixels, int width, int height, int x, int y0, int y1, COLORREF color)
    {
        if (x < 0 || x >= width)
            return;
        int top = (std::max)(0, y0);
        int bot = (std::min)(height, y1);
        uint32_t packed = PackBgra(color);
        for (int y = top; y < bot; ++y)
            pixels[y * width + x] = packed;
    }

    // The bar is per-monitor DPI aware whatever the app it runs in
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

bool CandidateWindow::SystemUsesDarkMode()
{
    thread_local ULONGLONG lastCheckTick = 0;
    thread_local bool cachedDark = false;
    ULONGLONG now = GetTickCount64();
    if (lastCheckTick != 0 && (now - lastCheckTick) < 2000)
        return cachedDark;

    DWORD appsUseLight = 1;
    DWORD size = sizeof(appsUseLight);
    if (RegGetValueW(HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &appsUseLight, &size) == ERROR_SUCCESS)
    {
        cachedDark = (appsUseLight == 0);
    }
    else
    {
        cachedDark = false;
    }
    lastCheckTick = now;
    return cachedDark;
}

CandidateWindow::CandidateWindow()
    : _hwnd(nullptr)
    , _font(nullptr)
    , _boldFont(nullptr)
    , _fontDpi(0)
    , _fontCompact(false)
    , _memDc(nullptr)
    , _dib(nullptr)
    , _dibOldBitmap(nullptr)
    , _dibBits(nullptr)
    , _dibWidth(0)
    , _dibHeight(0)
    , _candidates{L"hello", L"help", L"held"}
    , _middleActive(false)
    , _darkMode(SystemUsesDarkMode())
    , _compact(false)
    , _opacity(255)
    , _dwmRounded(false)
    , _rgnSize{}
    , _rgnDpi(0)
    , _segmentRects{}
    , _pillRects{}
    , _barSize{}
    , _hoveredIndex(-1)
    , _trackingMouseLeave(false)
{
}

CandidateWindow::~CandidateWindow()
{
    ReleaseBackbuffer();
    if (_font != nullptr)
        DeleteObject(_font);
    if (_boldFont != nullptr)
        DeleteObject(_boldFont);
    if (_hwnd != nullptr)
        DestroyWindow(_hwnd);
}

void CandidateWindow::ReleaseBackbuffer()
{
    if (_memDc != nullptr)
    {
        if (_dibOldBitmap != nullptr)
            SelectObject(_memDc, _dibOldBitmap);
        DeleteDC(_memDc);
        _memDc = nullptr;
        _dibOldBitmap = nullptr;
    }
    if (_dib != nullptr)
    {
        DeleteObject(_dib);
        _dib = nullptr;
    }
    _dibBits = nullptr;
    _dibWidth = 0;
    _dibHeight = 0;
}

void CandidateWindow::EnsureBackbuffer(HDC refDc, int width, int height)
{
    if (_memDc != nullptr && _dib != nullptr && _dibBits != nullptr &&
        _dibWidth == width && _dibHeight == height)
    {
        return;
    }

    ReleaseBackbuffer();

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    _memDc = CreateCompatibleDC(refDc);
    if (_memDc == nullptr)
        return;

    _dib = CreateDIBSection(_memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (_dib == nullptr || bits == nullptr)
    {
        ReleaseBackbuffer();
        return;
    }

    _dibOldBitmap = static_cast<HBITMAP>(SelectObject(_memDc, _dib));
    _dibBits = static_cast<uint32_t *>(bits);
    _dibWidth = width;
    _dibHeight = height;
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

void CandidateWindow::SetAppearance(bool darkMode, bool compact, BYTE opacity)
{
    BYTE clampedOpacity = opacity < 153 ? 153 : opacity;
    bool dwmChanged = (darkMode != _darkMode) || (clampedOpacity != _opacity);
    bool changed = dwmChanged || (compact != _compact);
    _darkMode = darkMode;
    _compact = compact;
    _opacity = clampedOpacity;
    if (changed && _hwnd != nullptr)
    {
        if (dwmChanged)
            ApplyDwmStyle();
        InvalidateRect(_hwnd, nullptr, FALSE);
    }
}

void CandidateWindow::ApplyDwmStyle()
{
    if (_hwnd == nullptr)
        return;

    const bool hc = IsHighContrast();
    const ThemePalette palette = hc ? HighContrastPalette() : (_darkMode ? kDarkPalette : kLightPalette);
    SetLayeredWindowAttributes(_hwnd, 0, hc ? 255 : _opacity, LWA_ALPHA);

    DwmSetWindowAttributeFn setAttr = LoadDwmSetWindowAttribute();
    if (setAttr == nullptr)
    {
        _dwmRounded = false;
        return;
    }

    BOOL dark = (!hc && _darkMode) ? TRUE : FALSE;
    setAttr(_hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

    DWORD cornerPref = kDwmwcpRound;
    _dwmRounded = SUCCEEDED(setAttr(_hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref)));

    COLORREF border = (!hc && _opacity < 245) ? palette.translucentBorder : palette.border;
    setAttr(_hwnd, kDwmwaBorderColor, &border, sizeof(border));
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
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        kWindowClassName, L"", WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);

    if (_hwnd != nullptr)
    {
        SetWindowLongPtrW(_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        ApplyDwmStyle();
    }
}

void CandidateWindow::UpdateFontForDpi(UINT dpi)
{
    if (_font != nullptr && _boldFont != nullptr && _fontDpi == dpi && _fontCompact == _compact)
        return;

    if (_font != nullptr)
        DeleteObject(_font);
    if (_boldFont != nullptr)
        DeleteObject(_boldFont);

    // 9.5pt in compact density, 10.5pt in comfortable density (in half-points).
    int halfPoints = _compact ? 19 : 21;
    int pixelHeight = MulDiv(halfPoints, static_cast<int>(dpi), 144);

    LOGFONTW lf{};
    lf.lfHeight = -pixelHeight;
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcscpy_s(lf.lfFaceName, PreferredFontFace());

    _font = CreateFontIndirectW(&lf);

    lf.lfWeight = FW_SEMIBOLD;
    _boldFont = CreateFontIndirectW(&lf);

    _fontDpi = dpi;
    _fontCompact = _compact;
}

void CandidateWindow::Layout(UINT dpi)
{
    UpdateFontForDpi(dpi);

    // Collapse the third slot when empty so two-option bars stay balanced.
    const int visibleCount = _candidates[2].empty() ? 2 : 3;

    HDC dc = GetDC(nullptr);
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, _font));
    std::array<Bar::Size, 3> textSizes{};
    for (int i = 0; i < visibleCount; ++i)
    {
        SelectObject(dc, (i == 1 && _middleActive) ? _boldFont : _font);
        SIZE measured{};
        GetTextExtentPoint32W(dc, _candidates[i].c_str(),
            static_cast<int>(_candidates[i].size()), &measured);
        textSizes[i] = { static_cast<int>(measured.cx), static_cast<int>(measured.cy) };
    }
    SelectObject(dc, oldFont);
    ReleaseDC(nullptr, dc);

    Bar::PillLayout layout = Bar::LayOutPills(textSizes, visibleCount, static_cast<int>(dpi), _compact);
    for (int i = 0; i < 3; ++i)
    {
        _segmentRects[i] = { layout.segments[i].left, layout.segments[i].top,
            layout.segments[i].right, layout.segments[i].bottom };
        _pillRects[i] = { layout.pills[i].left, layout.pills[i].top,
            layout.pills[i].right, layout.pills[i].bottom };
    }
    _barSize = { layout.size.width, layout.size.height };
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

    HMONITOR monitor = MonitorFromRect(&caretRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{ sizeof(MONITORINFO) };
    GetMonitorInfoW(monitor, &monitorInfo);
    const RECT &w = monitorInfo.rcWork;

    Bar::Point pos = Bar::Place(
        Bar::Rect{ caretRect.left, caretRect.top, caretRect.right, caretRect.bottom },
        Bar::Size{ _barSize.cx, _barSize.cy },
        Bar::Rect{ w.left, w.top, w.right, w.bottom },
        static_cast<int>(dpi),
        _compact);

    SetWindowPos(_hwnd, HWND_TOPMOST, pos.x, pos.y, _barSize.cx, _barSize.cy,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);

    if (!_dwmRounded && (_rgnSize.cx != _barSize.cx || _rgnSize.cy != _barSize.cy || _rgnDpi != dpi))
    {
        int cornerDiameter = 2 * Scale(8, dpi);
        HRGN rounded = CreateRoundRectRgn(0, 0, _barSize.cx + 1, _barSize.cy + 1, cornerDiameter, cornerDiameter);
        if (rounded != nullptr)
        {
            if (SetWindowRgn(_hwnd, rounded, TRUE) != 0)
            {
                _rgnSize = _barSize;
                _rgnDpi = dpi;
            }
            else
            {
                DeleteObject(rounded);
            }
        }
    }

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
        if (_segmentRects[i].right > _segmentRects[i].left && PtInRect(&_segmentRects[i], clientPt))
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

void CandidateWindow::Paint(HDC hdc, uint32_t *pixels, int width, int height)
{
    const bool hc = IsHighContrast();
    const ThemePalette palette = hc ? HighContrastPalette() : (_darkMode ? kDarkPalette : kLightPalette);
    const uint32_t bgPacked = PackBgra(palette.background);
    std::fill_n(pixels, static_cast<size_t>(width) * static_cast<size_t>(height), bgPacked);

    const float pillRadius = static_cast<float>(Scale(Bar::MetricsFor(_compact).pillRadius, _fontDpi));
    const int visibleCount = _candidates[2].empty() ? 2 : 3;

    // Draw centered vertical hairlines only between unhighlighted neighbors.
    const int divTop = height * 28 / 100;
    const int divBot = height - divTop;
    for (int i = 0; i + 1 < visibleCount; ++i)
    {
        bool leftHighlighted = (i == 1 && _middleActive) || (i == _hoveredIndex);
        bool rightHighlighted = (i + 1 == 1 && _middleActive) || (i + 1 == _hoveredIndex);
        if (!leftHighlighted && !rightHighlighted)
        {
            int divX = (_pillRects[i].right + _pillRects[i + 1].left) / 2;
            DrawVerticalDivider(pixels, width, height, divX, divTop, divBot, palette.divider);
        }
    }

    // Draw inset rounded pills for the active middle word and hovered slot.
    for (int i = 0; i < visibleCount; ++i)
    {
        if (i == 1 && _middleActive)
        {
            COLORREF fill = hc ? GetSysColor(COLOR_HIGHLIGHT) : _activeFill;
            if (!hc && _hoveredIndex == 1)
                fill = LiftColor(fill, _darkMode ? 14 : -10);
            FillRoundPill(pixels, width, height, _pillRects[i], pillRadius, fill,
                !hc, _darkMode ? RGB(255, 255, 255) : RGB(0, 0, 0), _darkMode ? 0.12f : 0.06f);
        }
        else if (i == _hoveredIndex)
        {
            FillRoundPill(pixels, width, height, _pillRects[i], pillRadius, palette.hoverFill,
                false, 0, 0.0f);
        }
    }

    SetBkMode(hdc, TRANSPARENT);
    HFONT oldFont = static_cast<HFONT>(SelectObject(hdc, _font));
    for (int i = 0; i < visibleCount; ++i)
    {
        bool isActive = (i == 1 && _middleActive);
        SelectObject(hdc, isActive ? _boldFont : _font);

        COLORREF textColor = palette.text;
        if (isActive)
            textColor = hc ? GetSysColor(COLOR_HIGHLIGHTTEXT) : _activeText;
        else if (hc && i == _hoveredIndex)
            textColor = GetSysColor(COLOR_HIGHLIGHTTEXT);
        else if (i == 0 && _hoveredIndex != 0)
            textColor = palette.typedText;
        else if (i == 2 && _hoveredIndex != 2)
            textColor = palette.secondaryText;

        SetTextColor(hdc, textColor);
        RECT textRect = _pillRects[i];
        DrawTextW(hdc, _candidates[i].c_str(), static_cast<int>(_candidates[i].size()),
            &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
    }
    SelectObject(hdc, oldFont);

    if (!_dwmRounded)
    {
        int cornerDiameter = 2 * Scale(8, _fontDpi);
        HPEN borderPen = CreatePen(PS_SOLID, 1, palette.border);
        HPEN oldPen = static_cast<HPEN>(SelectObject(hdc, borderPen));
        HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(hdc, GetStockObject(NULL_BRUSH)));
        RoundRect(hdc, 0, 0, width, height, cornerDiameter, cornerDiameter);
        SelectObject(hdc, oldBrush);
        SelectObject(hdc, oldPen);
        DeleteObject(borderPen);
    }
}

LRESULT CandidateWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(_hwnd, &ps);

        RECT client{};
        GetClientRect(_hwnd, &client);
        int width = client.right - client.left;
        int height = client.bottom - client.top;
        if (width > 0 && height > 0)
        {
            EnsureBackbuffer(hdc, width, height);
            if (_memDc != nullptr && _dibBits != nullptr)
            {
                GdiFlush();
                Paint(_memDc, _dibBits, width, height);
                BitBlt(hdc, 0, 0, width, height, _memDc, 0, 0, SRCCOPY);
            }
        }

        EndPaint(_hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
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
        size_t index = static_cast<size_t>(wParam);
        if (index >= _segmentRects.size() || _segmentRects[index].right <= _segmentRects[index].left)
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
