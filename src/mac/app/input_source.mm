#include "input_source.h"

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

namespace
{
    NSString *const kIdentifier = @"com.tapcorrect.inputmethod.TapCorrect";

    // The caller releases it; null while the system doesn't know it.
    TISInputSourceRef CopySource()
    {
        NSDictionary *wanted = @{ (__bridge NSString *)kTISPropertyInputSourceID : kIdentifier };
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

    NSURL *Inside()
    {
        return [NSBundle.mainBundle.bundleURL URLByAppendingPathComponent:@"Contents/Library/Input Methods/TapCorrect.app"];
    }
    NSURL *Place()
    {
        NSURL *library = [NSFileManager.defaultManager URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject;
        return [library URLByAppendingPathComponent:@"Input Methods/TapCorrect.app"];
    }
    // Read from the file: NSBundle keeps what it once read.
    NSString *VersionOf(NSURL *app)
    {
        NSDictionary *info = [NSDictionary dictionaryWithContentsOfURL:[app URLByAppendingPathComponent:@"Contents/Info.plist"] error:nil];
        return info[@"CFBundleVersion"];
    }
}

@implementation TCInputSource

+ (BOOL)allowed { return Is(kTISPropertyInputSourceIsEnabled); }
+ (BOOL)chosen { return Is(kTISPropertyInputSourceIsSelected); }

+ (BOOL)install
{
    NSFileManager *files = NSFileManager.defaultManager;
    NSString *version = VersionOf(Inside());
    if (version == nil)
        return NO;
    if (![version isEqualToString:VersionOf(Place())])
    {
        // Copied beside it first, so that a copy cut short leaves the old one.
        NSURL *fresh = [Place().URLByDeletingLastPathComponent URLByAppendingPathComponent:@".TapCorrect-new.app"];
        [files createDirectoryAtURL:fresh.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
        [files removeItemAtURL:fresh error:nil];
        NSError *error = nil;
        if (![files copyItemAtURL:Inside() toURL:fresh error:&error])
        {
            NSLog(@"TapCorrect: the input method couldn't be copied: %@", error);
            return NO;
        }
        [files removeItemAtURL:Place() error:nil];
        if (![files moveItemAtURL:fresh toURL:Place() error:&error])
        {
            NSLog(@"TapCorrect: the input method couldn't be moved to its place: %@", error);
            return NO;
        }
        // The system starts the new one with the next field.
        for (NSRunningApplication *old in [NSRunningApplication runningApplicationsWithBundleIdentifier:kIdentifier])
            [old terminate];
    }
    return TISRegisterInputSource((__bridge CFURLRef)Place()) == noErr;
}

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
