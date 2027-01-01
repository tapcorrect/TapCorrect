// The keyboard layout the user types with. An input method takes the place of
// the layout in the system's menu, so the one chosen last before TapCorrect is
// remembered and asked for in every field: a German keyboard stays German.
#pragma once

#import <Foundation/Foundation.h>

#include "keyboard_layout.h"

namespace MacKeyboard
{
    // From now on, notices which layout the user chooses, and calls this after
    // each change of the input source.
    void Watch(void (*changed)());
    // For the client's overrideKeyboardWithKeyboardNamed; nil if unknown.
    NSString *Identifier();
    // Chooses it in our place, if TapCorrect is what the user types with.
    void GiveBack();
    // Its letter rows, for which keys are neighbors.
    KeyboardLayout Rows();
}
