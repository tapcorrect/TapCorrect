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

    Layout LayOut(const std::array<Size, 3> &textSizes, int dpi, bool mirrored)
    {
        int paddingX = Scale(kPaddingX, dpi);
        int paddingY = Scale(kPaddingY, dpi);
        int minSegmentWidth = Scale(kMinSegmentWidth, dpi);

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

    Point Place(const Rect &caret, Size bar, const Rect &workArea, int dpi)
    {
        int margin = Scale(kMargin, dpi);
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
