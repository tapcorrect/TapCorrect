#include "installed_app.h"

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

#include "../common/update_manifest.h"

#include <sys/xattr.h>

NSString *const InstalledApp::kInputMethodId = @"com.tapcorrect.inputmethod.TapCorrect";
NSString *const InstalledApp::kAppId = @"com.tapcorrect.TapCorrect";

std::string InstalledApp::VersionOf(NSURL *bundle)
{
    // NSBundle would keep what it once read.
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfURL:[bundle URLByAppendingPathComponent:@"Contents/Info.plist"] error:nil];
    NSString *version = info[@"CFBundleVersion"];
    return version != nil ? version.UTF8String : "";
}

std::string InstalledApp::OwnVersion()
{
    static const std::string version = VersionOf(NSBundle.mainBundle.bundleURL);
    return version;
}

NSURL *InstalledApp::InputMethodPlace()
{
    NSURL *library = [NSFileManager.defaultManager URLsForDirectory:NSLibraryDirectory inDomains:NSUserDomainMask].firstObject;
    return [library URLByAppendingPathComponent:@"Input Methods/TapCorrect.app"];
}

bool InstalledApp::IsKept(NSURL *app)
{
    NSString *path = app.path;
    return path != nil && ![path hasPrefix:@"/Volumes/"] && ![path containsString:@"/AppTranslocation/"] &&
           ![path containsString:@"/.Trash"];
}

bool InstalledApp::HasDownloadMark(NSURL *app)
{
    return getxattr(app.path.fileSystemRepresentation, "com.apple.quarantine", nullptr, 0, 0, XATTR_NOFOLLOW) >= 0;
}

void InstalledApp::ClearDownloadMark(NSURL *copy)
{
    auto clear = [](NSString *path) { removexattr(path.fileSystemRepresentation, "com.apple.quarantine", XATTR_NOFOLLOW); };
    clear(copy.path);
    for (NSString *inside in [NSFileManager.defaultManager enumeratorAtPath:copy.path])
        clear([copy.path stringByAppendingPathComponent:inside]);
}

NSURL *InstalledApp::App()
{
    NSBundle *own = NSBundle.mainBundle;
    NSURL *app = [own.bundleIdentifier isEqualToString:kAppId] ? own.bundleURL
                                                               : [NSWorkspace.sharedWorkspace URLForApplicationWithBundleIdentifier:kAppId];
    return app != nil && IsKept(app) ? app : nil;
}

bool InstalledApp::PutInputMethod(NSURL *app)
{
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *inside = [app URLByAppendingPathComponent:@"Contents/Library/Input Methods/TapCorrect.app"];
    NSURL *place = InputMethodPlace();
    const std::string version = VersionOf(inside);
    const std::string there = VersionOf(place);
    if (version.empty())
        return false;
    if (there.empty() || UpdateManifest::IsNewer(version, there))
    {
        // Copied beside it first, so that a copy cut short leaves the old one.
        NSURL *fresh = [place.URLByDeletingLastPathComponent URLByAppendingPathComponent:@".TapCorrect-new.app"];
        [files createDirectoryAtURL:fresh.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
        [files removeItemAtURL:fresh error:nil];
        NSError *error = nil;
        if (![files copyItemAtURL:inside toURL:fresh error:&error])
        {
            NSLog(@"TapCorrect: the input method couldn't be copied: %@", error);
            return false;
        }
        ClearDownloadMark(fresh);
        [files removeItemAtURL:place error:nil];
        if (![files moveItemAtURL:fresh toURL:place error:&error])
        {
            NSLog(@"TapCorrect: the input method couldn't be moved to its place: %@", error);
            return false;
        }
        for (NSRunningApplication *old in [NSRunningApplication runningApplicationsWithBundleIdentifier:kInputMethodId])
            if (old.processIdentifier != getpid())
                [old terminate];
    }
    return TISRegisterInputSource((__bridge CFURLRef)place) == noErr;
}
