// What the suggestion bar looks like: the ready-made designs, the user's
// own colors, and the color of the word Space takes. The same on
// every system that draws the bar, in the settings and in the installer's
// preview. The system tells whether it is dark and what its accent color
// is. Plain C++, nothing from any system.
#pragma once

#include "bar_geometry.h"
#include "highlight_palette.h"

#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace BarLook
{
    constexpr Bar::Color Mix(Bar::Color from, Bar::Color to, int percent)
    {
        auto channel = [percent](int a, int b) { return static_cast<unsigned char>(a + (b - a) * percent / 100); };
        return { channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b) };
    }

    // How bright a color looks (0 to 1) and how well one is read on the
    // other (1 to 21), as WCAG defines both. 4.5 is its limit for text.
    inline double Luminance(Bar::Color color)
    {
        auto channel = [](unsigned char value)
        {
            double c = value / 255.0;
            return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(color.r) + 0.7152 * channel(color.g) + 0.0722 * channel(color.b);
    }
    inline double Contrast(Bar::Color a, Bar::Color b)
    {
        double x = Luminance(a), y = Luminance(b);
        return ((x > y ? x : y) + 0.05) / ((x > y ? y : x) + 0.05);
    }
    constexpr double kReadable = 4.5;
    // Below this the highlighted word doesn't stand out from the bar.
    constexpr double kVisible = 1.25;

    // White or nearly black, whichever is read better there.
    inline Bar::Color ReadableOn(Bar::Color background)
    {
        return Contrast(background, HighlightPalette::kWhite) >= Contrast(background, Bar::kText)
            ? HighlightPalette::kWhite : Bar::kText;
    }

    // Everything the bar is drawn with, except the highlighted word.
    struct Palette
    {
        bool dark = false;
        Bar::Color background;
        Bar::Color border;
        Bar::Color text;
        Bar::Color hover;
        Bar::Color divider;

        bool operator==(const Palette &) const = default;
    };

    inline constexpr Palette kLight{ false, Bar::kBackground, Bar::kBorder, Bar::kText, Bar::kHover, Bar::kDivider };
    inline constexpr Palette kDark{ true, { 36, 36, 40 }, { 70, 70, 77 }, { 240, 240, 243 }, { 52, 62, 84 }, { 64, 64, 71 } };

    // The rest of a palette from a background and a text color. A frame
    // color is the border's and the lines'; without one both follow the two.
    inline Palette PaletteFrom(Bar::Color background, Bar::Color text, std::optional<Bar::Color> frame = std::nullopt)
    {
        return { Luminance(background) < 0.18, background, frame.value_or(Mix(background, text, 16)), text,
            Mix(background, text, 12), frame.value_or(Mix(background, text, 15)) };
    }

    // The designs, by the number the setting stores: never renumbered. The
    // first three take the user's highlight color, the last one is the
    // user's own.
    enum Design : int
    {
        kLightDesign = 0,
        kAuto = 1, // light or dark as the system is
        kDarkDesign = 2,
        kMidnight = 3,
        kForest = 4,
        kBerry = 5,
        kSand = 6,
        kLavender = 7,
        kContrast = 8,
        kOwn = 9,
    };
    constexpr int kDesignCount = 10;

    struct Colors
    {
        Bar::Color background;
        Bar::Color text;
        Bar::Color highlight;

        bool operator==(const Colors &) const = default;
    };

    struct DesignInfo
    {
        Design design;
        const char *id; // in the Linux settings file
        const wchar_t *name;
        const wchar_t *germanName;
        Colors colors; // of the ready-made ones only
    };

    // In the order the settings show them.
    inline constexpr DesignInfo kDesigns[kDesignCount] = {
        { kLightDesign, "light", L"Classic", L"Klassisch", {} },
        { kAuto, "auto", L"Like the system", L"Wie das System", {} },
        { kDarkDesign, "dark", L"Dark", L"Dunkel", {} },
        { kMidnight, "midnight", L"Midnight", L"Mitternacht", { { 20, 27, 45 }, { 223, 231, 250 }, { 91, 140, 255 } } },
        { kForest, "forest", L"Forest", L"Wald", { { 23, 37, 29 }, { 224, 240, 229 }, { 63, 174, 107 } } },
        { kBerry, "berry", L"Berry", L"Beere", { { 42, 22, 38 }, { 247, 227, 240 }, { 201, 70, 143 } } },
        { kSand, "sand", L"Sand", L"Sand", { { 241, 231, 214 }, { 58, 45, 28 }, { 168, 90, 21 } } },
        { kLavender, "lavender", L"Lavender", L"Lavendel", { { 230, 225, 245 }, { 42, 33, 69 }, { 111, 79, 208 } } },
        { kContrast, "contrast", L"Contrast", L"Kontrast", { { 0, 0, 0 }, { 255, 255, 255 }, { 255, 212, 0 } } },
        { kOwn, "own", L"My own", L"Eigene", {} },
    };

    // One the setting doesn't know (a newer version's) is the classic one.
    constexpr Design ToDesign(long value)
    {
        return value > 0 && value < kDesignCount ? static_cast<Design>(value) : kLightDesign;
    }
    constexpr const DesignInfo &InfoOf(Design design)
    {
        for (const DesignInfo &info : kDesigns)
            if (info.design == design)
                return info;
        return kDesigns[0];
    }
    // Whether the design leaves the highlight to the user's setting.
    constexpr bool TakesHighlight(Design design)
    {
        return design == kAuto || design == kLightDesign || design == kDarkDesign;
    }

    // What the user picked. The own colors stay while another design is on.
    struct Choice
    {
        Design design = kLightDesign;
        // For the designs that take one: a preset, or kOwnColor.
        int highlight = HighlightPalette::kDefault;
        bool strong = HighlightPalette::kDefaultStrong;
        Bar::Color highlightColor{ 0, 120, 212 };
        // The own design. No highlight: the system's accent color.
        Bar::Color ownBackground = kLight.background;
        Bar::Color ownText = kLight.text;
        std::optional<Bar::Color> ownHighlight;
        // None: made from the background and the text.
        std::optional<Bar::Color> ownFrame;

        bool operator==(const Choice &) const = default;
    };

    struct Look
    {
        Palette palette;
        HighlightPalette::Colors active; // the word Space takes
    };

    inline HighlightPalette::Colors ActiveFrom(Bar::Color fill) { return { fill, HighlightPalette::TextOn(fill) }; }

    inline Look Resolve(const Choice &choice, bool systemDark, std::optional<Bar::Color> accent)
    {
        if (choice.design == kOwn)
        {
            return { PaletteFrom(choice.ownBackground, choice.ownText, choice.ownFrame),
                ActiveFrom(choice.ownHighlight.value_or(accent.value_or(HighlightPalette::kPresets[HighlightPalette::kAccent].strong))) };
        }
        if (!TakesHighlight(choice.design))
        {
            const Colors &colors = InfoOf(choice.design).colors;
            return { PaletteFrom(colors.background, colors.text), ActiveFrom(colors.highlight) };
        }
        const bool dark = choice.design == kDarkDesign || (choice.design == kAuto && systemDark);
        return { dark ? kDark : kLight, choice.highlight == HighlightPalette::kOwnColor ? ActiveFrom(choice.highlightColor)
            : HighlightPalette::Resolve(choice.highlight, choice.strong, accent) };
    }

    // How much of the bar is seen, in percent. The highlight belongs to the
    // words. They never fade out completely: a bar nobody sees looks broken.
    constexpr int kLeastWords = 20;
    struct Opacity
    {
        int background = 100;
        int words = 100;

        bool operator==(const Opacity &) const = default;
        constexpr bool SeeThrough() const { return background < 100 || words < 100; }
    };
    constexpr Opacity Limited(long background, long words)
    {
        auto within = [](long value, int least) { return static_cast<int>(value < least ? least : value > 100 ? 100 : value); };
        return { within(background, 0), within(words, kLeastWords) };
    }

    // The colors the settings offer to change, in their order there.
    enum class Part { Background, Text, Highlight, Frame };
    constexpr int kPartCount = 4;
    inline Bar::Color ColorOf(const Look &look, Part part)
    {
        switch (part)
        {
        case Part::Background: return look.palette.background;
        case Part::Text: return look.palette.text;
        case Part::Highlight: return look.active.fill;
        default: return look.palette.border;
        }
    }

    // The choice with one color changed; "now" is how it looks so far. A new
    // highlight stays in a design that takes one, so that "like the system"
    // still follows the system. Anything else makes it the own design,
    // starting from the colors just seen. No color: the accent for the
    // highlight, one made from the others for the frame.
    inline Choice WithColor(Choice choice, const Look &now, Part part, std::optional<Bar::Color> color)
    {
        if (part == Part::Highlight && TakesHighlight(choice.design))
        {
            choice.strong = true;
            choice.highlight = color ? HighlightPalette::kOwnColor : HighlightPalette::kAccent;
            if (color)
                choice.highlightColor = *color;
            return choice;
        }
        if (choice.design != kOwn)
        {
            const bool followsAccent = TakesHighlight(choice.design) && choice.highlight == HighlightPalette::kAccent && choice.strong;
            choice.ownBackground = now.palette.background;
            choice.ownText = now.palette.text;
            choice.ownHighlight = followsAccent ? std::nullopt : std::optional(now.active.fill);
            choice.ownFrame = std::nullopt;
            choice.design = kOwn;
        }
        if (part == Part::Background && color)
            choice.ownBackground = *color;
        if (part == Part::Text && color)
            choice.ownText = *color;
        if (part == Part::Highlight)
            choice.ownHighlight = color;
        if (part == Part::Frame)
            choice.ownFrame = color;
        return choice;
    }

    // What is wrong with the picked colors, if anything.
    enum class Problem { None, Text, Highlight };
    inline Problem ProblemOf(const Look &look)
    {
        if (Contrast(look.palette.background, look.palette.text) < kReadable)
            return Problem::Text;
        return Contrast(look.palette.background, look.active.fill) < kVisible ? Problem::Highlight : Problem::None;
    }

    // "#0078d4", and back; the # may be missing.
    inline std::string ToHex(Bar::Color color)
    {
        constexpr char kDigits[] = "0123456789abcdef";
        std::string text = "#";
        for (unsigned char value : { color.r, color.g, color.b })
        {
            text += kDigits[value >> 4];
            text += kDigits[value & 15];
        }
        return text;
    }
    inline std::optional<Bar::Color> FromHex(std::string_view text)
    {
        while (!text.empty() && text.front() == ' ')
            text.remove_prefix(1);
        while (!text.empty() && text.back() == ' ')
            text.remove_suffix(1);
        if (!text.empty() && text.front() == '#')
            text.remove_prefix(1);
        if (text.size() != 6)
            return std::nullopt;
        int value = 0;
        for (char c : text)
        {
            int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0)
                return std::nullopt;
            value = value * 16 + digit;
        }
        return Bar::Color{ static_cast<unsigned char>(value >> 16), static_cast<unsigned char>(value >> 8),
            static_cast<unsigned char>(value) };
    }

    // As a number, 0xRRGGBB.
    constexpr long ToNumber(Bar::Color color) { return color.r << 16 | color.g << 8 | color.b; }
    constexpr Bar::Color FromNumber(long value)
    {
        return { static_cast<unsigned char>(value >> 16), static_cast<unsigned char>(value >> 8), static_cast<unsigned char>(value) };
    }

    // Hue (0 to 360), saturation and value (0 to 1): what a color picker's
    // field and strip stand for.
    struct Hsv
    {
        double hue = 0, saturation = 0, value = 0;
    };
    inline Hsv ToHsv(Bar::Color color)
    {
        double r = color.r / 255.0, g = color.g / 255.0, b = color.b / 255.0;
        double high = std::fmax(r, std::fmax(g, b)), range = high - std::fmin(r, std::fmin(g, b));
        Hsv result{ 0, high > 0 ? range / high : 0, high };
        if (range > 0)
        {
            result.hue = 60 * (high == r ? std::fmod((g - b) / range + 6, 6) : high == g ? (b - r) / range + 2 : (r - g) / range + 4);
        }
        return result;
    }
    inline Bar::Color FromHsv(const Hsv &hsv)
    {
        auto channel = [&](int n)
        {
            double k = std::fmod(n + hsv.hue / 60, 6);
            double part = std::fmax(0, std::fmin(1, std::fmin(k, 4 - k)));
            return static_cast<unsigned char>(std::lround(255 * (hsv.value - hsv.value * hsv.saturation * part)));
        };
        return { channel(5), channel(3), channel(1) };
    }
}
