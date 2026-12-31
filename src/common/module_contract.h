#pragma once

#include <msctf.h>
#include <windows.h>

// What the loader (src/loader, the registered PredictiveInputTIP.dll) and
// the text service itself (src/tip, PredictiveInputText-<version>.dll) call
// each other by. An app keeps the loader it started with, so both sides meet
// others that are older or newer: never change what is here, only append to
// Host (size says which fields are there) or add another export.
namespace ModuleContract
{
    struct Host
    {
        DWORD size;
        void *context;
        // The tray says another version is installed (its number). On the
        // thread of the service that was created with this host. Returns at
        // once; the change comes later, from the thread's message loop.
        void(STDAPICALLTYPE *otherVersion)(void *context, long number);
    };

    // A text service, not activated yet. host stays valid until its release.
    using Create = HRESULT(STDAPICALLTYPE *)(const Host *host, ITfTextInputProcessorEx **service);
    constexpr char kCreate[] = "TapCorrectCreate";

    // Whether this service may be replaced right now: no word is being
    // typed, no edit is under way, nothing of it is on the call stack.
    using IsQuiet = BOOL(STDAPICALLTYPE *)(ITfTextInputProcessorEx *service);
    constexpr char kIsQuiet[] = "TapCorrectIsQuiet";
}
