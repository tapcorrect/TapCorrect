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

    int FontPixels(int dpi, bool compact)
    {
        long long product = static_cast<long long>(MetricsFor(compact).pointSize) * dpi;
        return static_cast<int>((product + 36) / 72);
    }

    Layout LayOut(const std::array<Size, 3> &textSizes, int dpi, bool mirrored, bool compact)
    {
        const Metrics metrics = MetricsFor(compact);
        int paddingX = Scale(metrics.paddingX, dpi);
        int paddingY = Scale(metrics.paddingY, dpi);
        int minSegmentWidth = Scale(metrics.minSegmentWidth, dpi);

        Layout layout;
        int x = 0;
        int height = 0;
        for (size_t place = 0; place < textSizes.size(); ++place)
        {
            size_t i = mirrored ? textSizes.size() - 1 - place : place;
            int width = (std::max)(textSizes[i].width + paddingX * 2, minSegmentWidth);
            height = (std::max)(height, textSizes[i].height + paddingY * 2);
            layout.segments[i] = Rect{ x, 0, x + width, 0 };
            x += width;
            if (place < layout.dividers.size())
                layout.dividers[place] = x;
        }
        for (Rect &segment : layout.segments)
            segment.bottom = height;
        layout.size = { x, height };
        return layout;
    }

    Mark Highlight(const Layout &layout, int index, int dpi, bool margin)
    {
        Rect rect = layout.segments[static_cast<size_t>(index)];
        if (!margin)
        {
            // Inside the border and the lines: a segment's first pixel is
            // the border or the line on its left.
            return { { rect.left + 1, rect.top + 1, rect.right < layout.size.width ? rect.right : rect.right - 1, rect.bottom - 1 }, 0 };
        }
        const int inset = Scale(kHighlightInset, dpi);
        return { { rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset }, Scale(kHighlightRadius, dpi) };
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
