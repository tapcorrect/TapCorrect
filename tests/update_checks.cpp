// The signed manifest an installed copy finds an update with
// (src/common/update_manifest), on the systems that read one: Windows and
// the Mac, each with its own cryptography.
#include "update_checks.h"

#include "../src/common/update_key.h"
#include "../src/common/update_manifest.h"
#include "test_support.h"

#include <cstring>
#include <string>

void RunUpdateChecks()
{
    using namespace UpdateManifest;
    Check(L"update: a later day", IsNewer("2026.11.3", "2026.11.2.1830"));
    Check(L"update: numbers, not text", IsNewer("2026.11.10", "2026.11.9"));
    Check(L"update: later the same day", IsNewer("2026.11.2.1830", "2026.11.2.905"));
    Check(L"update: an extra part", IsNewer("2026.11.2.1", "2026.11.2"));
    Check(L"update: not the same", !IsNewer("2026.11.2", "2026.11.2"));
    Check(L"update: not an older one", !IsNewer("2026.11.1", "2026.11.2"));

    // A throwaway key, used to sign the way the update manifest is signed.
    static const unsigned char key[] = { 0x45, 0x43, 0x53, 0x31, 0x20, 0x00, 0x00, 0x00, 0x1E, 0x74, 0x39, 0x65, 0x46, 0x81, 0x45, 0xC1, 0x7F, 0x34, 0xED, 0x86, 0xCB, 0xD5, 0x46, 0xAE, 0xE4, 0x35, 0xEB, 0xAA, 0x76, 0x40, 0x7A, 0xFF, 0xEA, 0xEA, 0x74, 0x3E, 0x1D, 0x62, 0x6A, 0x44, 0x29, 0xC1, 0x0E, 0x45, 0xF2, 0xCA, 0xF1, 0x88, 0xE8, 0xB1, 0x27, 0x86, 0x4B, 0xEF, 0x4B, 0x2C, 0xBD, 0x1C, 0x8A, 0xBC, 0x90, 0xDB, 0xAF, 0xF9, 0x44, 0x75, 0xDB, 0xF0, 0xE5, 0x43, 0xA6, 0x57 };
    std::string hash(64, '0');
    std::string signature = "b51d8914a6f14a67d4227695e8395691d4a077c4cdd773732761d545dd7057a94400445be5f70bbcb9473854ad406725ba19ea86e6e373cff4791154d764a4d1";
    auto parsed = Parse("2026.11.3.1200\nhttps://example.com/a.exe\n" + hash + "\n" + signature + "\n");
    Check(L"update: parsed", parsed.has_value() && parsed->signature.size() == 64);
    Check(L"update: http refused", !Parse("1\nhttp://example.com/a.exe\n" + hash + "\n" + signature + "\n"));
    Check(L"update: no signature refused", !Parse("1\nhttps://example.com/a.exe\n" + hash + "\n"));
    if (parsed)
    {
        Info signedInfo = *parsed;
        signedInfo.sha256 = "abcd";
        Check(L"update: signature accepted", VerifySignature(signedInfo, key, sizeof(key)));
        Info changed = signedInfo;
        changed.url = "https://example.com/b.exe";
        Check(L"update: changed URL refused", !VerifySignature(changed, key, sizeof(key)));
        changed = signedInfo;
        changed.version = "2026.11.4";
        Check(L"update: changed version refused", !VerifySignature(changed, key, sizeof(key)));
        Check(L"update: changed hash refused", !VerifySignature(*parsed, key, sizeof(key)));
        // Main and reserve key: signed by either one is enough, by neither
        // is not. The real keys stand in as "a key that didn't sign it".
        Check(L"update: signed by the second of two keys",
            VerifyWithAnyKey(signedInfo, { { kUpdatePublicKey, sizeof(kUpdatePublicKey) }, { key, sizeof(key) } }));
        Check(L"update: signed by the first of two keys",
            VerifyWithAnyKey(signedInfo, { { key, sizeof(key) }, { kUpdateReservePublicKey, sizeof(kUpdateReservePublicKey) } }));
        Check(L"update: signed by neither key refused",
            !VerifyWithAnyKey(signedInfo, { { kUpdatePublicKey, sizeof(kUpdatePublicKey) },
                { kUpdateReservePublicKey, sizeof(kUpdateReservePublicKey) } }));
        Check(L"update: the two real keys differ",
            std::memcmp(kUpdatePublicKey, kUpdateReservePublicKey, sizeof(kUpdatePublicKey)) != 0);
    }
    // Each build only takes its own channel's installers.
    auto named = [](const char *url) { Info info; info.url = url; return info; };
    const char *regular = "https://raw.githubusercontent.com/o/r/main/TapCorrect-Setup-2026.11.27.1423.exe";
    const char *diagnostics = "https://raw.githubusercontent.com/o/r/main/TapCorrect-Setup-2026.11.27.1423-diagnostics.exe";
    Check(L"update channel: regular build, regular installer", IsForChannel(named(regular), false));
    Check(L"update channel: regular build, diagnostics installer refused", !IsForChannel(named(diagnostics), false));
    Check(L"update channel: diagnostics build, diagnostics installer", IsForChannel(named(diagnostics), true));
    Check(L"update channel: diagnostics build, regular installer refused", !IsForChannel(named(regular), true));
    Check(L"update channel: the old file names", IsForChannel(named("https://x/PredictiveInput-Setup-2026.11.9.1933.exe"), false) &&
        IsForChannel(named("https://x/PredictiveInput-Setup-2026.11.9.1933-diagnostics.exe"), true));
    Check(L"update channel: case", !IsForChannel(named("https://x/TapCorrect-Setup-1-Diagnostics.EXE"), false) &&
        IsForChannel(named("https://x/TapCorrect-Setup-1-Diagnostics.EXE"), true));
    Check(L"update channel: diagnostics in a folder name only", !IsForChannel(named("https://x/diagnostics-x/TapCorrect-Setup-1.exe"), true));
    Check(L"update channel: a query doesn't count", !IsForChannel(named("https://x/TapCorrect-Setup-1.exe?-diagnostics.exe"), true));
    Check(L"update channel: not an exe", !IsForChannel(named("https://x/TapCorrect-Setup-1.zip"), false));
    Check(L"update: SHA-256", Sha256Hex("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Check(L"update for the Mac: its own file", IsForMac(named("https://x/TapCorrect-Mac-2026.12.31.1314.zip")));
    Check(L"update for the Mac: no installer for Windows", !IsForMac(named(regular)) && !IsForMac(named("https://x/TapCorrect-Setup-1.zip")));
    Check(L"update for the Mac: the name, not the folder or a query",
        !IsForMac(named("https://x/TapCorrect-Mac-1.zip/a.exe")) && !IsForMac(named("https://x/TapCorrect-Mac-1.exe?a.zip")));
    Check(L"update for Windows: nothing of the Mac's", !IsForChannel(named("https://x/TapCorrect-Mac-1.zip"), false));
}
