// The bar's shared geometry (src/ui/bar_geometry): what every system that
// draws the bar itself relies on, checked with plain numbers.
#include "bar_checks.h"

#include "bar_alpha.h"
#include "bar_geometry.h"
#include "highlight_palette.h"
#include "bar_look.h"
#include "test_support.h"

#include <vector>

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

static void CheckBarLook()
{
    using namespace BarLook;
    const Bar::Color accent{ 0, 120, 212 };
    auto resolve = [&](Design design, bool systemDark = false)
    {
        Choice choice;
        choice.design = design;
        return Resolve(choice, systemDark, accent);
    };
    auto named = [](const DesignInfo &info, const wchar_t *what) { return std::wstring(L"look: ") + info.name + what; };

    Check(L"look: like the system, light", resolve(kAuto).palette == kLight);
    Check(L"look: like the system, dark", resolve(kAuto, true).palette == kDark);
    Check(L"look: light on a dark system", resolve(kLightDesign, true).palette == kLight);
    Check(L"look: dark on a light system", resolve(kDarkDesign).palette == kDark);
    Check(L"look: a design ignores the system", resolve(kSand, true).palette == resolve(kSand).palette);
    Check(L"look: a newer version's design is the classic one", ToDesign(kDesignCount) == kLightDesign && ToDesign(-1) == kLightDesign);
    Check(L"look: nobody who picked nothing sees another bar", resolve(Choice{}.design, true).palette ==
        Palette{ false, Bar::kBackground, Bar::kBorder, Bar::kText, Bar::kHover, Bar::kDivider });

    bool numbers[kDesignCount] = {};
    for (const DesignInfo &info : kDesigns)
    {
        numbers[info.design] = true;
        Check(named(info, L" keeps its number"), ToDesign(info.design) == info.design && InfoOf(info.design).id == info.id);
        for (bool dark : { false, true })
        {
            const Look look = resolve(info.design, dark);
            const Palette &p = look.palette;
            Check(named(info, L": the text is readable"), Contrast(p.background, p.text) >= kReadable);
            Check(named(info, L": readable while the mouse is on it"), Contrast(p.hover, p.text) >= kReadable);
            Check(named(info, L": the highlighted word is readable"), Contrast(look.active.fill, look.active.text) >= 4);
            Check(named(info, L": the highlight stands out"), Contrast(p.background, look.active.fill) >= 2);
            Check(named(info, L": nothing to complain about"), ProblemOf(look) == Problem::None);
            Check(named(info, L": it knows whether it is dark"), p.dark == (Luminance(p.background) < 0.18));
        }
    }
    for (bool found : numbers)
        Check(L"look: every number has its design", found);

    // Every highlight can be told from both bars.
    for (int preset = 0; preset < HighlightPalette::kCount; ++preset)
        for (bool strong : { false, true })
            for (const Palette &palette : { kLight, kDark })
                Check(std::wstring(L"look: not the bar's own color ") + HighlightPalette::kPresets[preset].name,
                    HighlightPalette::Resolve(preset, strong, accent).fill != palette.background);

    // Changing one color.
    Choice choice;
    choice.design = kAuto;
    const Bar::Color green{ 1, 160, 60 };
    Choice picked = WithColor(choice, Resolve(choice, true, accent), Part::Highlight, green);
    Check(L"look: a new highlight still follows the system", picked.design == kAuto &&
        Resolve(picked, true, accent).palette == kDark && Resolve(picked, true, accent).active.fill == green);
    picked = WithColor(picked, Resolve(picked, true, accent), Part::Highlight, std::nullopt);
    Check(L"look: back to the accent", picked.design == kAuto && picked.highlight == HighlightPalette::kAccent && picked.strong);
    picked = WithColor(choice, Resolve(choice, true, accent), Part::Background, green);
    Check(L"look: a new background makes it the own design", picked.design == kOwn && picked.ownBackground == green &&
        picked.ownText == kDark.text && !picked.ownHighlight);
    Check(L"look: the own design follows the accent too", Resolve(picked, false, Bar::Color{ 200, 0, 0 }).active.fill == Bar::Color{ 200, 0, 0 });
    Choice framed = WithColor(choice, Resolve(choice, true, accent), Part::Frame, green);
    const Look withFrame = Resolve(framed, true, accent);
    Check(L"look: an own frame is the border's and the lines' color", framed.design == kOwn && framed.ownFrame == green &&
        withFrame.palette.border == green && withFrame.palette.divider == green && withFrame.palette.background == kDark.background &&
        !framed.ownHighlight && ColorOf(withFrame, Part::Frame) == green);
    framed = WithColor(framed, withFrame, Part::Background, Bar::Color{ 255, 255, 255 });
    Check(L"look: it stays with another background", framed.ownFrame == green);
    framed = WithColor(framed, Resolve(framed, true, accent), Part::Frame, std::nullopt);
    Check(L"look: no own frame is made from the other two again", !framed.ownFrame &&
        Resolve(framed, true, accent).palette == PaletteFrom(framed.ownBackground, framed.ownText));
    Choice berry;
    berry.design = kBerry;
    picked = WithColor(berry, Resolve(berry, false, accent), Part::Highlight, green);
    Check(L"look: a ready-made one changed is the own one", picked.design == kOwn && picked.ownHighlight == green &&
        picked.ownBackground == InfoOf(kBerry).colors.background && picked.ownText == InfoOf(kBerry).colors.text);
    Choice other = picked;
    other.design = kSand;
    other.design = kOwn;
    Check(L"look: the own colors survive another design", other == picked);

    picked.ownText = picked.ownBackground;
    Check(L"look: unreadable text is noticed", ProblemOf(Resolve(picked, false, accent)) == Problem::Text);
    for (int gray = 0; gray < 256; ++gray)
    {
        const unsigned char g = static_cast<unsigned char>(gray);
        if (Contrast({ g, g, g }, ReadableOn({ g, g, g })) < 4.1)
            Check(L"look: readable on every gray", false);
    }
    picked.ownText = ReadableOn(picked.ownBackground);
    picked.ownHighlight = picked.ownBackground;
    Check(L"look: an invisible highlight is noticed", ProblemOf(Resolve(picked, false, accent)) == Problem::Highlight);

    Check(L"look: a color as a number", ToHex({ 0, 120, 212 }) == "#0078d4" && FromHex(" 0078D4 ") == Bar::Color{ 0, 120, 212 });
    Check(L"look: no color", !FromHex("#0078d") && !FromHex("#0078dg") && !FromHex("") && !FromHex("##0078d4"));
    bool same = true;
    for (int r = 0; r < 256; r += 15)
        for (int g = 0; g < 256; g += 15)
            for (int b = 0; b < 256; b += 15)
            {
                const Bar::Color color{ static_cast<unsigned char>(r), static_cast<unsigned char>(g), static_cast<unsigned char>(b) };
                same = same && FromHsv(ToHsv(color)) == color && FromNumber(ToNumber(color)) == color && FromHex(ToHex(color)) == color;
            }
    Check(L"look: colors come back from the picker unchanged", same);
}

// 20 x 12, one white pixel drawn on it.
static void CheckSeeThrough()
{
    constexpr int kWidth = 20, kHeight = 12, kWord = 6 * kWidth + 10, kFree = 6 * kWidth + 5;
    auto compose = [&](int background, int words = 100)
    {
        std::vector<uint32_t> bare(kWidth * kHeight, 0x64C828), black(bare.size(), 0), white(bare.size(), 0xFFFFFF);
        black[kWord] = 0xFFFFFF;
        std::vector<uint32_t> result(bare.size());
        BarAlpha::Compose(bare.data(), black.data(), white.data(), result.data(), kWidth, kHeight, background, words, 4, 0xF0F0F0);
        return result;
    };
    Check(L"bar opacity: half the words on the solid background", compose(100, 50)[kWord] == 0xFFB2E494);
    Check(L"bar opacity: half the words, no background", compose(0, 50)[kWord] == 0x80808080);
    Check(L"bar opacity: half of both", compose(50, 50)[kWord] == 0xBF99B28A);
    Check(L"bar opacity: the words' share leaves the background alone", compose(50, 20)[kFree] == compose(50)[kFree]);
    Check(L"bar opacity: limits", BarLook::Limited(-5, 0) == BarLook::Opacity{ 0, BarLook::kLeastWords }
        && BarLook::Limited(300, 300) == BarLook::Opacity{} && !BarLook::Opacity{}.SeeThrough()
        && BarLook::Opacity{ 100, 90 }.SeeThrough() && BarLook::Opacity{ 90, 100 }.SeeThrough());
    Check(L"bar opacity: words stay solid", compose(0)[kWord] == 0xFFFFFFFF && compose(50)[kWord] == 0xFFFFFFFF);
    Check(L"bar opacity: at 0 the background is gone but still takes clicks", compose(0)[kFree] == 0x01000000);
    Check(L"bar opacity: half", compose(50)[kFree] == 0x80326414);
    Check(L"bar opacity: at 100 the plain color", compose(100)[kFree] == 0xFF64C828);
    Check(L"bar opacity: nothing outside the round corner", compose(100)[0] == 0 && compose(0)[0] == 0);
    Check(L"bar opacity: the straight edges are whole", compose(100)[6 * kWidth] == 0xFF64C828 && compose(100)[10] == 0xFF64C828);
}

void RunBarChecks()
{
    CheckHighlightPalette();
    CheckBarLook();
    CheckSeeThrough();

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
    Check(L"bar: the lines stand between the segments", layout.dividers[0] == 88 && layout.dividers[1] == 140);
    Bar::Layout mirrored = Bar::LayOut({ Bar::Size{ 60, 15 }, Bar::Size{ 10, 15 }, Bar::Size{ 80, 15 } }, 96, true);
    Check(L"bar: mirrored, the first segment is on the right", mirrored.segments[2].left == 0 && mirrored.segments[2].right == 108 &&
        mirrored.segments[1].left == 108 && mirrored.segments[0].left == 160 && mirrored.segments[0].right == 248 &&
        mirrored.dividers[0] == 108 && mirrored.dividers[1] == 160 && mirrored.size.width == 248);
    Check(L"bar: mirrored, a click still gives the segment", Bar::HitTest(mirrored, 200, 10) == 0 && Bar::HitTest(mirrored, 5, 10) == 2);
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

    // A slot without a word keeps its place.
    Bar::Layout noThird = Bar::LayOut({ Bar::Size{ 60, 15 }, Bar::Size{ 10, 15 }, Bar::Size{} }, 96);
    Check(L"bar: an empty third segment stays, as wide as the shortest", noThird.segments[2].right - noThird.segments[2].left == 52);
    Check(L"bar: the others stay where they are", noThird.segments[0].right == 88 && noThird.segments[1].right == 140);

    const Bar::Mark marked = Bar::Highlight(layout, 1, 96);
    Check(L"bar: the highlight fills its segment inside the border and the lines",
        marked.rect.left == 89 && marked.rect.right == 140 && marked.rect.top == 1 && marked.rect.bottom == 34 && marked.radius == 0);
    const Bar::Rect outer = Bar::Highlight(layout, 2, 96).rect;
    Check(L"bar: the last segment's ends inside the border", outer.left == 141 && outer.right == 247);
    const Bar::Rect mirroredOuter = Bar::Highlight(mirrored, 0, 96).rect;
    Check(L"bar: mirrored, the first segment's too", mirroredOuter.left == 161 && mirroredOuter.right == 247 &&
        Bar::Highlight(mirrored, 1, 96).rect.right == 160);
    const Bar::Mark apart = Bar::Highlight(layout, 1, 96, true);
    Check(L"bar: with a margin the highlight keeps off its segment's edges", apart.rect.left == 88 + 4 &&
        apart.rect.right == 140 - 4 && apart.rect.top == 4 && apart.rect.bottom == 35 - 4 && apart.radius == 6);

    // Compact: the same three, smaller.
    Bar::Layout compact = Bar::LayOut({ Bar::Size{ 60, 13 }, Bar::Size{ 10, 13 }, Bar::Size{ 80, 13 } }, 96, false, true);
    Check(L"bar: compact is less padding", compact.segments[0].right == 80 && compact.size.height == 25 && compact.size.width == 80 + 40 + 100);
    Check(L"bar: compact has smaller letters", Bar::FontPixels(96, true) == 13 && Bar::FontPixels(192, true) == 27);
    Check(L"bar: compact is nearer to the caret", Bar::Place(Bar::Rect{ 500, 400, 502, 420 }, size, work, 96, true).y == 400 - 35 - 8);
}
