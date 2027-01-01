// What a screen reader is told when the engine puts another word into the
// text. The engine takes the key itself then, so the screen reader hears
// nothing of it and a blind person would only learn of the correction by
// reading the line again.
#pragma once

#include <string>

namespace SpokenWord
{
    // Only while a screen reader is switched on in GNOME's settings, and only
    // to GNOME Shell, whose extension (packaging/linux) passes it on.
    void Say(const std::wstring &text);
}
