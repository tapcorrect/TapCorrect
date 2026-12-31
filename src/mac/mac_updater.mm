#include "mac_updater.h"

#import <Cocoa/Cocoa.h>
#import <Security/Security.h>
#include <sys/file.h>
#include <unistd.h>

#include <filesystem>
#include <optional>
#include <string>

#include "../common/update_key.h"
#include "../common/update_manifest.h"
#include "installed_app.h"
#include "linux_settings.h"
#ifdef TC_TEST_UPDATES
#include "update_test_key.h" // kUpdateTestKey
#endif

namespace
{
    // Passed on by the project's own domain, like the manifest for Windows.
    constexpr char kManifestUrl[] = "https://tapcorrect.com/update-mac.txt";
    constexpr int64_t kFirstCheckSeconds = 60;
    constexpr int64_t kCheckSeconds = 3 * 60 * 60;
    constexpr NSTimeInterval kIdleSeconds = 60;
    constexpr size_t kMostManifestBytes = 4 * 1024;
    constexpr size_t kMostAppBytes = 400 * 1024 * 1024;

    using Result = MacUpdater::Result;

    // Shared by the app and the input method.
    NSUserDefaults *Values()
    {
        static NSUserDefaults *values = [[NSUserDefaults alloc] initWithSuiteName:@"com.tapcorrect.updates"];
        return values;
    }
    NSString *const kOff = @"AutomaticOff";
    NSString *const kLastChecked = @"LastChecked";

    // A file, mapped rather than read; nil if it didn't come whole.
    NSData *Fetch(NSURL *url, size_t most)
    {
#ifdef TC_TEST_UPDATES
        // The test build has its "web" in a folder.
        (void)most;
        return [NSData dataWithContentsOfFile:[@TC_TEST_UPDATES stringByAppendingPathComponent:url.lastPathComponent]];
#else
        NSURLSessionConfiguration *how = NSURLSessionConfiguration.ephemeralSessionConfiguration;
        how.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        how.timeoutIntervalForRequest = 30;
        how.timeoutIntervalForResource = 30 * 60;
        NSURLSession *session = [NSURLSession sessionWithConfiguration:how];
        __block NSData *data = nil;
        dispatch_semaphore_t finished = dispatch_semaphore_create(0);
        [[session downloadTaskWithURL:url completionHandler:^(NSURL *file, NSURLResponse *response, NSError *) {
            NSNumber *size = nil;
            [file getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
            const bool whole = [response isKindOfClass:NSHTTPURLResponse.class] && ((NSHTTPURLResponse *)response).statusCode == 200;
            // The file is gone after this block; what is mapped stays.
            if (whole && size != nil && size.unsignedLongLongValue <= most)
                data = [NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:nil];
            dispatch_semaphore_signal(finished);
        }] resume];
        dispatch_semaphore_wait(finished, DISPATCH_TIME_FOREVER);
        [session finishTasksAndInvalidate];
        return data;
#endif
    }

    std::optional<UpdateManifest::Info> FetchManifest()
    {
        NSData *text = Fetch([NSURL URLWithString:@(kManifestUrl)], kMostManifestBytes);
        if (text == nil)
            return std::nullopt;
        auto info = UpdateManifest::Parse({ static_cast<const char *>(text.bytes), text.length });
        if (!info || !UpdateManifest::IsForMac(*info))
            return std::nullopt;
#ifdef TC_TEST_UPDATES
        const bool ours = UpdateManifest::VerifySignature(*info, kUpdateTestKey, sizeof(kUpdateTestKey));
#else
        const bool ours = UpdateManifest::VerifyWithAnyKey(*info,
            { { kUpdatePublicKey, sizeof(kUpdatePublicKey) }, { kUpdateReservePublicKey, sizeof(kUpdateReservePublicKey) } });
#endif
        return ours ? info : std::nullopt;
    }

    // The Apple developer who signed the running program; nil for a build
    // signed for this machine only.
    NSString *OwnTeam()
    {
        SecCodeRef self = nullptr;
        SecStaticCodeRef code = nullptr;
        CFDictionaryRef about = nullptr;
        NSString *team = nil;
        if (SecCodeCopySelf(kSecCSDefaultFlags, &self) == errSecSuccess && SecCodeCopyStaticCode(self, kSecCSDefaultFlags, &code) == errSecSuccess &&
            SecCodeCopySigningInformation(code, kSecCSSigningInformation, &about) == errSecSuccess)
        {
            team = ((__bridge NSDictionary *)about)[(__bridge NSString *)kSecCodeInfoTeamIdentifier];
        }
        if (about != nullptr)
            CFRelease(about);
        if (code != nullptr)
            CFRelease(code);
        if (self != nullptr)
            CFRelease(self);
        return team;
    }

    // Whole as it was signed, inside and out, and by our own developer.
    bool IsSignedLikeUs(NSURL *app)
    {
        SecStaticCodeRef code = nullptr;
        if (SecStaticCodeCreateWithPath((__bridge CFURLRef)app, kSecCSDefaultFlags, &code) != errSecSuccess)
            return false;
        SecRequirementRef wanted = nullptr;
        bool ok = true;
        if (NSString *team = OwnTeam())
        {
            NSString *text = [NSString stringWithFormat:@"anchor apple generic and certificate leaf[subject.OU] = \"%@\"", team];
            ok = SecRequirementCreateWithString((__bridge CFStringRef)text, kSecCSDefaultFlags, &wanted) == errSecSuccess;
        }
        ok = ok && SecStaticCodeCheckValidity(code, kSecCSCheckAllArchitectures | kSecCSCheckNestedCode | kSecCSStrictValidate, wanted) == errSecSuccess;
        if (wanted != nullptr)
            CFRelease(wanted);
        CFRelease(code);
        return ok;
    }

    bool Unpack(NSURL *zip, NSURL *folder)
    {
        NSTask *ditto = [[NSTask alloc] init];
        ditto.executableURL = [NSURL fileURLWithPath:@"/usr/bin/ditto"];
        ditto.arguments = @[ @"-x", @"-k", zip.path, folder.path ];
        if (![ditto launchAndReturnError:nil])
            return false;
        [ditto waitUntilExit];
        return ditto.terminationStatus == 0;
    }

    // The settings window of the version that goes is open: not now.
    bool AppIsOpenElsewhere()
    {
        for (NSRunningApplication *app in [NSRunningApplication runningApplicationsWithBundleIdentifier:InstalledApp::kAppId])
            if (app.processIdentifier != getpid())
                return true;
        return false;
    }

    Result Install(const UpdateManifest::Info &info, NSURL *folder)
    {
        NSFileManager *files = NSFileManager.defaultManager;
        NSData *zipped = Fetch([NSURL URLWithString:@(info.url.c_str())], kMostAppBytes);
        if (zipped == nil)
            return Result::CheckFailed;
        // What was checked is what gets unpacked: written from the memory it
        // was hashed in.
        NSURL *zip = [folder URLByAppendingPathComponent:@"update.zip"];
        if (UpdateManifest::Sha256Hex(zipped.bytes, zipped.length) != info.sha256 || ![zipped writeToURL:zip atomically:NO] || !Unpack(zip, folder))
            return Result::CantInstall;
        NSURL *fresh = [folder URLByAppendingPathComponent:@"TapCorrect.app"];
        if (InstalledApp::VersionOf(fresh) != info.version || !IsSignedLikeUs(fresh))
        {
            NSLog(@"TapCorrect: the update isn't what it should be");
            return Result::CantInstall;
        }
        // Without an app (the user threw it away) or without the right to
        // change it, the input method alone is renewed.
        if (NSURL *app = InstalledApp::App())
        {
            NSError *error = nil;
            NSURL *copy = [folder URLByAppendingPathComponent:@"app/TapCorrect.app"];
            [files createDirectoryAtURL:copy.URLByDeletingLastPathComponent withIntermediateDirectories:YES attributes:nil error:nil];
            if (![files copyItemAtURL:fresh toURL:copy error:&error] ||
                ![files replaceItemAtURL:app withItemAtURL:copy backupItemName:nil options:NSFileManagerItemReplacementUsingNewMetadataOnly
                        resultingItemURL:nil error:&error])
            {
                NSLog(@"TapCorrect: the app couldn't be replaced: %@", error);
            }
        }
        return InstalledApp::PutInputMethod(fresh) ? Result::Installed : Result::CantInstall;
    }

    Result CheckAndInstall()
    {
        // One at a time, the app's or the input method's.
        const std::filesystem::path data = LinuxPaths::SettingsFile().parent_path();
        std::error_code ignored;
        std::filesystem::create_directories(data, ignored);
        const int lock = open((data / "update.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (lock < 0)
            return Result::CantInstall;
        Result result = Result::Busy;
        if (flock(lock, LOCK_EX | LOCK_NB) == 0)
        {
            const auto info = FetchManifest();
            if (!info)
                result = Result::CheckFailed;
            else
            {
                [Values() setObject:NSDate.date forKey:kLastChecked];
                if (!UpdateManifest::IsNewer(info->version, InstalledApp::OwnVersion()))
                    result = Result::UpToDate;
                else if (!AppIsOpenElsewhere())
                {
                    // On the same volume as the input method's place.
                    NSFileManager *files = NSFileManager.defaultManager;
                    NSURL *folder = [files URLForDirectory:NSItemReplacementDirectory inDomain:NSUserDomainMask
                                         appropriateForURL:InstalledApp::InputMethodPlace().URLByDeletingLastPathComponent create:YES error:nil];
                    result = folder != nil ? Install(*info, folder) : Result::CantInstall;
                    if (folder != nil)
                        [files removeItemAtURL:folder error:nil];
                }
            }
        }
        close(lock);
        return result;
    }

    // Another version stands in our place: end, and the system starts it.
    void EndWhenIdle(NSTimeInterval (^idleSeconds)())
    {
        if (idleSeconds() >= kIdleSeconds)
        {
            NSLog(@"TapCorrect: makes room for the new version");
            [NSApp terminate:nil];
            return;
        }
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ EndWhenIdle(idleSeconds); });
    }

    void CheckAsInputMethod(NSTimeInterval (^idleSeconds)())
    {
        // Installed by the app, or by an earlier check.
        if (UpdateManifest::IsNewer(InstalledApp::VersionOf(InstalledApp::InputMethodPlace()), InstalledApp::OwnVersion()))
        {
            EndWhenIdle(idleSeconds);
            return;
        }
        if (!MacUpdater::Automatic())
            return;
        MacUpdater::Check(^(Result result) {
            NSLog(@"TapCorrect: looked for an update: %d", static_cast<int>(result));
            if (result == Result::Installed)
                EndWhenIdle(idleSeconds);
        });
    }
}

bool MacUpdater::Available() { return InstalledApp::OwnVersion().find('.') != std::string::npos; }
bool MacUpdater::Automatic() { return ![Values() boolForKey:kOff]; }
void MacUpdater::SetAutomatic(bool automatic) { [Values() setBool:!automatic forKey:kOff]; }
NSDate *MacUpdater::LastChecked()
{
    id when = [Values() objectForKey:kLastChecked];
    return [when isKindOfClass:NSDate.class] ? when : nil;
}

void MacUpdater::Check(void (^done)(Result))
{
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        Result result = Result::CantInstall;
        @autoreleasepool
        {
            result = CheckAndInstall();
        }
        dispatch_async(dispatch_get_main_queue(), ^{ done(result); });
    });
}

void MacUpdater::StartChecking(NSTimeInterval (^idleSeconds)())
{
    if (!Available())
        return;
    // By the clock on the wall: after a night asleep the check comes at once.
    static dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(timer, dispatch_walltime(nullptr, kFirstCheckSeconds * NSEC_PER_SEC), kCheckSeconds * NSEC_PER_SEC, 5 * NSEC_PER_SEC);
    dispatch_source_set_event_handler(timer, ^{ CheckAsInputMethod(idleSeconds); });
    dispatch_resume(timer);
}
