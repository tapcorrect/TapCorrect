#pragma once

#include <algorithm>

// The hint to give the project a star on GitHub: a card on the settings
// window's General page and a line in the menu. Never a notification, not
// before a week of use, and never again once the user has clicked either
// answer. An update changes neither the start nor the answer. (The quiet
// line at the bottom of the settings window is always there.) The times are
// Unix seconds; the systems keep them (tray/star_hint_store.h,
// linux/star_hint_file.h).
namespace StarHint
{
    inline constexpr char kUrl[] = "https://github.com/tapcorrect/TapCorrect";
    inline constexpr long long kWaitSeconds = 7LL * 24 * 60 * 60;

    // since: when the week started, 0 if that isn't known (yet).
    inline bool IsDue(long long since, bool answered, long long now)
    {
        return !answered && since > 0 && now - since >= kWaitSeconds;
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
