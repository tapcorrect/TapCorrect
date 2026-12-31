#include "input_source.h"

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

#include "installed_app.h"

namespace
{
    // The caller releases it; null while the system doesn't know it.
    TISInputSourceRef CopySource()
    {
        NSDictionary *wanted = @{ (__bridge NSString *)kTISPropertyInputSourceID : InstalledApp::kInputMethodId };
        NSArray *found = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)wanted, true));
        return found.count != 0 ? (TISInputSourceRef)CFBridgingRetain(found.firstObject) : nullptr;
    }

    bool Is(CFStringRef property)
    {
        TISInputSourceRef source = CopySource();
        if (source == nullptr)
            return false;
        auto value = static_cast<CFBooleanRef>(TISGetInputSourceProperty(source, property));
        const bool is = value != nullptr && CFBooleanGetValue(value);
        CFRelease(source);
        return is;
    }
}

@implementation TCInputSource

+ (BOOL)allowed { return Is(kTISPropertyInputSourceIsEnabled); }
+ (BOOL)chosen { return Is(kTISPropertyInputSourceIsSelected); }

+ (BOOL)install { return InstalledApp::PutInputMethod(NSBundle.mainBundle.bundleURL); }

+ (void)ask
{
    TISInputSourceRef source = CopySource();
    if (source == nullptr)
        return;
    TISEnableInputSource(source);
    CFRelease(source);
}

+ (BOOL)choose
{
    TISInputSourceRef source = CopySource();
    if (source == nullptr)
        return NO;
    const OSStatus status = TISSelectInputSource(source);
    CFRelease(source);
    return status == noErr;
}

+ (void)openSystemSettings
{
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.Keyboard-Settings.extension"]];
}

@end
