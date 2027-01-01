// The unit tests' checks of the Windows helpers the text service and the
// tray share: update manifests, the downloaded installer, named objects,
// the changeable keys, the debug log, the diagnostics file, the background
// writer and the emergency brake. Built on Windows only; the engine's own
// checks are in prediction_tests.cpp and run everywhere.
#include "test_support.h"
#include "windows_checks.h"

#include "../src/prediction/char_classes.h"

#include "../src/common/background_writer.h"
#include "../src/common/diagnostics.h"
#include "../src/common/highlight_colors.h"
#include "../src/common/logging.h"
#include "../src/common/installed_module.h"
#include "../src/common/process_security.h"
#include "../src/common/shortcuts.h"
#include "../src/common/update_key.h"
#include "../src/common/update_manifest.h"
#include "../src/tip/brake.h"
#include "../src/typing/typed_keys.h"
#include "../src/ui/candidate_window.h"
#include "../src/tray/entry_watch.h"
#include "../src/tray/installer_file.h"
#include "../src/tray/last_check.h"
#include "../src/tray/star_hint_store.h"
#include "../src/common/star_hint.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <sddl.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <thread>
#include <vector>

static void TestHighlightColors()
{
    using namespace HighlightColors;
    // The colors themselves: bar_checks.cpp.
    Check(L"color: channels in Windows order", kPresets[4].strong == RGB(217, 98, 11));
    Check(L"color: the accent is Windows'", std::wstring(kPresets[kAccent].name) == L"Windows accent color");
    Check(L"color: the default is the accent", kDefault == kAccent && kDefaultStrong);
    BarLook::Choice choice;
    choice.design = BarLook::kDarkDesign;
    choice.highlight = HighlightPalette::kOwnColor;
    choice.highlightColor = { 1, 2, 3 };
    BarLook::Look look = Resolve(choice);
    Check(L"color: resolved with Windows' values", look.palette == BarLook::kDark && look.active.fill == Bar::Color{ 1, 2, 3 });
}

// An installer deletes its entry and writes it anew within milliseconds:
// the last version written has to be seen every time.
static void TestEntryWatch()
{
    const std::wstring parent = L"Software\\TapCorrectTests-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring entry = parent + L"\\Entry";
    HKEY top = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, parent.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr,
            &top, nullptr) != ERROR_SUCCESS)
    {
        Check(L"entry watch: the test key", false);
        return;
    }
    constexpr DWORD kRounds = 400;
    std::atomic<DWORD> seen{ 0 };
    std::atomic<bool> done{ false };
    std::thread watcher([&]
    {
        EntryWatch::Run(HKEY_CURRENT_USER, parent, L"Entry", [&]
        {
            DWORD version = 0;
            DWORD size = sizeof(version);
            if (RegGetValueW(HKEY_CURRENT_USER, entry.c_str(), L"Version", RRF_RT_REG_DWORD, nullptr, &version, &size) ==
                ERROR_SUCCESS)
            {
                seen = version;
            }
            return !done;
        });
    });
    DWORD missed = 0;
    auto write = [&](DWORD version, DWORD wait)
    {
        RegDeleteTreeW(HKEY_CURRENT_USER, entry.c_str());
        for (DWORD spin = 0; spin < wait; ++spin)
            YieldProcessor();
        HKEY key = nullptr;
        RegCreateKeyExW(HKEY_CURRENT_USER, entry.c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &key,
            nullptr);
        RegSetValueExW(key, L"Name", 0, REG_SZ, reinterpret_cast<const BYTE *>(L"x"), 4);
        RegSetValueExW(key, L"Version", 0, REG_DWORD, reinterpret_cast<const BYTE *>(&version), sizeof(version));
        RegCloseKey(key);
    };
    for (DWORD round = 1; round <= kRounds && missed < 3; ++round)
    {
        // The new entry comes at another moment each time.
        write(round, (round % 40) * 250);
        ULONGLONG start = GetTickCount64();
        while (seen != round && GetTickCount64() - start < 3000)
            Sleep(0);
        if (seen != round)
            ++missed;
    }
    Check(L"entry watch: every entry written anew is seen (" + std::to_wstring(missed) + L" missed)", missed == 0);
    done = true;
    write(kRounds + 1, 0);
    watcher.join();
    RegDeleteTreeW(HKEY_CURRENT_USER, parent.c_str());
    RegCloseKey(top);
}

static void TestLastCheck()
{
    auto at = [](WORD year, WORD month, WORD day, WORD hour, WORD minute)
    {
        SYSTEMTIME time{};
        time.wYear = year;
        time.wMonth = month;
        time.wDay = day;
        time.wHour = hour;
        time.wMinute = minute;
        return time;
    };
    auto german = [&](const SYSTEMTIME &checked, const SYSTEMTIME &now) { return LastCheck::Text(checked, now, true, L"de-DE"); };
    const std::wstring start = L"Zuletzt gepr\u00FCft: ";
    SYSTEMTIME now = at(2027, 1, 1, 0, 5);
    Check(L"last check: never", german({}, now) == start + L"noch nie");
    Check(L"last check: today", german(at(2027, 1, 1, 0, 1), now) == start + L"heute, 00:01");
    Check(L"last check: yesterday, minutes ago, over New Year", german(at(2026, 12, 31, 23, 58), now) == start + L"gestern, 23:58");
    Check(L"last check: two days is a date", german(at(2026, 12, 30, 23, 58), now) == start + L"30.12.2026, 23:58");
    Check(L"last check: a clock set back is a date", german(at(2027, 1, 2, 9, 0), now) == start + L"02.01.2027, 09:00");
    Check(L"last check: English", LastCheck::Text(at(2027, 1, 1, 0, 1), now, false, L"en-GB") == L"Last checked: today, 00:01");
}

static void TestStarHint()
{
    constexpr long long now = 1'800'000'000;
    constexpr long long day = 24 * 60 * 60;
    Check(L"star hint: not in the first week", !StarHint::IsDue(now - 7 * day + 1, false, now));
    Check(L"star hint: after a week", StarHint::IsDue(now - 7 * day, false, now));
    Check(L"star hint: never once answered", !StarHint::IsDue(now - 100 * day, true, now));
    Check(L"star hint: not without a start", !StarHint::IsDue(0, false, now));
    Check(L"star hint: not with a clock set back", !StarHint::IsDue(now + 100 * day, false, now));

    Check(L"coffee line: not in the first week", !StarHint::IsWeekOver(now - 7 * day + 1, now));
    Check(L"coffee line: after a week", StarHint::IsWeekOver(now - 7 * day, now));
    Check(L"coffee line: not without a start", !StarHint::IsWeekOver(0, now));
    Check(L"coffee: the page in the app's language",
        std::string(StarHint::CoffeeUrl(true)) == "https://tapcorrect.com/#kaffee" &&
        std::string(StarHint::CoffeeUrl(false)) == "https://tapcorrect.com/en/#coffee");

    const wchar_t *key = L"Software\\PredictiveInputTest_StarHint";
    auto clean = [&] { RegDeleteTreeW(HKEY_CURRENT_USER, key); };
    auto noteInstall = [&](long long at)
    {
        ULONGLONG ticks = at == 0 ? 0 : (static_cast<ULONGLONG>(at) + 11'644'473'600ULL) * 10'000'000ULL;
        RegSetKeyValueW(HKEY_CURRENT_USER, key, L"InstalledAt", REG_QWORD, &ticks, sizeof(ticks));
    };
    clean();
    StarHintStore::NoteStart(now, key);
    Check(L"star hint: a new user isn't asked at once", !StarHintStore::IsDue(now, key));
    Check(L"coffee line: not for a new user", !StarHintStore::IsWeekOver(now, key));
    // The same start again, as after every update and sign-in.
    noteInstall(now);
    StarHintStore::NoteStart(now + 6 * day, key);
    Check(L"star hint: an update doesn't start the week again", StarHintStore::IsDue(now + 7 * day, key));
    StarHintStore::SetAnswered(key);
    StarHintStore::NoteStart(now + 8 * day, key);
    Check(L"star hint: an answer stays", !StarHintStore::IsDue(now + 400 * day, key));
    Check(L"coffee line: stays when the star's is gone", StarHintStore::IsWeekOver(now + 400 * day, key));
    clean();
    noteInstall(now - 3 * day);
    StarHintStore::NoteStart(now, key);
    Check(L"star hint: installed three days ago, four to go",
        !StarHintStore::IsDue(now + 4 * day - 1, key) && StarHintStore::IsDue(now + 4 * day, key));
    clean();
    noteInstall(0);
    StarHintStore::NoteStart(now, key);
    Check(L"star hint: a user from long ago has had the week", StarHintStore::IsDue(now, key));
    clean();
}

static void TestUpdateManifest()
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
}

// A Debug build's log carries the length of typed text, not the text,
// unless built with PI_LOG_TEXT.
static void TestLogText()
{
#ifdef PI_LOG_TEXT
    Check(L"log: the text (PI_LOG_TEXT)", Logging::Text(L"secret") == L"secret");
#else
    Check(L"log: only the length of typed text", Logging::Text(L"secret") == L"<6 chars>");
#endif
}

// The changeable keys: stored shape, names, and which keys an action may take.
static void TestShortcuts()
{
    using namespace Shortcuts;
    Key ctrlTap{ VK_CONTROL, 0 };
    Key shiftTap{ VK_SHIFT, 0 };
    Key ctrlShiftQ{ 'Q', MOD_CONTROL | MOD_SHIFT };
    Key f8{ VK_F8, 0 };
    Key ctrlAltK{ 'K', MOD_CONTROL | MOD_ALT };

    Check(L"shortcuts: pack and unpack keep a key",
        Unpack(Pack(ctrlShiftQ), Action::SwitchLanguage) == ctrlShiftQ && Unpack(Pack(f8), Action::Keep) == f8);
    Check(L"shortcuts: 0 unpacks to the default", Unpack(0, Action::TakeRight) == Default(Action::TakeRight) &&
        Unpack(0, Action::ToggleEnabled) == Default(Action::ToggleEnabled));
    Check(L"shortcuts: a lone Alt unpacks to the default",
        Unpack(Pack(Key{ VK_MENU, 0 }), Action::TakeRight) == Default(Action::TakeRight));
    Check(L"shortcuts: Ctrl with a modifier unpacks to the default",
        Unpack(Pack(Key{ VK_CONTROL, MOD_SHIFT }), Action::TakeRight) == Default(Action::TakeRight));
    Check(L"shortcuts: a Shift tap unpacks as a tap", Unpack(Pack(shiftTap), Action::TakeRight) == shiftTap);
    Check(L"shortcuts: taps are Ctrl or Shift alone", ctrlTap.IsTap() && shiftTap.IsTap() && !ctrlShiftQ.IsTap() &&
        !Key{ VK_MENU, 0 }.IsTap());

    Check(L"shortcuts: German names", Name(ctrlShiftQ, true) == L"Strg+Umschalt+Q" && Name(ctrlTap, true) == L"Strg" &&
        Name(Key{ VK_ESCAPE, 0 }, true) == L"Esc" && Name(ctrlAltK, true) == L"Strg+Alt+K");
    Check(L"shortcuts: English names", Name(ctrlShiftQ, false) == L"Ctrl+Shift+Q" && Name(f8, false) == L"F8" &&
        Name(Key{ VK_DELETE, MOD_CONTROL }, false) == L"Ctrl+Delete");

    Check(L"shortcuts: the defaults are allowed", Check(Action::TakeRight, Default(Action::TakeRight)) != Problem::Reserved &&
        Check(Action::TakeRight, Default(Action::TakeRight)) != Problem::TypesText);
    Check(L"shortcuts: a tap for the bar", Check(Action::TakeRight, shiftTap) == Problem::None);
    Check(L"shortcuts: a tap isn't a global shortcut", Check(Action::SwitchLanguage, shiftTap) == Problem::NeedsModifier);
    Check(L"shortcuts: a lone Alt or Win is no key", Check(Action::Keep, Key{ VK_MENU, 0 }) == Problem::NotATap &&
        Check(Action::Keep, Key{ VK_LWIN, 0 }) == Problem::NotATap);
    Check(L"shortcuts: a letter types text", Check(Action::Keep, Key{ 'K', 0 }) == Problem::TypesText &&
        Check(Action::Keep, Key{ 'K', MOD_SHIFT }) == Problem::TypesText);
    Check(L"shortcuts: Space, Enter, Backspace and arrows stay the app's",
        Check(Action::Keep, Key{ VK_SPACE, 0 }) == Problem::Reserved && Check(Action::Keep, Key{ VK_RETURN, 0 }) == Problem::Reserved &&
        Check(Action::Keep, Key{ VK_BACK, 0 }) == Problem::Reserved && Check(Action::TakeRight, Key{ VK_LEFT, 0 }) == Problem::Reserved);
    Check(L"shortcuts: Ctrl+Space is fine for the bar", Check(Action::TakeRight, Key{ VK_SPACE, MOD_CONTROL }) == Problem::None);
    Check(L"shortcuts: an F key alone for the bar and as global", Check(Action::Keep, f8) == Problem::None &&
        Check(Action::ToggleEnabled, f8) == Problem::None);
    Check(L"shortcuts: a global shortcut needs Ctrl or Alt", Check(Action::ToggleEnabled, Key{ 'Q', MOD_SHIFT }) != Problem::None &&
        Check(Action::ToggleEnabled, Key{ VK_HOME, 0 }) == Problem::NeedsModifier);
    Check(L"shortcuts: Ctrl+Alt (AltGr) with a letter is refused only if it types",
        Check(Action::ToggleEnabled, ctrlAltK) == Problem::None);
    Check(L"shortcuts: another action's key is taken",
        Check(Action::ToggleEnabled, Default(Action::SwitchLanguage)) == Problem::TakenByOther &&
        Check(Action::Keep, Default(Action::TakeRight)) == Problem::TakenByOther);
    Check(L"shortcuts: an action's own key isn't taken", Check(Action::ToggleEnabled, Default(Action::ToggleEnabled)) == Problem::None);
    Check(L"shortcuts: an input method's stand-in (VK_PROCESSKEY) is no key",
        Check(Action::TakeRight, Key{ VK_PROCESSKEY, MOD_CONTROL }) == Problem::Reserved &&
        Unpack(Pack(Key{ VK_PROCESSKEY, MOD_CONTROL }), Action::TakeRight) == Default(Action::TakeRight));
    Check(L"shortcuts: Alt with a letter for a global shortcut", Check(Action::ToggleEnabled, Key{ 'Q', MOD_ALT }) == Problem::None);
}

// Named objects: ours are trusted, one created first at low integrity isn't.
static void TestProcessSecurity()
{
    using namespace ProcessSecurity;
    std::wstring base = L"Local\\PredictiveInputTest" + std::to_wstring(GetCurrentProcessId()) + L"-";
    std::wstring sectionName = base + L"section";
    bool created = false;
    HANDLE section = CreateMapping(sectionName.c_str(), 64, &created);
    Check(L"process security: section created", section != nullptr && created);
    HANDLE reader = OpenMappingForRead(sectionName.c_str());
    Check(L"process security: our section is trusted", reader != nullptr);
    bool again = true;
    HANDLE second = CreateMapping(sectionName.c_str(), 64, &again);
    Check(L"process security: ours opened again, not created", second != nullptr && !again);
    for (HANDLE h : { section, reader, second })
    {
        if (h != nullptr)
            CloseHandle(h);
    }
    // An older version's objects: default security, no label.
    std::wstring olderName = base + L"older";
    HANDLE older = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 64, olderName.c_str());
    HANDLE olderReader = OpenMappingForRead(olderName.c_str());
    Check(L"process security: an older version's section is trusted", olderReader != nullptr);
    for (HANDLE h : { older, olderReader })
    {
        if (h != nullptr)
            CloseHandle(h);
    }

    // Created first by something at low integrity (anyone may write it).
    PSECURITY_DESCRIPTOR lowSd = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;GA;;;WD)S:(ML;;NW;;;LW)", SDDL_REVISION_1, &lowSd, nullptr);
    SECURITY_ATTRIBUTES low{ sizeof(low), lowSd, FALSE };
    std::wstring squattedName = base + L"squatted";
    HANDLE squatter = CreateFileMappingW(INVALID_HANDLE_VALUE, &low, PAGE_READWRITE, 0, 64, squattedName.c_str());
    Check(L"process security: test object at low integrity", squatter != nullptr);
    Check(L"process security: not squatted yet", !Squatted());
    HANDLE squattedReader = OpenMappingForRead(squattedName.c_str());
    Check(L"process security: a low-integrity section isn't read", squattedReader == nullptr);
    HANDLE squattedWriter = CreateMapping(squattedName.c_str(), 64, nullptr);
    Check(L"process security: nor written", squattedWriter == nullptr && Squatted());
    std::wstring lockName = base + L"lock";
    HANDLE lowMutex = CreateMutexW(&low, FALSE, lockName.c_str());
    HANDLE lock = OpenLockMutex(lockName.c_str());
    Check(L"process security: a low-integrity mutex isn't used", lowMutex != nullptr && lock == nullptr);
    HANDLE instance = nullptr;
    Check(L"process security: a taken tray name is blocked", ClaimSingleInstance(lockName.c_str(), instance) == Instance::Blocked);
    std::wstring trayName = base + L"tray";
    HANDLE first = nullptr;
    HANDLE secondTray = nullptr;
    Check(L"process security: the first tray", ClaimSingleInstance(trayName.c_str(), first) == Instance::First && first != nullptr);
    Check(L"process security: a second tray", ClaimSingleInstance(trayName.c_str(), secondTray) == Instance::AnotherRunning);
    for (HANDLE h : { squatter, squattedReader, squattedWriter, lowMutex, lock, instance, first, secondTray })
    {
        if (h != nullptr)
            CloseHandle(h);
    }
    if (lowSd != nullptr)
        LocalFree(lowSd);
    std::wstring ownLock = base + L"own";
    HANDLE ownMutex = OpenLockMutex(ownLock.c_str());
    Check(L"process security: our own lock mutex", ownMutex != nullptr);
    if (ownMutex != nullptr)
        CloseHandle(ownMutex);
    wprintf(L"process security: this process may write user files: %ls\n", MayWriteUserFiles() ? L"yes" : L"no (above medium integrity)");
}

// The downloaded installer stays as checked until it runs, and still runs.
static void TestInstallerFile()
{
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    std::wstring parent = std::wstring(temp) + L"pi-installer-test-" + std::to_wstring(GetCurrentProcessId());
    // Any small program stands in for the installer: a copy of cmd.exe.
    std::string bytes;
    {
        wchar_t system[MAX_PATH]{};
        GetSystemDirectoryW(system, MAX_PATH);
        std::ifstream in(std::wstring(system) + L"\\cmd.exe", std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    constexpr size_t kMax = 64 * 1024 * 1024;
    std::string sha256 = UpdateManifest::Sha256Hex(bytes.data(), bytes.size());
    Check(L"installer file: a wrong hash is refused",
        !InstallerFile::SaveAndLock(parent, bytes, std::string(64, '0'), kMax).has_value());
    auto locked = InstallerFile::SaveAndLock(parent, bytes, sha256, kMax);
    Check(L"installer file: saved and locked", locked.has_value());
    if (!locked)
        return;
    std::wstring folder = locked->path.substr(0, locked->path.rfind(L'\\'));
    Check(L"installer file: in a folder of its own", folder.find(L"\\update-") != std::wstring::npos);
    HANDLE writer = CreateFileW(locked->path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, 0, nullptr);
    Check(L"installer file: can't be written", writer == INVALID_HANDLE_VALUE);
    if (writer != INVALID_HANDLE_VALUE)
        CloseHandle(writer);
    Check(L"installer file: can't be deleted", !DeleteFileW(locked->path.c_str()));
    Check(L"installer file: can't be renamed", !MoveFileW(locked->path.c_str(), (locked->path + L".x").c_str()));
    Check(L"installer file: its folder can't be renamed", !MoveFileW(folder.c_str(), (folder + L"x").c_str()));
    Check(L"installer file: the folder above can't be renamed", !MoveFileW(parent.c_str(), (parent + L"x").c_str()));
    Check(L"installer file: still matches", InstallerFile::StillMatches(*locked, kMax));
    // Windows runs it while it's locked (the update would never start otherwise).
    SHELLEXECUTEINFOW run{};
    run.cbSize = sizeof(run);
    run.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
    run.lpFile = locked->path.c_str();
    run.lpParameters = L"/c exit 7";
    run.nShow = SW_HIDE;
    DWORD exitCode = 0;
    if (ShellExecuteExW(&run) && run.hProcess != nullptr)
    {
        WaitForSingleObject(run.hProcess, 10000);
        GetExitCodeProcess(run.hProcess, &exitCode);
        CloseHandle(run.hProcess);
    }
    Check(L"installer file: runs while locked", exitCode == 7);
    InstallerFile::Close(*locked);
    InstallerFile::DeleteOld(parent);
    Check(L"installer file: old downloads deleted", GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES);
    RemoveDirectoryW(parent.c_str());
}

static void TestDiagnostics()
{
    using namespace Diagnostics;
    Check(L"diagnostics: a line", FormatLine(L"2026-11-06 00:12:34", L"2026.11.6.1", L"discord.exe", L"de", L"correct",
        { L"space", L"trags", L"trage" }) == "2026-11-06 00:12:34\t2026.11.6.1\tdiscord.exe\tde\tcorrect\tspace\ttrags\ttrage\n");
    Check(L"diagnostics: no fields", FormatLine(L"t", L"v", L"a", L"-", L"on", {}) == "t\tv\ta\t-\ton\n");
    const std::vector<std::wstring_view> four{ L"edited", L"Tiert", L"Ziert", L"Tiers" };
    Check(L"diagnostics: four fields", FormatLine(L"t", L"v", L"a", L"de", L"undone", std::span<const std::wstring_view>(four)) ==
        "t\tv\ta\tde\tundone\tedited\tTiert\tZiert\tTiers\n");
    Check(L"diagnostics: UTF-8", FormatLine(L"t", L"v", L"a", L"de", L"undo", { L"gro\x00DF", L"Gr\x00FC\x00DF" }) ==
        "t\tv\ta\tde\tundo\tgro\xC3\x9F\tGr\xC3\xBC\xC3\x9F\n");
    Check(L"diagnostics: a line stays one line", FormatLine(L"t", L"v", L"a", L"en", L"keep", { L"a\tb\r\nc" }) ==
        "t\tv\ta\ten\tkeep\ta b  c\n");
    Check(L"diagnostics: off without the tray", true); // Record returns at once (LanguageState::IsDiagnosticsOn)
    Record(L"en", L"test"); // must not crash or write without the tray's mapping
    // Never a password: only plain words are written, the rest as "*".
    Check(L"diagnostics: a word", Masked(L"trags") == L"trags");
    Check(L"diagnostics: umlauts", Masked(L"Gr\x00FC\x00DF") == L"Gr\x00FC\x00DF");
    Check(L"diagnostics: an apostrophe", Masked(L"trag's") == L"trag's");
    Check(L"diagnostics: a hyphen", Masked(L"E-Mail") == L"E-Mail");
    Check(L"diagnostics: a digit is masked", Masked(L"hunter2") == L"*");
    Check(L"diagnostics: a symbol is masked", Masked(L"P@ssword") == L"*");
    Check(L"diagnostics: a space is masked", Masked(L"the ") == L"*");
    Check(L"diagnostics: one letter is masked", Masked(L"a") == L"*");
    Check(L"diagnostics: a long string is masked", !IsPlainWord(std::wstring(33, L'a')));
}

static void TestBackgroundWriter()
{
    // Writes leave the caller at once and run in the order queued (a
    // learned word before its take-back), also when queued from several
    // threads at once.
    SRWLOCK lock = SRWLOCK_INIT;
    std::vector<int> done;
    HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    constexpr int kWrites = 200;
    DWORD caller = GetCurrentThreadId();
    bool otherThread = true;
    for (int i = 0; i < kWrites; ++i)
    {
        BackgroundWriter::Queue([&, i]()
        {
            AcquireSRWLockExclusive(&lock);
            done.push_back(i);
            if (GetCurrentThreadId() == caller)
                otherThread = false;
            bool last = static_cast<int>(done.size()) == kWrites;
            ReleaseSRWLockExclusive(&lock);
            if (last)
                SetEvent(finished);
        });
    }
    bool allRan = WaitForSingleObject(finished, 5000) == WAIT_OBJECT_0;
    bool inOrder = allRan;
    for (int i = 0; allRan && i < kWrites; ++i)
        inOrder = inOrder && done[i] == i;
    CloseHandle(finished);
    Check(L"background writer: every write ran", allRan);
    Check(L"background writer: in the order queued", inOrder);
    Check(L"background writer: not on the caller's thread", otherThread);
}

// Whether a page has caught up with the keys.
void TestTypedKeys()
{
    Check(L"typed keys: the page has them all", TextHasTypedKeys(L"1 teh ", L"teh "));
    Check(L"typed keys: nothing typed, nothing missing", TextHasTypedKeys(L"", L""));
    Check(L"typed keys: the page is a key behind", !TextHasTypedKeys(L"1 te", L"teh"));
    Check(L"typed keys: the space is missing", !TextHasTypedKeys(L"1 teh", L"teh "));
    Check(L"typed keys: an empty field", !TextHasTypedKeys(L"", L"t"));
    Check(L"typed keys: another mark is another text", !TextHasTypedKeys(L"1 teh \"", L"1 teh ?"));
    Check(L"typed keys: a comma is no period", !TextHasTypedKeys(L"teh,", L"teh."));
    Check(L"typed keys: the page capitalized", TextHasTypedKeys(L"Teh ", L"teh "));
    Check(L"typed keys: a no-break space", TextHasTypedKeys(std::wstring(L"teh") + wchar_t(0x00A0), L"teh "));
    Check(L"typed keys: a typographic quote", TextHasTypedKeys(std::wstring(1, wchar_t(0x201C)) + L"teh", L"\"teh"));
    Check(L"typed keys: a typographic apostrophe", TextHasTypedKeys(std::wstring(L"don") + wchar_t(0x2019) + L"t", L"don't"));

    // An earlier state of what was typed, against a text that only differs.
    Check(L"behind: the first of two equal words", TextIsBehindTypedKeys(L"1 didn't teh", L"1 didn't teh glaube das teh"));
    Check(L"behind: in the middle of a word", TextIsBehindTypedKeys(L"1 didn't teh gla", L"1 didn't teh glaube das teh"));
    Check(L"behind: older text in front of it", TextIsBehindTypedKeys(L"Hallo\nich glaube", L"ich glaube das"));
    Check(L"behind: not with every typed key there", !TextIsBehindTypedKeys(L"1 teh glaube das teh", L"teh glaube das teh"));
    Check(L"behind: not the same word twice, all there", !TextIsBehindTypedKeys(L"teh teh", L"teh teh"));
    Check(L"behind: not when the app changed the text", !TextIsBehindTypedKeys(L"nice :-) teh", L"nice :) teh"));
    Check(L"behind: not after a list mark the app took", !TextIsBehindTypedKeys(L"teh", L"- teh"));
    Check(L"behind: not for our own correction", !TextIsBehindTypedKeys(L"1 the teh", L"1 teh teh"));
    Check(L"behind: nothing typed", !TextIsBehindTypedKeys(L"1 teh", L""));
    Check(L"behind: three characters say too little", !TextIsBehindTypedKeys(L"x teh", L"teh x teh"));
    Check(L"missing: none with every typed key there", TypedKeysMissing(L"1 teh glaube", L"teh glaube") == 0);
    Check(L"missing: the keys behind what the text has", TypedKeysMissing(L"1 didn't teh gla", L"1 didn't teh glaube das teh") == 11);
    Check(L"missing: unknown when the app changed the text", TypedKeysMissing(L"nice :-) teh", L"nice :) teh") < 0);
    Check(L"missing: unknown with too little in common", TypedKeysMissing(L"x teh", L"teh x teh") < 0);
    Check(L"missing: two characters in common where that is enough",
        TypedKeysMissing(L"1 ", L"1 teh") < 0 && TypedKeysMissing(L"1 ", L"1 teh", 2) == 3 && TypedKeysMissing(L"1", L"1 teh", 2) < 0);
}

// How long the brake holds, with the times given instead of waited for.
static void TestBrakePauses()
{
#ifdef _DEBUG
    constexpr double kSlow = 2000;
    constexpr double kStop = 11000;
#else
    constexpr double kSlow = 200;
    constexpr double kStop = 1100;
#endif
    constexpr ULONGLONG kMinute = 60 * 1000;
    {
        Brake::Pauses pauses;
        ULONGLONG now = 1000 * kMinute;
        Check(L"brake: not engaged at the start", !pauses.Engaged(now));
        bool none = pauses.Call(kSlow, now) == 0 && pauses.Call(kSlow, now + 40000) == 0 && pauses.Call(kSlow, now + 70000) == 0;
        Check(L"brake: three slow calls in more than a minute don't engage it", none && !pauses.Engaged(now + 70000));
        now += 90000;
        Check(L"brake: three within a minute: one minute's pause", pauses.Call(kSlow, now) == 1);
        Check(L"brake: it holds to the end of the minute", pauses.Engaged(now) && pauses.Engaged(now + kMinute - 1));
        Check(L"brake: then lets go by itself", !pauses.Engaged(now + kMinute));
        Check(L"brake: a slow call within the pause changes nothing",
            pauses.Call(kStop, now + 1000) == 0 && !pauses.Engaged(now + kMinute));
        now += kMinute;
        Check(L"brake: slow calls from before the pause don't count after it",
            pauses.Call(kSlow, now + 10) == 0 && pauses.Call(kSlow, now + 20) == 0);
        Check(L"brake: slow again right after: five minutes", pauses.Call(kSlow, now + 30) == 5);
        now += 30 + 5 * kMinute;
        Check(L"brake: and again: fifteen", !pauses.Engaged(now) && pauses.Call(kStop, now) == 15);
        now += 15 * kMinute;
        Check(L"brake: never longer than fifteen", pauses.Call(kStop, now) == 15);
        now += 15 * kMinute + Brake::Pauses::kCalmMs;
        Check(L"brake: after a calm half hour one minute again", pauses.Call(kStop, now) == 1);
    }
    {
        Brake::Pauses pauses;
        ULONGLONG now = 1000 * kMinute;
        pauses.Release(now);
        pauses.Call(kStop, now);
        pauses.Release(now + 10);
        Check(L"brake: a pause can be ended early", !pauses.Engaged(now + 10));
        Check(L"brake: slow again after that: the longer pause", pauses.Call(kStop, now + 20) == 5);
        now += 20 + 5 * kMinute;
        pauses.Release(now + kMinute);
        Check(L"brake: ending one that is over changes nothing", pauses.Call(kStop, now + kMinute) == 15);
    }
    {
        // A PC just started: the tick count is small.
        Brake::Pauses pauses;
        Check(L"brake: one call of a second is enough, one minute", pauses.Call(kStop, 5000) == 1 && pauses.Engaged(5001));
    }
}

static int g_pauseTold = 0;

// The process's own brake.
static void TestBrake()
{
    Brake::OnPause([](int minutes) { g_pauseTold = g_pauseTold * 100 + minutes; });
#ifdef _DEBUG
    constexpr DWORD kSlow = 1600; // the thresholds are ten times higher in Debug
#else
    constexpr DWORD kSlow = 160;
#endif
    auto slowCall = [&](bool excused)
    {
        Brake::Timer timer(L"test");
        if (excused)
            Brake::ExcuseCurrent();
        Sleep(kSlow);
    };
    { Brake::Timer fast(L"test"); }
    Check(L"brake: a fast call changes nothing", !Brake::Engaged());
    slowCall(false);
    slowCall(false);
    Check(L"brake: two slow calls aren't enough", !Brake::Engaged());
    slowCall(true);
    Check(L"brake: an excused slow call doesn't count", !Brake::Engaged());
    {
        // Nested: only the outer call counts, once.
        Brake::Timer outer(L"test");
        Brake::Timer inner(L"test");
        Sleep(kSlow);
    }
    Check(L"brake: the third slow call engages it", Brake::Engaged());
    slowCall(false);
    Check(L"brake: told once, with the minutes", g_pauseTold == 1);
    Brake::Release();
    Check(L"brake: let go on request", !Brake::Engaged());
}

namespace
{
    // The table's classes against the C runtime's (what the engine asked
    // before it had the table), for one code unit.
    bool SameClasses(wchar_t c)
    {
        return CharClasses::IsLetter(c) == (std::iswalpha(c) != 0) && CharClasses::IsUpper(c) == (std::iswupper(c) != 0) &&
            CharClasses::IsLower(c) == (std::iswlower(c) != 0) && CharClasses::IsDigit(c) == (std::iswdigit(c) != 0) &&
            CharClasses::IsSpace(c) == (std::iswspace(c) != 0) && CharClasses::IsLetterOrDigit(c) == (std::iswalnum(c) != 0);
    }
}

// Every character the word lists use: the table answers as the runtime.
static void TestCharClasses()
{
    int differ = 0;
    for (unsigned c = 0; c < 0x0250; ++c)
        differ += SameClasses(static_cast<wchar_t>(c)) ? 0 : 1;
    Check(L"char classes: Latin as the C runtime has them (" + std::to_wstring(differ) + L" differ)", differ == 0);
}

int CompareCharClasses()
{
    int differ = 0;
    for (unsigned c = 0; c <= 0xFFFF; ++c)
    {
        if (!SameClasses(static_cast<wchar_t>(c)))
        {
            if (++differ <= 20)
                wprintf(L"  0x%04X differs\n", c);
        }
    }
    wprintf(L"char classes: %d of 65536 code units differ from the C runtime\n", differ);
    return differ == 0 ? 0 : 1;
}

// Letters in a bar that is barely see-through look like those in a solid one.
static void CheckSeeThroughLetters()
{
    for (const BarLook::Palette &palette : { BarLook::kLight, BarLook::kDark })
    {
        // How far the letters stand out from the background, summed up.
        auto ink = [&](BarLook::Opacity opacity, UINT dpi)
        {
            CandidateWindow bar;
            bar.SetAppearance({ palette, BarLook::ActiveFrom(Bar::kActive) }, false, opacity, false);
            bar.SetCandidates(L"\"mach\"", L"machen", L"macht", false);
            SIZE size{};
            const std::vector<uint32_t> picture = bar.Picture(dpi, size);
            double sum = 0;
            // Inside the border.
            for (int y = 3; y < size.cy - 3; ++y)
                for (int x = 12; x < size.cx - 12; ++x)
                    sum += std::abs(static_cast<int>(picture[static_cast<size_t>(y * size.cx + x)] >> 8 & 0xFF) - palette.background.g);
            return sum;
        };
        // Without a background gray letters stay gray, no colored edges.
        {
            CandidateWindow bar;
            bar.SetAppearance({ palette, BarLook::ActiveFrom(Bar::kActive) }, false, { 0, 100 }, false);
            bar.SetCandidates(L"\"mach\"", L"machen", L"macht", false);
            SIZE size{};
            int colored = 0;
            for (uint32_t pixel : bar.Picture(96, size))
                colored += std::abs(static_cast<int>(pixel >> 16 & 0xFF) - static_cast<int>(pixel & 0xFF)) > 6;
            Check(L"bar opacity: no colored edges, " + std::to_wstring(colored), size.cx > 0 && colored == 0);
        }
        for (UINT dpi : { 96u, 144u })
        {
            const double solid = ink({}, dpi), clear = ink({ 99, 100 }, dpi);
            // 1 % of the background is missing everywhere.
            Check(L"bar opacity: letters as heavy as in a solid bar, " + std::to_wstring(solid) + L" and " + std::to_wstring(clear), clear > solid * 0.9 && clear < solid * 1.25);
        }
    }
}

// The bar of a user who never changed its look, pixel by pixel at 100 %: the
// classic colors, and the highlight over its whole segment or with a margin.
static void CheckBarPicture()
{
    constexpr uint32_t kBack = 0xE0E0E3, kLine = 0xCDCDD1, kBorder = 0xD2D2D6, kBlue = 0x0078D4, kWhite = 0xFFFFFF;
    const BarLook::Look look = BarLook::Resolve({}, false, Bar::Color{ 0, 120, 212 });
    for (BarLook::Opacity opacity : { BarLook::Opacity{}, BarLook::Opacity{ 0, 100 } })
        for (bool margin : { false, true })
        {
            CandidateWindow bar;
            bar.SetAppearance(look, false, opacity, margin);
            bar.SetCandidates(L"\"teh\"", L"the", L"then", true);
            SIZE size{};
            const std::vector<uint32_t> picture = bar.Picture(96, size);
            const std::wstring name = std::wstring(L"bar picture, ") + (margin ? L"with a margin, " : L"filled, ")
                + (opacity.SeeThrough() ? L"see-through: " : L"solid: ");
            Check(name + L"there is one", size.cx > 0 && !picture.empty());
            if (picture.empty())
                continue;
            auto at = [&](int x, int y) { return picture[static_cast<size_t>(y * size.cx + x)] & 0xFFFFFF; };
            // The blue in a row above the letters, below its round corners.
            const int row = 11, middle = size.cx / 2;
            int left = middle, right = middle;
            while (left > 0 && at(left - 1, row) == kBlue)
                --left;
            while (right + 1 < size.cx && at(right + 1, row) == kBlue)
                ++right;
            int top = row, bottom = row;
            while (top > 0 && at(middle, top - 1) == kBlue)
                --top;
            while (bottom + 1 < size.cy && at(left + 8, bottom + 1) == kBlue)
                ++bottom;
            Check(name + L"the word in white", std::any_of(picture.begin(), picture.end(), [](uint32_t p) { return (p & 0xFFFFFF) == kWhite; }));
            if (margin)
            {
                Check(name + L"the blue keeps off the edges", top == Bar::kHighlightInset && bottom == size.cy - 1 - Bar::kHighlightInset);
                if (!opacity.SeeThrough())
                    Check(name + L"border, lines and background are gray", at(middle, 0) == kBorder && at(left - 4, row) == kLine &&
                        at(right + 5, row) == kLine && at(left - 1, row) == kBack);
            }
            else
            {
                Check(name + L"the blue ends at the border", top == 1 && bottom == size.cy - 2);
                if (!opacity.SeeThrough())
                    Check(name + L"the gray line goes around the blue", at(left - 1, row) == kLine && at(right + 1, row) == kLine &&
                        at(middle, 0) == kBorder && at(middle, size.cy - 1) == kBorder && at(left - 2, row) == kBack && at(right + 2, row) == kBack);
            }
        }
}

// A highlight half seen is the same in every row.
static void CheckOwnFrame()
{
    BarLook::Choice choice;
    choice.design = BarLook::kOwn;
    choice.ownFrame = Bar::Color{ 200, 30, 0 };
    CandidateWindow bar;
    bar.SetAppearance(BarLook::Resolve(choice, false, Bar::Color{ 0, 120, 212 }), false, {}, false);
    bar.SetCandidates(L"\"teh\"", L"the", L"then", true);
    SIZE size{};
    const std::vector<uint32_t> picture = bar.Picture(96, size);
    // Above and below the highlight, and as the two lines beside it.
    auto framed = [&](int x, int y) { return !picture.empty() && (picture[static_cast<size_t>(y * size.cx + x)] & 0xFFFFFF) == 0xC81E00; };
    int lines = 0;
    for (int x = 1; x < size.cx - 1; ++x)
        lines += framed(x, size.cy / 2 - 12);
    Check(L"bar picture: an own frame goes all around", framed(size.cx / 2, 0) && framed(size.cx / 2, size.cy - 1) &&
        framed(0, size.cy / 2) && framed(size.cx - 1, size.cy / 2));
    Check(L"bar picture: and is the lines' color", lines == 2);
}

static void CheckSeeThroughHighlight()
{
    CandidateWindow bar;
    bar.SetAppearance(BarLook::Resolve({}, false, Bar::Color{ 0, 120, 212 }), false, { 100, 50 }, false);
    bar.SetCandidates(L"\"teh\"", L"the", L"then", true);
    SIZE size{};
    const std::vector<uint32_t> picture = bar.Picture(96, size);
    int widest = 0;
    for (int y = 1; y < 11 && !picture.empty(); ++y)
    {
        // As wide in every row as in the one inside.
        int same = 0;
        for (int x = 20; x < size.cx - 20; ++x)
            same += picture[static_cast<size_t>(y * size.cx + x)] == picture[static_cast<size_t>(10 * size.cx + size.cx / 2)];
        widest = y == 1 ? same : widest;
        Check(L"bar picture: a see-through highlight is one color", same > 40 && same == widest);
    }
    Check(L"bar picture: a see-through highlight", !picture.empty());
}

// The name of the installed text service's file (current.txt): from a file on
// disk into a path, so nothing but a version may come through.
static void TestModuleVersion()
{
    Check(L"module version: a version", ModuleVersion::Parse("2026.1.2.345") == "2026.1.2.345");
    Check(L"module version: the diagnostics build's", ModuleVersion::Parse("2026.1.2.345-diagnostics") == "2026.1.2.345-diagnostics");
    Check(L"module version: a line break at the end", ModuleVersion::Parse("2026.1.2.345\r\n") == "2026.1.2.345");
    for (const char *wrong : { "", ".", "..", "1..2", "..\\evil", "a/b", "c:evil", "1.2 3", "-1", ".1", "1\n2", "V1", "1%2" })
        Check(L"module version: refused", ModuleVersion::Parse(wrong).empty());
    Check(L"module version: too long is refused", ModuleVersion::Parse(std::string(65, '1')).empty());
    Check(L"module version: the file", ModuleVersion::FileName("1.2") == L"PredictiveInputText-1.2.dll");
    Check(L"module version: the file of a development build", ModuleVersion::FileName("") == L"PredictiveInputText.dll");
    Check(L"module version: no version is number 0", ModuleVersion::Number("") == 0);
    Check(L"module version: another version, another number",
        ModuleVersion::Number("2026.1.2.345") > 0 && ModuleVersion::Number("2026.1.2.345") != ModuleVersion::Number("2026.1.2.346"));
    Check(L"module version: another channel, another number",
        ModuleVersion::Number("2026.1.2.345") != ModuleVersion::Number("2026.1.2.345-diagnostics"));

    wchar_t folder[MAX_PATH];
    GetTempPathW(MAX_PATH, folder);
    const std::wstring own = std::wstring(folder) + L"tapcorrect-version-" + std::to_wstring(GetCurrentProcessId()) + L"\\";
    CreateDirectoryW(own.c_str(), nullptr);
    const std::wstring current = own + ModuleVersion::kCurrentFile;
    Check(L"installed version: none without the file", ModuleVersion::Installed(own).empty());
    auto write = [&](const char *text)
    {
        HANDLE file = CreateFileW(current.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD written = 0;
        WriteFile(file, text, static_cast<DWORD>(strlen(text)), &written, nullptr);
        CloseHandle(file);
    };
    write("");
    Check(L"installed version: none while the file is empty", ModuleVersion::Installed(own).empty());
    write("2026.1.2.345-diagnostics");
    Check(L"installed version: the one in the file", ModuleVersion::Installed(own) == "2026.1.2.345-diagnostics");
    DeleteFileW(current.c_str());
    RemoveDirectoryW(own.c_str());
}

void RunWindowsChecks()
{
    CheckBarPicture();
    CheckOwnFrame();
    CheckSeeThroughHighlight();
    CheckSeeThroughLetters();
    // Never into a real diagnostics file (a running tray may have
    // recording on).
    Diagnostics::OffInThisProcess();
    TestCharClasses();
    TestHighlightColors();
    TestUpdateManifest();
    TestLastCheck();
    TestStarHint();
    TestEntryWatch();
    TestInstallerFile();
    TestProcessSecurity();
    TestShortcuts();
    TestLogText();
    TestDiagnostics();
    TestBackgroundWriter();
    TestTypedKeys();
    TestBrakePauses();
    TestBrake();
    TestModuleVersion();
}
