// The bar's shared geometry (src/ui/bar_geometry): what every system that
// draws the bar itself relies on, checked with plain numbers.
#include "bar_checks.h"

#include "bar_geometry.h"
#include "test_support.h"

void RunBarChecks()
{
    // Scaling rounds as Windows' MulDiv: 14 at 144 DPI is 21, 10 at 120 is
    // 12.5 -> 13, the font 11pt at 96 DPI is 15 pixels.
    Check(L"bar: scale at 96 DPI unchanged", Bar::Scale(52, 96) == 52);
    Check(L"bar: scale at 144 DPI", Bar::Scale(14, 144) == 21);
    Check(L"bar: scale rounds half up", Bar::Scale(10, 120) == 13);
    Check(L"bar: font pixels at 96 DPI", Bar::FontPixels(96) == 15);
    Check(L"bar: font pixels at 192 DPI", Bar::FontPixels(192) == 29);

    // Text widths 60, 10 (shorter than the minimum) and 80, 15 high.
    Bar::Layout layout = Bar::LayOut({ Bar::Size{ 60, 15 }, Bar::Size{ 10, 15 }, Bar::Size{ 80, 15 } }, 96);
    Check(L"bar: a segment is its text plus padding", layout.segments[0].left == 0 && layout.segments[0].right == 88);
    Check(L"bar: a short segment has the minimum width", layout.segments[1].right - layout.segments[1].left == 52);
    Check(L"bar: segments side by side", layout.segments[2].left == 140 && layout.segments[2].right == 248);
    Check(L"bar: height is text plus padding", layout.size.height == 35 && layout.segments[2].bottom == 35);
    Check(L"bar: width is the sum", layout.size.width == 248);
    Check(L"bar: twice the DPI, twice the padding", Bar::LayOut({ Bar::Size{ 60, 30 }, Bar::Size{}, Bar::Size{} }, 192).segments[0].right == 116);

    Bar::Rect work{ 0, 0, 1000, 800 };
    Bar::Size size{ 248, 35 };
    Bar::Point above = Bar::Place(Bar::Rect{ 500, 400, 502, 420 }, size, work, 96);
    Check(L"bar: centered on the caret", above.x == 501 - 124);
    Check(L"bar: above the caret with the margin", above.y == 400 - 35 - 10);
    Bar::Point below = Bar::Place(Bar::Rect{ 500, 20, 502, 40 }, size, work, 96);
    Check(L"bar: below the caret when there is no room above", below.y == 40 + 10);
    Check(L"bar: kept inside on the left", Bar::Place(Bar::Rect{ 30, 400, 31, 420 }, size, work, 96).x == 0);
    Check(L"bar: kept inside on the right", Bar::Place(Bar::Rect{ 990, 400, 991, 420 }, size, work, 96).x == 1000 - 248);
    Check(L"bar: a work area that doesn't start at 0", Bar::Place(Bar::Rect{ 1930, 400, 1931, 420 }, size, Bar::Rect{ 1920, 0, 3840, 1080 }, 96).x == 1920);

    Check(L"bar: hit in the first segment", Bar::HitTest(layout, 0, 0) == 0);
    Check(L"bar: a segment's right edge belongs to the next", Bar::HitTest(layout, 88, 10) == 1);
    Check(L"bar: hit in the last segment", Bar::HitTest(layout, 247, 34) == 2);
    Check(L"bar: outside is no segment", Bar::HitTest(layout, 248, 10) == -1 && Bar::HitTest(layout, 10, 35) == -1);
}
