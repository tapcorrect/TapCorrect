// The see-through suggestion bar: its background, border and lines fade,
// the words and the highlighted segment stay solid.
//
// The bar is painted three times: whole, and only what stays solid on black
// and on white. Where those two differ, the background shows through,
// however the letters were smoothed. Plain C++, nothing from any system.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace BarAlpha
{
    // How much of a pixel lies in a rounded rectangle, 0 to 1.
    inline double Coverage(int x, int y, int width, int height, int radius)
    {
        const double px = x + 0.5, py = y + 0.5, r = radius;
        const double cx = std::clamp(px, r, (std::max)(r, width - r));
        const double cy = std::clamp(py, r, (std::max)(r, height - r));
        return std::clamp(r + 0.5 - std::hypot(px - cx, py - cy), 0.0, 1.0);
    }

    // All pictures 0x..RRGGBB; result is premultiplied 0xAARRGGBB and may be
    // one of them. percent: how much of the background is seen, 0 to 100.
    // No pixel inside is fully clear: Windows lets clicks through those.
    inline void Compose(const uint32_t *whole, const uint32_t *onBlack, const uint32_t *onWhite, uint32_t *result,
        int width, int height, int percent, int radius)
    {
        const double opacity = std::clamp(percent, 0, 100) / 100.0;
        auto channel = [](uint32_t pixel, int shift) { return static_cast<int>(pixel >> shift & 0xFF); };
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const size_t at = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                const uint32_t back = whole[at], black = onBlack[at], white = onWhite[at];
                int difference = 0;
                for (int shift : { 0, 8, 16 })
                    difference += std::clamp(channel(white, shift) - channel(black, shift), 0, 255);
                const double free = difference / 765.0;
                const double inside = Coverage(x, y, width, height, radius);
                uint32_t alpha = static_cast<uint32_t>(std::lround((1 - free + free * opacity) * inside * 255));
                if (inside >= 0.5 && alpha == 0)
                    alpha = 1;
                uint32_t pixel = alpha << 24;
                for (int shift : { 0, 8, 16 })
                {
                    const double value = (channel(black, shift) + channel(back, shift) * free * opacity) * inside;
                    pixel |= (std::min)(static_cast<uint32_t>(std::lround(value)), alpha) << shift; // premultiplied
                }
                result[at] = pixel;
            }
        }
    }
}
