// Registers an input method and makes it the current input source, as a user
// does in System Settings > Keyboard > Input Sources.
// Usage: select_source <path of the .app> <input source id>
#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

static TISInputSourceRef Find(NSString *identifier)
{
    NSDictionary *wanted = @{ (__bridge NSString *)kTISPropertyInputSourceID : identifier };
    CFArrayRef found = TISCreateInputSourceList((__bridge CFDictionaryRef)wanted, true);
    TISInputSourceRef source = nullptr;
    if (found != nullptr && CFArrayGetCount(found) > 0)
    {
        source = (TISInputSourceRef)CFArrayGetValueAtIndex(found, 0);
        CFRetain(source);
    }
    if (found != nullptr)
        CFRelease(found);
    return source;
}

int main(int argc, char **argv)
{
    @autoreleasepool
    {
        if (argc < 3)
            return 2;
        NSURL *app = [NSURL fileURLWithPath:@(argv[1])];
        NSString *identifier = @(argv[2]);
        printf("register: %d\n", (int)TISRegisterInputSource((__bridge CFURLRef)app));
        TISInputSourceRef source = nullptr;
        for (int i = 0; i < 20 && source == nullptr; ++i)
        {
            source = Find(identifier);
            if (source == nullptr)
                [NSThread sleepForTimeInterval:0.5];
        }
        if (source == nullptr)
        {
            printf("not found: %s\n", identifier.UTF8String);
            return 1;
        }
        printf("enable: %d\n", (int)TISEnableInputSource(source));
        // The system asks the user first; until then selecting it fails.
        OSStatus selected = paramErr;
        for (int i = 0; i < 40 && selected != noErr; ++i)
        {
            selected = TISSelectInputSource(source);
            if (selected != noErr)
                [NSThread sleepForTimeInterval:0.5];
        }
        printf("select: %d\n", (int)selected);
        [NSThread sleepForTimeInterval:1];
        TISInputSourceRef current = TISCopyCurrentKeyboardInputSource();
        NSString *now = (__bridge NSString *)TISGetInputSourceProperty(current, kTISPropertyInputSourceID);
        printf("current: %s\n", now.UTF8String);
        return [now isEqualToString:identifier] ? 0 : 1;
    }
}
