#pragma once

#include <windows.h>

// Two rules for code that runs inside other people's apps (the text
// service) and for the tray, about what they create and write.
//
// Files: the data folder (%LOCALAPPDATA%\PredictiveInput) belongs to the
// user, so any program running as the user can put a link there that sends
// a write somewhere else. A process with more rights than the user's normal
// ones (an app run as administrator, or one at system integrity) would then
// write where the user can't. So such a process writes nothing there: it
// reads the learned words, but learns new ones only in memory, and records
// no diagnostics (MayWriteUserFiles). An administrator with UAC turned off
// runs every program at high integrity; there nothing runs with fewer
// rights, so that alone doesn't count.
//
// Named objects (the shared sections and mutexes in Local\): created with an
// explicit security descriptor - owned by the current user, full access for
// the user and SYSTEM only, a medium integrity label that processes below
// medium can't write through - so an elevated app that happens to create
// one first doesn't lock the tray out, and nothing at low integrity can
// change one. An object with the right name may also have been created
// first by someone else ("squatting"): one owned by another user, or with a
// label below medium, is not used (IsTrusted). Objects of older versions
// (default security: owned by the user, or by Administrators when created
// elevated; no label, which counts as medium) are trusted, so older and
// newer trays and text services keep working together. The shared layout
// is unchanged.
namespace ProcessSecurity
{
    // False in an elevated app (the full half of a split token) and at
    // system integrity: no writes to the user's data folder from there.
    bool MayWriteUserFiles();

    // Owned by this user (or Administrators or SYSTEM) and not labelled
    // below medium integrity. Needs READ_CONTROL on the handle.
    bool IsTrusted(HANDLE object);

    // The tray's shared sections: creates or opens the named section with
    // the security above. Null if it can't, or if one that isn't trusted
    // is already there (Squatted() then says so). *created: made just now.
    HANDLE CreateMapping(const wchar_t *name, DWORD size, bool *created);
    // Readers: the named section, read-only; null if there is none or it
    // isn't trusted.
    HANDLE OpenMappingForRead(const wchar_t *name);
    // A named mutex that keeps writers of a file apart; null if it can't be
    // created or opened, or isn't trusted.
    HANDLE OpenLockMutex(const wchar_t *name);

    enum class Instance { First, AnotherRunning, Blocked };
    // The tray's single-instance mutex, held (owned) on First. Blocked: the
    // name is taken by an object that isn't trusted.
    Instance ClaimSingleInstance(const wchar_t *name, HANDLE &mutex);

    // Whether CreateMapping or ClaimSingleInstance found a name taken by an
    // object it doesn't trust, in this process.
    bool Squatted();
}
