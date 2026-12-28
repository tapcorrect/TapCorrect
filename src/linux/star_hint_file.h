#pragma once

// What the hint to star the project (common/star_hint.h) keeps on Linux:
// ~/.local/share/tapcorrect/star_hint.txt with "since=<Unix seconds>" and,
// once the user answered, "answered=1".
namespace StarHintFile
{
    // Notes where the week starts, once: at the first login's setup for a
    // user from before this file, else now.
    void NoteStart(long long now);
    bool IsDue(long long now);
    // Either answer: the hint never comes again.
    void SetAnswered();

    // Unix seconds.
    long long Now();
}
