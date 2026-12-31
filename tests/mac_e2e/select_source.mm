// Registers an input method and makes it the current input source, as a user
// does in System Settings > Keyboard > Input Sources.
// Usage: select_source (says which one is chosen)
//    or: select_source <path of the .app> <input source id> [enable]
// With "enable" it only asks the system to allow it. "-" for the path: an
// input source of the system's own, such as com.apple.keylayout.German.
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
        // Without arguments: only says what is chosen now.
        if (argc == 1)
        {
            TISInputSourceRef chosen = TISCopyCurrentKeyboardInputSource();
            printf("%s\n", ((__bridge NSString *)TISGetInputSourceProperty(chosen, kTISPropertyInputSourceID)).UTF8String);
            return 0;
        }
        if (argc < 3)
            return 2;
        NSURL *app = [NSURL fileURLWithPath:@(argv[1])];
        NSString *identifier = @(argv[2]);
        if (strcmp(argv[1], "-") != 0)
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
        // Asked for only once: the system puts its question to the user again
        // for an input source that is allowed already.
        auto enabled = (CFBooleanRef)TISGetInputSourceProperty(source, kTISPropertyInputSourceIsEnabled);
        if (enabled != nullptr && CFBooleanGetValue(enabled))
            printf("enabled already\n");
        else
            printf("enable: %d\n", (int)TISEnableInputSource(source));
        if (argc > 3 && strcmp(argv[3], "enable") == 0)
            return 0;
        OSStatus selected = paramErr;
        for (int i = 0; i < 40 && selected != noErr; ++i)
        {
            source = Find(identifier);
            selected = source != nullptr ? TISSelectInputSource(source) : paramErr;
            if (selected != noErr)
                [NSThread sleepForTimeInterval:0.5];
        }
        printf("select: %d\n", (int)selected);
        [NSThread sleepForTimeInterval:1];
        TISInputSourceRef current = TISCopyCurrentKeyboardInputSource();
        NSString *now = (__bridge NSString *)TISGetInputSourceProperty(current, kTISPropertyInputSourceID);
        TISInputSourceRef layout = TISCopyCurrentKeyboardLayoutInputSource();
        NSString *keys = (__bridge NSString *)TISGetInputSourceProperty(layout, kTISPropertyInputSourceID);
        printf("current: %s, its keyboard: %s\n", now.UTF8String, keys.UTF8String);
        return [now isEqualToString:identifier] ? 0 : 1;
    }
}
