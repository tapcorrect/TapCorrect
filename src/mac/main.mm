// TapCorrect as an input method for the Mac. The system starts it from
// ~/Library/Input Methods once the user has picked it as an input source;
// one process serves every app.
#import <Cocoa/Cocoa.h>
#import <InputMethodKit/InputMethodKit.h>

#include "input_controller.h"
#include "mac_keyboard.h"

int main()
{
    @autoreleasepool
    {
        NSApplication *app = NSApplication.sharedApplication;
        NSBundle *bundle = NSBundle.mainBundle;
        static IMKServer *server = [[IMKServer alloc] initWithName:[bundle objectForInfoDictionaryKey:@"InputMethodConnectionName"]
                                                  bundleIdentifier:bundle.bundleIdentifier];
        if (server == nil)
        {
            NSLog(@"TapCorrect: the input method server didn't start");
            return 1;
        }
        MacKeyboard::Watch();
        LoadWordLists();
        [app run];
    }
    return 0;
}
