#pragma once

// Centralized display strings. The product is "TapCorrect" (the market
// name); "PredictiveInput" stays the internal codename - file names, the
// data folder, registry keys, window classes - so an update keeps
// everything a user has.
// Change these constants to rebrand without touching registration or UI code.
namespace Product
{
    constexpr wchar_t kInternalName[] = L"PredictiveInput";
    constexpr wchar_t kDisplayName[] = L"TapCorrect";

    // TSF language profile description. The profile is registered under the
    // speech category, which Windows doesn't list in the Win+Space keyboard
    // switcher (see src/tip/registration.cpp), so this shouldn't normally
    // be visible anywhere - if it ever shows up in that list, something
    // about the registration regressed.
    constexpr wchar_t kProfileName[] = L"TapCorrect";

    // The tray app's never-shown window (the installer closes the tray
    // through it - packaging/PredictiveInput.iss).
    constexpr wchar_t kTrayWindowClass[] = L"PredictiveInputTrayWindow";

    // Posted (RegisterWindowMessage) to that window by the text service when
    // it steps aside in an app (tip/brake.h), wParam: for how many minutes.
    constexpr wchar_t kPauseMessage[] = L"TapCorrectPausesInApp";

    // Where installed copies look for an update (tray/updater.h): the
    // project's own domain, which passes on the signed manifest from wherever
    // the releases are hosted, so moving them never strands installed copies.
    // The signature is checked here, so the domain is trusted for
    // availability only. The diagnostics build (common/diagnostics.h) has a
    // manifest of its own, so it's only ever updated to another diagnostics
    // build.
#ifdef PI_DIAGNOSTICS
    constexpr wchar_t kUpdateManifestUrl[] = L"https://tapcorrect.com/update-diagnostics.txt";
#else
    constexpr wchar_t kUpdateManifestUrl[] = L"https://tapcorrect.com/update.txt";
#endif
}
