// The object the system makes per text field that uses TapCorrect. What
// happens is decided by KeyHandler and TypingSession (src/typing), the same
// as on Windows and Linux; this only connects them to InputMethodKit: keys
// in, the text before the caret, replacing it, and the bar.
#pragma once

#import <InputMethodKit/InputMethodKit.h>

@interface TapCorrectInputController : IMKInputController
@end

// Once at the start: watches the keyboard layout and reads the word lists of
// the languages written, so that the first word doesn't wait for them.
void StartTyping();
