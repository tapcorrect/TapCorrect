// Updates on the Mac, silent as on the other systems: every three hours the
// input method reads the signed update-mac.txt (common/update_manifest.h),
// downloads a newer version, checks it (our signature over its hash, then
// Apple's over the program: the same developer as this one) and puts app and
// input method in their places. Then it ends itself while nobody types, and
// the system starts the new one. No notification; a failure is tried again
// at a later check. Only the two file requests leave the Mac.
#pragma once

#import <Foundation/Foundation.h>

namespace MacUpdater
{
    enum class Result { UpToDate, Installed, CheckFailed, CantInstall, Busy };

    // Off in a build without a version: such a build never updates itself.
    bool Available();
    bool Automatic();
    void SetAutomatic(bool automatic);
    // When a check last got an answer; nil: never.
    NSDate *LastChecked();

    // Checks now, and installs what it finds. The answer comes on the main
    // thread.
    void Check(void (^done)(Result));

    // The input method's checks. idleSeconds: for how long no key came.
    void StartChecking(NSTimeInterval (^idleSeconds)());
}
