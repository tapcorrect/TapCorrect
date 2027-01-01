#include "mac_removal.h"

#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>
#include <unistd.h>

#include "installed_app.h"
#include "linux_settings.h"
#include "mac_keyboard.h"

namespace
{
    constexpr int64_t kCheckSeconds = 30;
    // In a row, so that an app being replaced is not taken for a deleted one.
    constexpr int kMissesUntilGone = 2;
    NSString *const kAppPlace = @"AppPlace";
    NSString *const kUpdatesDomain = @"com.tapcorrect.updates";

    // Where the app went, if it was moved since the last look.
    NSURL *moved = nil;
    int misses = 0;

    bool Exists(NSURL *app) { return app != nil && !InstalledApp::VersionOf(app).empty(); }

    void SeenAt(NSURL *app)
    {
        NSUserDefaults *own = NSUserDefaults.standardUserDefaults;
        if (![app.path isEqualToString:[own stringForKey:kAppPlace]])
            [own setObject:app.path forKey:kAppPlace];
        // Names the file itself: its path is the new one after a move.
        moved = app.fileReferenceURL;
        misses = 0;
    }

    void RemoveEverything()
    {
        NSLog(@"TapCorrect: the app is gone, the input method goes too");
        MacKeyboard::GiveBack();
        NSDictionary *ours = @{ (__bridge NSString *)kTISPropertyInputSourceID : InstalledApp::kInputMethodId };
        for (id source in CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)ours, false)))
            TISDisableInputSource((__bridge TISInputSourceRef)source);

        // To the Trash and not deleted: learned words can't be made again.
        NSFileManager *files = NSFileManager.defaultManager;
        NSURL *data = [NSURL fileURLWithPath:@(LinuxPaths::SettingsFile().parent_path().c_str()) isDirectory:YES];
        NSError *error = nil;
        if ([files fileExistsAtPath:data.path] && ![files trashItemAtURL:data resultingItemURL:nil error:&error])
            NSLog(@"TapCorrect: the settings couldn't be put into the Trash: %@", error);
        for (NSString *domain in @[ InstalledApp::kInputMethodId, InstalledApp::kAppId, kUpdatesDomain ])
            [NSUserDefaults.standardUserDefaults removePersistentDomainForName:domain];
        [NSUserDefaults.standardUserDefaults synchronize];
        [files removeItemAtURL:InstalledApp::InputMethodPlace() error:nil];
        // At once: an orderly end would write the settings again.
        _exit(0);
    }

    void Look()
    {
        NSString *last = [NSUserDefaults.standardUserDefaults stringForKey:kAppPlace];
        NSURL *app = last != nil ? [NSURL fileURLWithPath:last isDirectory:YES] : nil;
        if (!Exists(app))
        {
            NSURL *now = moved.filePathURL;
            const bool thrownAway = now != nil && [now.path containsString:@"/.Trash"];
            app = now != nil && InstalledApp::IsKept(now) && Exists(now) ? now : thrownAway ? nil : InstalledApp::App();
        }
        if (Exists(app))
            SeenAt(app);
        else if (last != nil && ++misses >= kMissesUntilGone)
            RemoveEverything();
    }
}

void MacRemoval::Watch()
{
    Look();
    static dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, kCheckSeconds * NSEC_PER_SEC), kCheckSeconds * NSEC_PER_SEC, 5 * NSEC_PER_SEC);
    dispatch_source_set_event_handler(timer, ^{ Look(); });
    dispatch_resume(timer);
}
