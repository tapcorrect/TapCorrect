#pragma once

#include "bar_look.h"

#include <windows.h>
#include <array>
#include <cstdint>
#include <string>
#include <functional>
#include <vector>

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
    // a passive completion suggestion (click-only, no highlight). mirrored:
    // the first one on the right, for words written from right to left.
    void SetCandidates(std::wstring left, std::wstring middle, std::wstring right, bool middleActive,
        bool mirrored = false);

    // The colors, the compact size, and how much of the background and of the
    // words is seen. Takes effect on the next ShowAt.
    void SetAppearance(const BarLook::Look &look, bool compact, BarLook::Opacity opacity, bool highlightMargin);

    // The bar as it would be drawn, without a window: 0x..RRGGBB, with alpha
    // (premultiplied) when it is see-through.
    std::vector<uint32_t> Picture(UINT dpi, SIZE &size);

    // Shows (creating the window on first use) the candidate bar anchored
    // to caretRect, which must be in screen coordinates.
    void ShowAt(const RECT &caretRect);
    void Hide();
    // Hides it a moment from now unless ShowAt comes first: for a letter
    // whose place the app can't say yet, so the bar doesn't blink with it.
    void HideSoon();
    bool IsVisible() const { return _hwnd != nullptr && IsWindowVisible(_hwnd); }
    // Hides it from any thread, without waiting for the one that owns the
    // window - for the host window's thread, which isn't always that one.
    void HideFromAnyThread();
    bool IsThisWindow(HWND hwnd) const { return hwnd == _hwnd; }

    // Tells a running screen reader that `before` became `after` in the text
    // (spoken_word.h), a moment later, outside the edit this is called in.
    void SayAloud(const std::wstring &before, const std::wstring &after);

    // Fires when the user clicks a candidate (index 0-2).
    using ClickHandler = std::function<void(int index)>;
    void SetClickHandler(ClickHandler handler);

    // Public only so the free function that registers the window class can
    // pass it as a WNDPROC; not part of the intended external interface.
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

private:
    void EnsureWindow();
    void UpdateFont(UINT dpi);
    void Layout(UINT dpi);
    int HitTest(POINT clientPt) const;
    // A read-only query for the typing tests: wParam = segment index, the
    // result its left and right client x packed (LOWORD/HIWORD), 0 if none.
    static constexpr UINT kSegmentQuery = WM_APP + 0x51;
    static constexpr UINT kSayAloud = WM_APP + 0x52;
    enum class Part { Whole, Bare, Words };
    // Bare: without words and highlight. Words: only those, on what is there.
    // pixels: hdc's bitmap, _barSize large.
    void Paint(HDC hdc, uint32_t *pixels, Part part);
    bool IsSeeThrough() const { return _opacity.SeeThrough(); }
    void PresentSeeThrough();
    void DrawSeeThrough(HDC hdc, uint32_t *pixels);
    void Redraw();
    void SetHoveredIndex(int index);

    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    HWND _hwnd;
    HFONT _font;
    UINT _fontDpi;
    bool _fontCompact = false;

    std::array<std::wstring, 3> _candidates;
    bool _middleActive;
    bool _mirrored = false;
    Bar::Layout _layout;
    BarLook::Look _look{ BarLook::kLight, BarLook::ActiveFrom(Bar::kActive) };
    bool _compact = false;
    bool _highlightMargin = false;
    BarLook::Opacity _opacity;
    std::array<RECT, 3> _segmentRects; // client-relative, valid after Layout()
    SIZE _barSize;

    int _hoveredIndex;
    bool _trackingMouseLeave;
    ClickHandler _clickHandler;
    std::vector<std::wstring> _toSay;
    // Never shown: from a window on the screen a screen reader gets every
    // notification twice.
    HWND _speaker = nullptr;
};
