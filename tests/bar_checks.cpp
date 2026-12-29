// The bar's shared geometry (src/ui/bar_geometry): what every system that
// draws the bar itself relies on, checked with plain numbers.
#include "bar_checks.h"

#include "bar_geometry.h"
#include "highlight_palette.h"
#include "test_support.h"

static void CheckHighlightPalette()
{
    using namespace HighlightPalette;
    auto same = [](Bar::Color a, Bar::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
    const Bar::Color orange{ 233, 84, 32 };
    Colors strong = Resolve(kAccent, true, orange);
    Check(L"highlight: the accent, with white text", same(strong.fill, orange) && same(strong.text, kWhite));
    Colors soft = Resolve(kAccent, false, orange);
    Check(L"highlight: the soft accent is tinted, with dark text", same(soft.fill, { 249, 212, 199 }) && same(soft.text, Bar::kText));
    Check(L"highlight: dark text on a yellow accent", same(Resolve(kAccent, true, Bar::Color{ 255, 185, 0 }).text, Bar::kText));
    Check(L"highlight: white text on Windows' blue", same(TextOn({ 0, 120, 212 }), kWhite));
    Check(L"highlight: white text on a dark accent", same(TextOn({ 76, 74, 72 }), kWhite));
    Check(L"highlight: without an accent its own blue", same(Resolve(kAccent, true, std::nullopt).fill, kPresets[kAccent].strong));
    Check(L"highlight: a preset ignores the accent", same(Resolve(1, true, orange).fill, kPresets[1].strong));
    Check(L"highlight: white has no strong version", same(Resolve(0, true, orange).fill, kWhite) && same(Resolve(0, true, orange).text, Bar::kText));
    Check(L"highlight: an unknown one is white", same(Resolve(kCount, true, orange).fill, kWhite) && same(Resolve(-1, true, orange).fill, kWhite));
}

void RunBarChecks()
{
    CheckHighlightPalette();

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

    // Inset-pill layout: comfortable vs compact, collapsed empty third slot,
    // and contiguous hit-test segments across the gaps.
    const std::array<Bar::Size, 3> sample{ Bar::Size{ 60, 15 }, Bar::Size{ 10, 15 }, Bar::Size{ 80, 15 } };
    Bar::PillLayout comfy = Bar::LayOutPills(sample, 3, 96, false);
    Bar::PillLayout compact = Bar::LayOutPills(sample, 3, 96, true);
    Check(L"bar pills: compact is shorter than comfortable", compact.size.height < comfy.size.height);
    Check(L"bar pills: compact is narrower than comfortable", compact.size.width < comfy.size.width);
    Check(L"bar pills: hit segments cover full width without gaps",
        comfy.segments[0].left == 0 && comfy.segments[0].right == comfy.segments[1].left &&
        comfy.segments[1].right == comfy.segments[2].left && comfy.segments[2].right == comfy.size.width);
    Check(L"bar pills: pills sit inset from bar edges",
        comfy.pills[0].left > 0 && comfy.pills[0].top > 0 && comfy.pills[2].right < comfy.size.width);

    Bar::PillLayout twoSlot = Bar::LayOutPills(sample, 2, 96, true);
    Check(L"bar pills: collapsed third slot has zero width",
        twoSlot.segments[2].left == twoSlot.segments[2].right && twoSlot.pills[2].left == twoSlot.pills[2].right);
    Check(L"bar pills: two-slot bar ends at second segment", twoSlot.segments[1].right == twoSlot.size.width);

    Bar::Point compactAbove = Bar::Place(Bar::Rect{ 500, 400, 502, 420 }, compact.size, work, 96, true);
    Check(L"bar pills: compact margin above caret", compactAbove.y == 400 - compact.size.height - 8);
}
