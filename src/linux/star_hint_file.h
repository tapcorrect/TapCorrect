#pragma once

// What the hint to star the project (common/star_hint.h) keeps on Linux:
// ~/.local/share/tapcorrect/star_hint.txt with "since=<Unix seconds>" and,
// once the user answered, "answered=1".
namespace StarHintFile
{
    // Notes where the week starts, once: at the first login's setup for a
    // user from before this file, else now.
    void NoteStart(long long now);
    // The coffee's line in the menu.
    bool IsWeekOver(long long now);
    // The star's line in the menu.
    bool IsDue(long long now);
    // Clicked: the star's line never comes again.
    void SetAnswered();

    // Unix seconds.
    long long Now();
}
