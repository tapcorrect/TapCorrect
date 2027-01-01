#pragma once

#include <windows.h>
#include <string>

// What a screen reader is told when the program puts another word into the
// text: the word that stands there now. It hears the keys itself, so without
// this a blind person only learns of a correction by reading the line again.
namespace SpokenWord
{
    // What to say when `before` became `after`: the new word without the
    // space or mark after it; nothing when it sounds the same.
    std::wstring ToSay(const std::wstring &before, const std::wstring &after);

    // Whether a screen reader runs, as it tells Windows itself.
    bool IsWanted();

    // Hands it to the screen readers as a notification of this window, which
    // must be hidden. Not inside an edit of the host's text: it can call into
    // other programs. Windows may keep the sender a while: this module must
    // stay loaded (the loader never frees a text module).
    void Say(HWND window, const std::wstring &word);
}
