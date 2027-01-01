#include "updates.h"

#import <Cocoa/Cocoa.h>

#include "../../common/update_manifest.h"
#include "installed_app.h"
#include "mac_session.h"
#include "mac_updater.h"

namespace
{
    // By a shell that waits for this process to be gone: one app runs once.
    void OpenAfterUs(NSURL *app, NSArray<NSString *> *arguments)
    {
        NSTask *shell = [[NSTask alloc] init];
        shell.executableURL = [NSURL fileURLWithPath:@"/bin/sh"];
        NSString *script = @"while kill -0 \"$0\" 2> /dev/null; do sleep 0.1; done; app=\"$1\"; shift; exec /usr/bin/open \"$app\" --args \"$@\"";
        shell.arguments = [@[ @"-c", script, [NSString stringWithFormat:@"%d", getpid()], app.path ] arrayByAddingObjectsFromArray:arguments];
        [shell launchAndReturnError:nil];
    }
}

@implementation TCUpdates

+ (BOOL)available { return MacUpdater::Available(); }
+ (BOOL)automatic { return MacUpdater::Automatic(); }
+ (void)setAutomatic:(BOOL)automatic { MacUpdater::SetAutomatic(automatic); }
+ (NSString *)installedVersion { return @(InstalledApp::OwnVersion().c_str()); }

+ (NSString *)lastChecked
{
    const bool german = MacSession::German();
    NSString *title = german ? @"Zuletzt gepr\u00FCft: " : @"Last checked: ";
    NSDate *when = MacUpdater::LastChecked();
    if (when == nil)
        return [title stringByAppendingString:german ? @"noch nie" : @"never"];
    NSDateFormatter *format = [[NSDateFormatter alloc] init];
    format.locale = [NSLocale localeWithLocaleIdentifier:german ? @"de" : @"en"];
    format.dateStyle = NSDateFormatterShortStyle;
    format.timeStyle = NSDateFormatterShortStyle;
    format.doesRelativeDateFormatting = YES;
    return [title stringByAppendingString:[format stringFromDate:when]];
}

+ (void)check:(void (^)(TCUpdateState))done
{
    MacUpdater::Check(^(MacUpdater::Result result) {
        switch (result)
        {
        case MacUpdater::Result::UpToDate: done(TCUpdateStateUpToDate); break;
        case MacUpdater::Result::Installed: done(TCUpdateStateInstalled); break;
        case MacUpdater::Result::CheckFailed: done(TCUpdateStateCheckFailed); break;
        // Busy: the input method is at it, or another window is open.
        default: done(TCUpdateStateCantInstall); break;
        }
    });
}

+ (BOOL)moveToApplications
{
    NSURL *own = NSBundle.mainBundle.bundleURL;
    if (InstalledApp::IsKept(own))
        return NO;
    NSFileManager *files = NSFileManager.defaultManager;
    NSURL *home = [files URLsForDirectory:NSApplicationDirectory inDomains:NSUserDomainMask].firstObject;
    for (NSURL *folder in @[ [NSURL fileURLWithPath:@"/Applications"], home ])
    {
        NSURL *place = [folder URLByAppendingPathComponent:@"TapCorrect.app"];
        const std::string there = InstalledApp::VersionOf(place);
        // An old disk image opened again changes nothing. This version is put
        // there again when that copy still counts as a download: the system
        // would open it from a place of its own each time, and we would end up
        // here forever, without a window.
        if (there.empty() || UpdateManifest::IsNewer(InstalledApp::OwnVersion(), there) ||
            (there == InstalledApp::OwnVersion() && InstalledApp::HasDownloadMark(place)))
        {
            [files createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
            NSURL *fresh = [folder URLByAppendingPathComponent:@".TapCorrect-new.app"];
            [files removeItemAtURL:fresh error:nil];
            if (![files copyItemAtURL:own toURL:fresh error:nil])
                continue;
            InstalledApp::ClearDownloadMark(fresh);
            [files removeItemAtURL:place error:nil];
            if (![files moveItemAtURL:fresh toURL:place error:nil])
            {
                [files removeItemAtURL:fresh error:nil];
                continue;
            }
        }
        OpenAfterUs(place, @[]);
        return YES;
    }
    return NO;
}

+ (void)reopenAt:(NSString *)page { OpenAfterUs(NSBundle.mainBundle.bundleURL, @[ @"--page", page ]); }

@end
