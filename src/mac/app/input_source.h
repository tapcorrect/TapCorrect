// Puts the input method that comes inside this app in its place and turns it
// on: copied to ~/Library/Input Methods, made known to the system, allowed by
// the user (the system asks), and chosen.
#pragma once

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface TCInputSource : NSObject

// Whether the user has allowed it.
@property(class, nonatomic, readonly) BOOL allowed;
// Whether it is the one typed with now.
@property(class, nonatomic, readonly) BOOL chosen;

// Copies it unless this version is there already, and makes it known.
+ (BOOL)install;
// The system puts its question to the user; the answer shows in "allowed".
// Never call it once it is allowed: the system would ask again.
+ (void)ask;
+ (BOOL)choose;
// System Settings, where input sources are allowed by hand.
+ (void)openSystemSettings;

@end

NS_ASSUME_NONNULL_END
