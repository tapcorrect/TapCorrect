#include "char_classes.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace
{
    // Runs of code units with the same classes, by their first unit.
    struct Run
    {
        uint16_t first;
        uint8_t classes;
    };

    constexpr Run kRuns[] = {
#include "char_classes_table.inc"
    };

    // The first 256 units directly: nearly every character typed.
    constexpr std::array<uint8_t, 256> MakeLatin1()
    {
        std::array<uint8_t, 256> classes{};
        size_t run = 0;
        for (unsigned c = 0; c < 256; ++c)
        {
            while (run + 1 < std::size(kRuns) && kRuns[run + 1].first <= c)
                ++run;
            classes[c] = kRuns[run].classes;
        }
        return classes;
    }

    constexpr std::array<uint8_t, 256> kLatin1 = MakeLatin1();
}

uint8_t CharClasses::Of(wchar_t c)
{
    // wchar_t is 16 bits and unsigned on Windows, 32 bits and signed on
    // Linux: a negative value ends up above 0xFFFF here, and is nothing.
    const uint32_t unit = static_cast<uint32_t>(c);
    if (unit < kLatin1.size())
        return kLatin1[unit];
    if (unit > 0xFFFF)
        return 0;
    const Run *after = std::upper_bound(std::begin(kRuns), std::end(kRuns), unit,
        [](uint32_t value, const Run &run) { return value < run.first; });
    return (after - 1)->classes;
}
