// The suggestion bar on the Mac: a small panel next to the caret that never
// takes the focus. Sizes, colors and the place come from src/ui, the same
// as on Windows and Linux.
#pragma once

#import <Cocoa/Cocoa.h>

#include <functional>

#include "bar_look.h"
#include "typing_session.h"

class BarWindow
{
public:
    // clicked: 0 the typed word, 1 the middle, 2 the right.
    explicit BarWindow(std::function<void(int)> clicked);
    // caret in the screen's coordinates (origin at the bottom left).
    void Show(const TypingSession::Bar &bar, const BarLook::Look &look, BarLook::Opacity opacity, bool compact, bool highlightMargin, NSRect caret);
    void Hide();

private:
    NSPanel *_panel = nil;
};
