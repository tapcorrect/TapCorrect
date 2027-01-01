// Where the Mac's two programs are: the app with the settings window, and
// the input method the system starts from ~/Library/Input Methods. The app
// carries the input method inside; both have the same version.
#pragma once

#import <Foundation/Foundation.h>

#include <string>

namespace InstalledApp
{
    extern NSString *const kInputMethodId;
    extern NSString *const kAppId;

    // Of a bundle on disk, read from its file ("" without one).
    std::string VersionOf(NSURL *bundle);
    // Of the running program. A build made without one has no dot in it.
    std::string OwnVersion();

    // Where the input method belongs, whether it is there or not.
    NSURL *InputMethodPlace();
    // The app, as far as it stands where a program is kept: not on a disk
    // image, not in the read-only place the system runs a download from, not
    // in the Trash.
    NSURL *App();
    bool IsKept(NSURL *app);

    // Whether the system still takes it for a fresh download.
    bool HasDownloadMark(NSURL *app);

    // Takes the "downloaded" mark off a copy this program made of itself. The
    // user agreed to open it already; with the mark the system would ask
    // again, or not start the input method at all.
    void ClearDownloadMark(NSURL *copy);

    // Copies the input method out of an app unless the one in its place is as
    // new, and makes it known to the system. The old one, if it runs in
    // another process, is asked to end; the system starts the new one.
    bool PutInputMethod(NSURL *app);
}
