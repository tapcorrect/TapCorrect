#include "updater.h"
#include "installer_file.h"
#include "update_task.h"

#include "../common/diagnostics.h"
#include "../common/product.h"
#include "../common/update_key.h"
#include "../common/update_manifest.h"

#include <shellapi.h>
#include <winhttp.h>
#include <atomic>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr char kCurrentVersion[] = PI_VERSION;
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    constexpr wchar_t kCheckValue[] = L"CheckForUpdates";
    // When the update file was last read (a FILETIME, UTC).
    constexpr wchar_t kLastCheckValue[] = L"LastUpdateCheck";
    constexpr DWORD kFirstCheckDelayMs = 60 * 1000;
    // Every few hours, not once a day: a tray that runs for days found a
    // release only the next day. The manifest is a few hundred bytes.
    constexpr DWORD kCheckIntervalMs = 3 * 60 * 60 * 1000;
    // Opening the menu asks for a check (CheckSoon), at most this often.
    constexpr ULONGLONG kMenuCheckMinGapMs = 15 * 60 * 1000;
    constexpr size_t kMaxManifestBytes = 4 * 1024;
    constexpr size_t kMaxInstallerBytes = 64 * 1024 * 1024;

    // The update task is started again for a version still not installed
    // (it failed: offline, the download broken) at most this often, unless
    // "Update now" asks.
    constexpr ULONGLONG kStartTaskMinGapMs = 60 * 60 * 1000;
    // How long the update task waits for the installer.
    constexpr DWORD kInstallerTimeoutMs = 20 * 60 * 1000;
    constexpr wchar_t kUninstallKey[] =
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1";
    // What the update task did last, readable by every user (HKLM).
    constexpr wchar_t kMachineKey[] = L"SOFTWARE\\PredictiveInput";
    constexpr wchar_t kLastUpdateValue[] = L"LastUpdate";

    std::mutex g_mutex;
    // The version the update task was last started for, and when.
    std::string g_startedFor;
    ULONGLONG g_startedAt = 0;
    // Signaled by CheckSoon: the checking thread checks at once.
    HANDLE g_checkNow = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    std::wstring Widen(const std::string &text)
    {
        return std::wstring(text.begin(), text.end()); // ASCII: version and URL
    }

    // HTTPS only: WinHTTP doesn't follow a redirect to plain HTTP by default.
    bool Fetch(const std::wstring &url, size_t maxBytes, std::string &body)
    {
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = static_cast<DWORD>(-1);
        parts.dwUrlPathLength = static_cast<DWORD>(-1);
        parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
            return false;
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength + parts.dwExtraInfoLength);

        HINTERNET session = WinHttpOpen(Product::kInternalName, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET connection = session ? WinHttpConnect(session, host.c_str(), parts.nPort, 0) : nullptr;
        HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;

        bool ok = false;
        if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr))
        {
            DWORD status = 0;
            DWORD size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
            ok = status == 200;
            body.clear();
            std::vector<char> buffer(64 * 1024);
            DWORD read = 0;
            while (ok && WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &read) && read > 0)
            {
                body.append(buffer.data(), read);
                ok = body.size() <= maxBytes;
            }
        }
        if (request)
            WinHttpCloseHandle(request);
        if (connection)
            WinHttpCloseHandle(connection);
        if (session)
            WinHttpCloseHandle(session);
        return ok;
    }

    // The signed manifest, if it could be read and its signature holds
    // (whether newer or not).
    std::optional<UpdateManifest::Info> FetchManifest()
    {
        std::string text;
        if (!Fetch(Product::kUpdateManifestUrl, kMaxManifestBytes, text))
            return std::nullopt;
        auto info = UpdateManifest::Parse(text);
        if (!info ||
            !UpdateManifest::VerifyWithAnyKey(*info, {
                { kUpdatePublicKey, sizeof(kUpdatePublicKey) },
                { kUpdateReservePublicKey, sizeof(kUpdateReservePublicKey) } }) ||
            !UpdateManifest::IsForChannel(*info, Diagnostics::IsAvailableInThisBuild()))
        {
            return std::nullopt;
        }
        return info;
    }

    // The tray's own checks: a manifest that was read is noted for the
    // settings window.
    std::optional<UpdateManifest::Info> CheckManifest()
    {
        auto info = FetchManifest();
        if (info)
        {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kLastCheckValue, REG_QWORD, &now, sizeof(now));
        }
        return info;
    }

    std::optional<UpdateManifest::Info> FetchNewerVersion()
    {
        auto info = FetchManifest();
        if (!info || !UpdateManifest::IsNewer(info->version, kCurrentVersion))
            return std::nullopt;
        return info;
    }

    std::wstring OwnPath();

    // Where the update task puts a download (each into a folder of its own:
    // installer_file.h): "updates" in the install folder, which is always
    // directly under Program Files, so only administrators can write there.
    // Not the system account's own profile: it lies under System32, which
    // Windows redirects for 32-bit programs, and Inno Setup's installer is
    // one - it couldn't find its own file there ("failed to initialize").
    std::wstring UpdateFolder()
    {
        std::wstring own = OwnPath();
        size_t slash = own.find_last_of(L'\\');
        return slash == std::wstring::npos ? L"" : own.substr(0, slash) + L"\\updates";
    }

    bool IsElevated()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;
        TOKEN_ELEVATION elevation{};
        DWORD size = 0;
        bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
            elevation.TokenIsElevated != 0;
        CloseHandle(token);
        return elevated;
    }

    // One line for whoever wants to know what the last update attempt did
    // (the sandbox test, a look on a real PC): "<version> <result>".
    void NoteResult(const std::string &version, const wchar_t *result)
    {
        std::wstring line = Widen(version) + L" " + result;
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, kMachineKey, kLastUpdateValue, REG_SZ, line.c_str(),
            static_cast<DWORD>((line.size() + 1) * sizeof(wchar_t)));
    }

    // Starts the update task for this version, unless it was started for
    // it within the last hour (it failed then; it's tried again later).
    bool StartTaskFor(const std::string &version, bool force)
    {
        {
            std::lock_guard lock(g_mutex);
            if (!force && g_startedFor == version && GetTickCount64() - g_startedAt < kStartTaskMinGapMs)
                return true;
            g_startedFor = version;
            g_startedAt = GetTickCount64();
        }
        return UpdateTask::Start();
    }

    std::wstring ReadMachineString(const wchar_t *key, const wchar_t *name)
    {
        wchar_t value[MAX_PATH * 2] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, value, &size) !=
            ERROR_SUCCESS)
        {
            return L"";
        }
        return value;
    }

    std::wstring OwnPath()
    {
        wchar_t path[MAX_PATH * 2] = {};
        DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
        return length > 0 && length < std::size(path) ? std::wstring(path, length) : L"";
    }

    // Which file is at path now (volume and index): another one once an
    // update put a new copy there and renamed this one aside.
    bool FileIdentity(const std::wstring &path, BY_HANDLE_FILE_INFORMATION &info)
    {
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        bool ok = GetFileInformationByHandle(file, &info) != FALSE;
        CloseHandle(file);
        return ok;
    }

    std::atomic<Updater::NowState> g_nowState{ Updater::NowState::Idle };

    // This program's file as it started (NewerVersionInstalled).
    BY_HANDLE_FILE_INFORMATION g_startedFrom{};
    bool g_startedFromKnown = false;
}

bool Updater::IsAvailableInThisBuild()
{
    return kCurrentVersion[0] != '\0';
}

std::wstring Updater::DescribeManifest()
{
    std::string text;
    if (!Fetch(Product::kUpdateManifestUrl, kMaxManifestBytes, text))
        return L"unreachable";
    auto info = UpdateManifest::Parse(text);
    if (!info)
        return L"unreadable";
    if (!UpdateManifest::VerifyWithAnyKey(*info, {
            { kUpdatePublicKey, sizeof(kUpdatePublicKey) },
            { kUpdateReservePublicKey, sizeof(kUpdateReservePublicKey) } }))
    {
        return L"bad signature";
    }
    if (!UpdateManifest::IsForChannel(*info, Diagnostics::IsAvailableInThisBuild()))
        return L"other channel";
    return L"ok " + std::wstring(info->version.begin(), info->version.end());
}

bool Updater::IsCheckingEnabled()
{
    DWORD value = 1;
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kCheckValue, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}

void Updater::SetCheckingEnabled(bool enabled)
{
    DWORD value = enabled ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kCheckValue, REG_DWORD, &value, sizeof(value));
}

void Updater::StartChecking(HWND hwnd, UINT checkedMessage)
{
    if (!IsAvailableInThisBuild())
        return;
    std::thread([hwnd, checkedMessage]
    {
        // A minute after start - or at once when the menu opens before that.
        WaitForSingleObject(g_checkNow, kFirstCheckDelayMs);
        ULONGLONG lastCheck = 0;
        for (bool asked = false;; asked = WaitForSingleObject(g_checkNow, kCheckIntervalMs) == WAIT_OBJECT_0)
        {
            if (asked && lastCheck != 0 && GetTickCount64() - lastCheck < kMenuCheckMinGapMs)
                continue;
            lastCheck = GetTickCount64();
            if (!IsCheckingEnabled())
                continue;
            // The task checks everything again itself; this only saves
            // starting it when there's nothing new.
            auto info = CheckManifest();
            if (info && UpdateManifest::IsNewer(info->version, kCurrentVersion))
                StartTaskFor(info->version, false);
            PostMessageW(hwnd, checkedMessage, 0, 0);
        }
    }).detach();
}

void Updater::CheckSoon()
{
    if (g_checkNow != nullptr)
        SetEvent(g_checkNow);
}

void Updater::UpdateNow(HWND hwnd, UINT doneMessage)
{
    if (!IsAvailableInThisBuild())
        return;
    g_nowState = NowState::Checking;
    std::thread([hwnd, doneMessage]
    {
        auto info = CheckManifest();
        g_nowState = !info ? NowState::CheckFailed
            : !UpdateManifest::IsNewer(info->version, kCurrentVersion) ? NowState::UpToDate
            : StartTaskFor(info->version, true) ? NowState::Installing
            : NowState::CantInstall;
        PostMessageW(hwnd, doneMessage, 0, 0);
    }).detach();
}

Updater::NowState Updater::UpdateNowState()
{
    return g_nowState;
}

SYSTEMTIME Updater::LastChecked()
{
    FILETIME checked{};
    DWORD size = sizeof(checked);
    SYSTEMTIME utc{}, local{};
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kLastCheckValue, RRF_RT_REG_QWORD, nullptr, &checked, &size) != ERROR_SUCCESS ||
        !FileTimeToSystemTime(&checked, &utc) || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
    {
        return SYSTEMTIME{};
    }
    return local;
}

int Updater::InstallAsSystem()
{
    // Never a prompt for someone who started this by hand without the rights.
    if (!IsAvailableInThisBuild() || !IsElevated())
        return 2;
    auto info = FetchNewerVersion();
    if (!info)
        return 0; // nothing newer, or the manifest unreachable: the tray asks again later

    std::string bytes;
    if (!Fetch(Widen(info->url), kMaxInstallerBytes, bytes))
    {
        NoteResult(info->version, L"download failed");
        return 3;
    }
    if (UpdateManifest::Sha256Hex(bytes.data(), bytes.size()) != info->sha256)
    {
        NoteResult(info->version, L"hash mismatch");
        return 4;
    }
    std::wstring folder = UpdateFolder();
    InstallerFile::DeleteOld(folder);
    auto installer = InstallerFile::SaveAndLock(folder, bytes, info->sha256, kMaxInstallerBytes);
    bytes.clear();
    // Hashed again through the locked handle right before the start.
    if (!installer || !InstallerFile::StillMatches(*installer, kMaxInstallerBytes))
    {
        if (installer)
            InstallerFile::Close(*installer);
        NoteResult(info->version, L"not saved");
        return 5;
    }

    // /SYSTEMUPDATE=1: the installer leaves out what belongs to a signed-in
    // user (the autostart entry, starting the tray); each user's tray
    // restarts itself on the new version.
    // /LOG: Inno's log in the system account's temp folder.
    std::wstring commandLine = L"\"" + installer->path + L"\" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SYSTEMUPDATE=1 /LOG";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(installer->path.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, folder.c_str(), &startup, &process))
    {
        InstallerFile::Close(*installer);
        NoteResult(info->version, L"not started");
        return 6;
    }
    CloseHandle(process.hThread);
    // The installer reads its files out of this same .exe by its path while
    // it runs, so it stays locked until the installer is done.
    DWORD exitCode = 1;
    bool finished = WaitForSingleObject(process.hProcess, kInstallerTimeoutMs) == WAIT_OBJECT_0 &&
        GetExitCodeProcess(process.hProcess, &exitCode);
    CloseHandle(process.hProcess);
    InstallerFile::Close(*installer);
    InstallerFile::DeleteOld(folder);
    if (!finished || exitCode != 0)
    {
        NoteResult(info->version, finished ? (L"installer failed " + std::to_wstring(exitCode)).c_str() : L"installer timed out");
        return 7;
    }
    NoteResult(info->version, L"installed");
    return 0;
}

bool Updater::NewerVersionInstalled()
{
    if (!IsAvailableInThisBuild())
        return false;
    // Only for the installed copy: this program's folder is the one the
    // installer's entry names.
    std::wstring own = OwnPath();
    std::wstring folder = own.substr(0, own.find_last_of(L'\\'));
    std::wstring installedAt = ReadMachineString(kUninstallKey, L"Inno Setup: App Path");
    while (!installedAt.empty() && installedAt.back() == L'\\')
        installedAt.pop_back();
    if (own.empty() || installedAt.empty() ||
        CompareStringOrdinal(folder.c_str(), -1, installedAt.c_str(), -1, TRUE) != CSTR_EQUAL)
    {
        return false;
    }
    std::wstring version = ReadMachineString(kUninstallKey, L"DisplayVersion");
    std::string narrow;
    for (wchar_t c : version)
    {
        if (c > 0x7F)
            return false;
        narrow += static_cast<char>(c);
    }
    if (!UpdateManifest::IsNewer(narrow, kCurrentVersion))
        return false;
    // And a new file is in this one's place (this one was renamed aside).
    BY_HANDLE_FILE_INFORMATION now{};
    return g_startedFromKnown && FileIdentity(own, now) &&
        (now.nFileIndexHigh != g_startedFrom.nFileIndexHigh || now.nFileIndexLow != g_startedFrom.nFileIndexLow ||
            now.dwVolumeSerialNumber != g_startedFrom.dwVolumeSerialNumber);
}

void Updater::WatchInstalledVersion(HWND hwnd, UINT message)
{
    if (!IsAvailableInThisBuild())
        return;
    g_startedFromKnown = FileIdentity(OwnPath(), g_startedFrom);
    std::thread([hwnd, message]
    {
        HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (changed == nullptr)
            return;
        // The installer's entry, or its parent while there is none yet (a
        // copy started before its first install, or after an uninstall).
        for (;;)
        {
            HKEY key = nullptr;
            bool entry = RegOpenKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, 0, KEY_NOTIFY | KEY_WOW64_64KEY, &key) ==
                ERROR_SUCCESS;
            if (!entry && RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0,
                    KEY_NOTIFY | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
            {
                break;
            }
            if (RegNotifyChangeKeyValue(key, FALSE, entry ? REG_NOTIFY_CHANGE_LAST_SET : REG_NOTIFY_CHANGE_NAME, changed,
                    TRUE) != ERROR_SUCCESS)
            {
                RegCloseKey(key);
                break;
            }
            WaitForSingleObject(changed, INFINITE);
            RegCloseKey(key);
            PostMessageW(hwnd, message, 0, 0);
        }
        CloseHandle(changed);
    }).detach();
}
