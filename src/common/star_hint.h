#pragma once

#include <algorithm>

// The two ways to help the project: a coffee and a star on GitHub. Two
// buttons at the bottom of the settings window's sidebar are always there;
// the first two lines of the menu come after a week of use. The star's line
// goes once the user has clicked it (menu or button), the coffee's stays.
// Never a notification. An update changes neither the start of the week nor
// the answer. The times are Unix seconds; the systems keep them
// (tray/star_hint_store.h, linux/star_hint_file.h).
namespace StarHint
{
    inline constexpr char kUrl[] = "https://github.com/tapcorrect/TapCorrect";
    inline constexpr long long kWaitSeconds = 7LL * 24 * 60 * 60;

    // The page's part about the coffee, in the language of the app's texts.
    inline constexpr const char *CoffeeUrl(bool german)
    {
        return german ? "https://tapcorrect.com/#kaffee" : "https://tapcorrect.com/en/#coffee";
    }

    // since: when the week started, 0 if that isn't known (yet).
    inline bool IsWeekOver(long long since, long long now)
    {
        return since > 0 && now - since >= kWaitSeconds;
    }

    inline bool IsDue(long long since, bool answered, long long now)
    {
        return !answered && IsWeekOver(since, now);
    }

    // Where the week starts for a user it wasn't noted for yet: now for a
    // new one, else the install, or a week ago if that isn't known (0).
    inline long long Start(bool usedBefore, long long installedAt, long long now)
    {
        if (!usedBefore)
            return now;
        return installedAt > 0 ? (std::min)(installedAt, now) : now - kWaitSeconds;
    }
}
