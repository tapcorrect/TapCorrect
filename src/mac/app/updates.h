// The app's side of the updates (mac_updater.h), for its Swift code.
#pragma once

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, TCUpdateState) {
    TCUpdateStateIdle, TCUpdateStateChecking, TCUpdateStateUpToDate, TCUpdateStateInstalled, TCUpdateStateCheckFailed, TCUpdateStateCantInstall
};

@interface TCUpdates : NSObject

// Off in a build without a version.
@property(class, nonatomic, readonly) BOOL available;
@property(class, nonatomic) BOOL automatic;
@property(class, nonatomic, readonly) NSString *installedVersion; // ("version" is NSObject's own)
// "Last checked: today, 14:32"
@property(class, nonatomic, readonly) NSString *lastChecked;

+ (void)check:(void (^)(TCUpdateState))done NS_SWIFT_NAME(check(_:));

// Started from the disk image or a download that was never moved: copies
// the app to the Applications folder and opens it there. YES: this one is
// to end.
+ (BOOL)moveToApplications;
// Opens the app anew, at this page, once this one has ended.
+ (void)reopenAt:(NSString *)page NS_SWIFT_NAME(reopen(at:));

@end

NS_ASSUME_NONNULL_END
