// The see-through suggestion bar: its background, border and lines fade by
// one share, the words and the highlighted segment by another.
//
// The bar is painted three times: without words, and only the words with the
// highlight on black and on white. Where those two differ, the background
// shows between the letters, however they were smoothed. Plain C++, nothing from any system.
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
        if (radius <= 0)
            return 1;
        const double px = x + 0.5, py = y + 0.5, r = radius;
        const double cx = std::clamp(px, r, (std::max)(r, width - r));
        const double cy = std::clamp(py, r, (std::max)(r, height - r));
        return std::clamp(r + 0.5 - std::hypot(px - cx, py - cy), 0.0, 1.0);
    }

    // All pictures 0x..RRGGBB; result is premultiplied 0xAARRGGBB and may be
    // one of them. The shares seen are in percent, 0 to 100. text: the color
    // of the letters that stand on the background.
    // No pixel inside is fully clear: Windows lets clicks through those.
    inline void Compose(const uint32_t *bare, const uint32_t *onBlack, const uint32_t *onWhite, uint32_t *result,
        int width, int height, int backgroundPercent, int wordsPercent, int radius, uint32_t text)
    {
        const double background = std::clamp(backgroundPercent, 0, 100) / 100.0;
        const double words = std::clamp(wordsPercent, 0, 100) / 100.0;
        auto channel = [](uint32_t pixel, int shift) { return static_cast<int>(pixel >> shift & 0xFF); };
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const size_t at = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x);
                const uint32_t back = bare[at], black = onBlack[at], white = onWhite[at];
                int difference = 0, least = 255, most = 0;
                for (int shift : { 0, 8, 16 })
                {
                    const int one = std::clamp(channel(white, shift) - channel(black, shift), 0, 255);
                    difference += one;
                    least = (std::min)(least, one);
                    most = (std::max)(most, one);
                }
                // ClearType covers each color differently, one alpha can't:
                // such a pixel is a letter's edge, in the letter's color.
                const bool edge = most - least > 2;
                const double letters = 1 - difference / 765.0;
                // The words' part of the pixel, and the background's behind it.
                const double covered = letters * words;
                const double behind = (1 - covered) * background;
                const double inside = Coverage(x, y, width, height, radius);
                uint32_t alpha = static_cast<uint32_t>(std::lround((covered + behind) * inside * 255));
                if (inside >= 0.5 && alpha == 0)
                    alpha = 1;
                uint32_t pixel = alpha << 24;
                for (int shift : { 0, 8, 16 })
                {
                    const double letter = edge ? channel(text, shift) * letters : channel(black, shift);
                    const double value = (letter * words + channel(back, shift) * behind) * inside;
                    pixel |= (std::min)(static_cast<uint32_t>(std::lround(value)), alpha) << shift; // premultiplied
                }
                result[at] = pixel;
            }
        }
    }
}
