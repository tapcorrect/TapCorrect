#include "bar_geometry.h"

#include <algorithm>

namespace Bar
{
    int Scale(int valueAt96Dpi, int dpi)
    {
        // MulDiv: the exact product, rounded half away from zero.
        long long product = static_cast<long long>(valueAt96Dpi) * dpi;
        long long rounded = product >= 0 ? (product + 48) / 96 : (product - 48) / 96;
        return static_cast<int>(rounded);
    }

    int FontPixels(int dpi)
    {
        long long product = static_cast<long long>(kPointSize) * dpi;
        return static_cast<int>((product + 36) / 72);
    }

    Layout LayOut(const std::array<Size, 3> &textSizes, int dpi)
    {
        int paddingX = Scale(kPaddingX, dpi);
        int paddingY = Scale(kPaddingY, dpi);
        int minSegmentWidth = Scale(kMinSegmentWidth, dpi);

        Layout layout;
        int x = 0;
        int height = 0;
        for (size_t i = 0; i < textSizes.size(); ++i)
        {
            int width = (std::max)(textSizes[i].width + paddingX * 2, minSegmentWidth);
            height = (std::max)(height, textSizes[i].height + paddingY * 2);
            layout.segments[i] = Rect{ x, 0, x + width, 0 };
            x += width;
        }
        for (Rect &segment : layout.segments)
            segment.bottom = height;
        layout.size = { x, height };
        return layout;
    }

    PillMetrics MetricsFor(bool compact)
    {
        if (compact)
            return { 4, 4, 2, 10, 4, 42, 8, 5 };
        return { 5, 4, 3, 13, 6, 50, 10, 6 };
    }

    PillLayout LayOutPills(const std::array<Size, 3> &textSizes, int visibleCount, int dpi, bool compact)
    {
        int count = (std::max)(1, (std::min)(3, visibleCount));
        PillMetrics m = MetricsFor(compact);
        int outerPadX = Scale(m.outerPadX, dpi);
        int outerPadY = Scale(m.outerPadY, dpi);
        int segGap = Scale(m.segmentGap, dpi);
        int padX = Scale(m.padX, dpi);
        int padY = Scale(m.padY, dpi);
        int minSegWidth = Scale(m.minSegmentWidth, dpi);

        std::array<int, 3> widths{};
        int textHeight = 0;
        for (int i = 0; i < count; ++i)
        {
            widths[i] = (std::max)(textSizes[i].width + padX * 2, minSegWidth);
            textHeight = (std::max)(textHeight, textSizes[i].height);
        }

        int pillHeight = textHeight + padY * 2;
        int totalHeight = pillHeight + outerPadY * 2;

        PillLayout layout;
        int x = outerPadX;
        for (int i = 0; i < 3; ++i)
        {
            if (i >= count)
            {
                layout.pills[i] = { x, outerPadY, x, outerPadY + pillHeight };
                layout.segments[i] = { x, 0, x, totalHeight };
                continue;
            }
            layout.pills[i] = { x, outerPadY, x + widths[i], outerPadY + pillHeight };
            int hitLeft = (i == 0) ? 0 : (x - segGap / 2);
            int hitRight = (i == count - 1) ? (x + widths[i] + outerPadX) : (x + widths[i] + (segGap - segGap / 2));
            layout.segments[i] = { hitLeft, 0, hitRight, totalHeight };
            x += widths[i];
            if (i + 1 < count)
                x += segGap;
        }
        layout.size = { x + outerPadX, totalHeight };
        return layout;
    }

    Point Place(const Rect &caret, Size bar, const Rect &workArea, int dpi)
    {
        return Place(caret, bar, workArea, dpi, false);
    }

    Point Place(const Rect &caret, Size bar, const Rect &workArea, int dpi, bool compact)
    {
        int margin = Scale(MetricsFor(compact).margin, dpi);
        int caretCenterX = (caret.left + caret.right) / 2;
        int x = caretCenterX - bar.width / 2;
        int y = caret.top - bar.height - margin;
        if (y < workArea.top)
            y = caret.bottom + margin;
        x = (std::min)(x, workArea.right - bar.width);
        x = (std::max)(x, workArea.left);
        return { x, y };
    }

    int HitTest(const Layout &layout, int x, int y)
    {
        // Half-open, as Windows' PtInRect.
        for (size_t i = 0; i < layout.segments.size(); ++i)
        {
            const Rect &segment = layout.segments[i];
            if (x >= segment.left && x < segment.right && y >= segment.top && y < segment.bottom)
                return static_cast<int>(i);
        }
        return -1;
    }
}
