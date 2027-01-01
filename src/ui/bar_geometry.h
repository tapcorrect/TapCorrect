// The suggestion bar's look and geometry, the same on every system that
// draws the bar itself (the Windows text service, the X11 bar of the Linux
// engine): sizes and colors, how wide each segment is, where the bar
// stands next to the caret, which segment a point is in. Drawing stays
// with each system. Plain C++, nothing from any system.
//
// Sizes are given at 96 DPI and scaled with Scale(); points and rects are
// in the system's screen coordinates.
#pragma once

#include <array>

namespace Bar
{
    struct Color
    {
        unsigned char r, g, b;

        bool operator==(const Color &) const = default;
    };

    constexpr int kPointSize = 11;
    constexpr int kPaddingX = 14;
    constexpr int kPaddingY = 10;
    constexpr int kMinSegmentWidth = 52;
    // The gap between the bar and the caret.
    constexpr int kMargin = 10;
    constexpr int kCornerRadius = 10;
    // The highlight with a margin: this far from its segment's edges, its
    // own corners round.
    constexpr int kHighlightInset = 4;
    constexpr int kHighlightRadius = 6;

    // The sizes of the normal bar (the ones above) and of the compact one,
    // at 96 DPI.
    struct Metrics
    {
        int pointSize, paddingX, paddingY, minSegmentWidth, margin;
    };
    constexpr Metrics MetricsFor(bool compact)
    {
        return compact ? Metrics{ 10, 10, 6, 40, 8 } : Metrics{ kPointSize, kPaddingX, kPaddingY, kMinSegmentWidth, kMargin };
    }

    // Dark enough that the default highlight (plain white) stands out.
    constexpr Color kBackground{ 224, 224, 227 };
    constexpr Color kBorder{ 210, 210, 214 };
    constexpr Color kText{ 28, 28, 30 };
    constexpr Color kHover{ 222, 233, 255 };
    constexpr Color kDivider{ 205, 205, 209 };
    // The middle when Space takes it, unless the user picked another color.
    constexpr Color kActive{ 255, 255, 255 };

    // A size at 96 DPI at the given DPI, rounded as Windows' MulDiv does.
    int Scale(int valueAt96Dpi, int dpi);
    // The font's height in pixels at the given DPI.
    int FontPixels(int dpi, bool compact = false);

    struct Size
    {
        int width = 0;
        int height = 0;
    };
    struct Rect
    {
        int left = 0, top = 0, right = 0, bottom = 0;
    };
    struct Point
    {
        int x = 0;
        int y = 0;
    };

    // The three segments side by side, from the measured size of each
    // (mirrored: the first on the right, for words written that way)
    // segment's text: padding around the text, a minimum width, all as
    // tall as the tallest. Rects relative to the bar's top left.
    struct Layout
    {
        std::array<Rect, 3> segments{};
        Size size;
        // Where the lines between the segments are.
        std::array<int, 2> dividers{};
    };
    Layout LayOut(const std::array<Size, 3> &textSizes, int dpi, bool mirrored = false, bool compact = false);

    // Where the color of a segment goes: the word Space takes, the one under
    // the mouse. It fills the segment, over the bar's border and the lines on
    // both sides, or keeps a margin. Drawn after border and lines, the word
    // Space takes last; the bar's own round corners cut it off.
    struct Mark
    {
        Rect rect;
        int radius = 0;
    };
    Mark Highlight(const Layout &layout, int index, int dpi, bool margin = false);

    // The bar's top left: centered above the caret, below it when there
    // is no room above, kept inside the work area left and right.
    Point Place(const Rect &caret, Size bar, const Rect &workArea, int dpi, bool compact = false);

    // The segment a point relative to the bar is in, -1 for none.
    int HitTest(const Layout &layout, int x, int y);
}
