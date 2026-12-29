#pragma once

#include <windows.h>
#include <array>
#include <cstdint>
#include <string>
#include <functional>

// The three-candidate bar, anchored to the caret rect reported
// by ITfContextView::GetTextExt - horizontally centered on it, above it if
// there's room, below otherwise. Candidate text is supplied by the caller
// (TextService) via SetCandidates; this class only owns layout/rendering/
// hit-testing, not what the candidates mean.
//
// Must never steal keyboard focus from the host application: the window is
// WS_EX_NOACTIVATE/WS_EX_TOOLWINDOW, and WM_MOUSEACTIVATE returns
// MA_NOACTIVATE even though it accepts mouse clicks.
class CandidateWindow
{
public:
    CandidateWindow();
    ~CandidateWindow();

    CandidateWindow(const CandidateWindow &) = delete;
    CandidateWindow &operator=(const CandidateWindow &) = delete;

    // Updates the three candidate strings. Takes effect on the next ShowAt.
    // middleActive marks the middle slot as a live autocorrect/capitalization
    // that Space will apply (highlighted, phone-keyboard style) rather than
    // a passive completion suggestion (click-only, no highlight).
    void SetCandidates(std::wstring left, std::wstring middle, std::wstring right, bool middleActive);

    // Fill and text color of the active middle slot - chosen in
    // the tray's "Highlight color" menu (default: white, dark text).
    void SetActiveColors(COLORREF fill, COLORREF text);

    // Visual theme (dark vs light), density (compact vs comfortable), and
    // window opacity (153..255; 255 = solid).
    void SetAppearance(bool darkMode, bool compact, BYTE opacity = 255);
    static bool SystemUsesDarkMode();

    // Shows (creating the window on first use) the candidate bar anchored
    // to caretRect, which must be in screen coordinates.
    void ShowAt(const RECT &caretRect);
    void Hide();
    bool IsVisible() const { return _hwnd != nullptr && IsWindowVisible(_hwnd); }
    // Hides it from any thread, without waiting for the one that owns the
    // window - for the host window's thread, which isn't always that one.
    void HideFromAnyThread();
    bool IsThisWindow(HWND hwnd) const { return hwnd == _hwnd; }

    // Fires when the user clicks a candidate (index 0-2).
    using ClickHandler = std::function<void(int index)>;
    void SetClickHandler(ClickHandler handler);

    // Public only so the free function that registers the window class can
    // pass it as a WNDPROC; not part of the intended external interface.
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
    void EnsureWindow();
    void ApplyDwmStyle();
    void UpdateFontForDpi(UINT dpi);
    void EnsureBackbuffer(HDC refDc, int width, int height);
    void ReleaseBackbuffer();
    void Layout(UINT dpi);
    int HitTest(POINT clientPt) const;
    // A read-only query for the typing tests: wParam = segment index, the
    // result its left and right client x packed (LOWORD/HIWORD), 0 if none.
    static constexpr UINT kSegmentQuery = WM_APP + 0x51;
    void Paint(HDC hdc, uint32_t *pixels, int width, int height);
    void SetHoveredIndex(int index);

    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    HWND _hwnd;
    HFONT _font;
    HFONT _boldFont;
    UINT _fontDpi;
    bool _fontCompact;

    HDC _memDc;
    HBITMAP _dib;
    HBITMAP _dibOldBitmap;
    uint32_t *_dibBits;
    int _dibWidth;
    int _dibHeight;

    std::array<std::wstring, 3> _candidates;
    bool _middleActive;
    bool _darkMode;
    bool _compact;
    BYTE _opacity;
    bool _dwmRounded;
    SIZE _rgnSize;
    UINT _rgnDpi;
    COLORREF _activeFill = RGB(255, 255, 255);
    COLORREF _activeText = RGB(28, 28, 30);
    std::array<RECT, 3> _segmentRects; // hit-test rects (client-relative)
    std::array<RECT, 3> _pillRects;    // inset pill rects for drawing
    SIZE _barSize;

    int _hoveredIndex;
    bool _trackingMouseLeave;
    ClickHandler _clickHandler;
};
