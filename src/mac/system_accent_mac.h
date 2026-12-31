// Whether the Mac is dark, and its accent color.
#pragma once

#import <Cocoa/Cocoa.h>

#include <optional>

#include "bar_geometry.h"

inline bool SystemIsDark()
{
    NSAppearanceName best = [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    return [best isEqualToString:NSAppearanceNameDarkAqua];
}

inline std::optional<Bar::Color> SystemAccent()
{
    NSColor *accent = [NSColor.controlAccentColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    if (accent == nil)
        return std::nullopt;
    auto channel = [](CGFloat value) { return static_cast<unsigned char>(value * 255 + 0.5); };
    return Bar::Color{ channel(accent.redComponent), channel(accent.greenComponent), channel(accent.blueComponent) };
}
