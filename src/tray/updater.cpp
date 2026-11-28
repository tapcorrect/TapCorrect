#include "updater.h"
#include "installer_file.h"

#include "../common/diagnostics.h"
#include "../common/product.h"
#include "../common/update_key.h"
#include "../common/update_manifest.h"

#include <shellapi.h>
#include <shlobj.h>
#include <winhttp.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr char kCurrentVersion[] = PI_VERSION;
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    constexpr wchar_t kCheckValue[] = L"CheckForUpdates";
    constexpr DWORD kFirstCheckDelayMs = 60 * 1000;
    // Every few hours, not once a day: a tray that runs for days found a
    // release only the next day. The manifest is a few hundred bytes.
    constexpr DWORD kCheckIntervalMs = 3 * 60 * 60 * 1000;
    // Opening the menu asks for a check (CheckSoon), at most this often.
    constexpr ULONGLONG kMenuCheckMinGapMs = 15 * 60 * 1000;
    constexpr size_t kMaxManifestBytes = 4 * 1024;
    constexpr size_t kMaxInstallerBytes = 64 * 1024 * 1024;

    std::mutex g_mutex;
    std::optional<UpdateManifest::Info> g_offered;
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

    std::optional<UpdateManifest::Info> FetchNewerVersion()
    {
        auto info = FetchManifest();
        if (!info || !UpdateManifest::IsNewer(info->version, kCurrentVersion))
            return std::nullopt;
        return info;
    }

    // Where downloads go (each into a folder of its own: installer_file.h).
    std::wstring DataFolder()
    {
        wchar_t *folder = nullptr;
        std::wstring path;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &folder)))
            path = std::wstring(folder) + L"\\PredictiveInput";
        CoTaskMemFree(folder);
        return path;
    }

    // The installer this tray downloaded and checked, locked until it runs
    // (installer_file.h).
    std::optional<InstallerFile::Locked> g_verified;
    // The last download failed (DownloadResult).
    bool g_downloadFailed = false;

    // Downloads and checks the installer this manifest names; posts
    // doneMessage when done (the result: DownloadResult).
    void DownloadInstaller(HWND hwnd, UINT doneMessage, const UpdateManifest::Info &info)
    {
        std::string bytes;
        std::optional<InstallerFile::Locked> installer;
        if (Fetch(Widen(info.url), kMaxInstallerBytes, bytes) && UpdateManifest::Sha256Hex(bytes.data(), bytes.size()) == info.sha256)
        {
            InstallerFile::DeleteOld(DataFolder());
            installer = InstallerFile::SaveAndLock(DataFolder(), bytes, info.sha256, kMaxInstallerBytes);
        }
        {
            std::lock_guard lock(g_mutex);
            if (g_verified)
                InstallerFile::Close(*g_verified);
            g_verified = std::move(installer);
            g_downloadFailed = !g_verified;
        }
        PostMessageW(hwnd, doneMessage, 0, 0);
    }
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

void Updater::StartChecking(HWND hwnd, UINT foundMessage)
{
    if (!IsAvailableInThisBuild())
        return;
    std::thread([hwnd, foundMessage]
    {
        // A minute after start - or at once when the menu opens before that
        // (restarting the tray to get an update and opening the menu right
        // away would otherwise find nothing, the first check still waiting).
        WaitForSingleObject(g_checkNow, kFirstCheckDelayMs);
        std::string lastOffered;
        ULONGLONG lastCheck = 0;
        for (bool asked = false;; asked = WaitForSingleObject(g_checkNow, kCheckIntervalMs) == WAIT_OBJECT_0)
        {
            if (asked && lastCheck != 0 && GetTickCount64() - lastCheck < kMenuCheckMinGapMs)
                continue;
            lastCheck = GetTickCount64();
            if (IsCheckingEnabled())
            {
                auto info = FetchNewerVersion();
                if (info && info->version != lastOffered)
                {
                    lastOffered = info->version;
                    {
                        std::lock_guard lock(g_mutex);
                        g_offered = info;
                    }
                    PostMessageW(hwnd, foundMessage, 0, 0);
                }
            }
        }
    }).detach();
}

void Updater::CheckSoon()
{
    if (g_checkNow != nullptr)
        SetEvent(g_checkNow);
}

std::optional<std::wstring> Updater::OfferedVersion()
{
    std::lock_guard lock(g_mutex);
    if (!g_offered)
        return std::nullopt;
    return Widen(g_offered->version);
}

void Updater::Download(HWND hwnd, UINT doneMessage)
{
    std::optional<UpdateManifest::Info> info;
    {
        std::lock_guard lock(g_mutex);
        info = g_offered;
    }
    if (!info)
        return;
    std::thread([hwnd, doneMessage, info]() mutable
    {
        // The offer is from the last check, up to a day old: a newer
        // version may have replaced it since, and its installer may be gone
        // (e.g. two releases ten minutes apart, the offered one's file
        // deleted by the second). So the manifest is read again first; only if that
        // fails is the offer used as it is.
        if (auto fresh = FetchNewerVersion())
        {
            info = fresh;
            std::lock_guard lock(g_mutex);
            g_offered = fresh;
        }
        DownloadInstaller(hwnd, doneMessage, *info);
    }).detach();
}

void Updater::UpdateNow(HWND hwnd, UINT doneMessage, UINT resultMessage)
{
    if (!IsAvailableInThisBuild())
        return;
    std::thread([hwnd, doneMessage, resultMessage]
    {
        auto info = FetchManifest();
        if (!info)
        {
            PostMessageW(hwnd, resultMessage, CheckFailed, 0);
            return;
        }
        if (!UpdateManifest::IsNewer(info->version, kCurrentVersion))
        {
            PostMessageW(hwnd, resultMessage, UpToDate, 0);
            return;
        }
        {
            std::lock_guard lock(g_mutex);
            g_offered = info;
        }
        PostMessageW(hwnd, resultMessage, Installing, 0);
        DownloadInstaller(hwnd, doneMessage, *info);
    }).detach();
}

Updater::DownloadResult Updater::TakeDownloadResult()
{
    std::lock_guard lock(g_mutex);
    if (g_verified)
        return Downloaded;
    bool failed = g_downloadFailed;
    g_downloadFailed = false;
    return failed ? DownloadFailed : NothingDownloaded;
}

bool Updater::RunDownloadedInstaller(HWND hwnd)
{
    // Only the file this process downloaded and checked, held open since
    // (installer_file.h) - never a path from anywhere else, so a message
    // posted to the tray by another program can at most start the right
    // installer early.
    std::optional<InstallerFile::Locked> installer;
    {
        std::lock_guard lock(g_mutex);
        installer.swap(g_verified);
    }
    if (!installer)
        return false;
    if (!InstallerFile::StillMatches(*installer, kMaxInstallerBytes))
    {
        InstallerFile::Close(*installer);
        return false;
    }
    SHELLEXECUTEINFOW run{};
    run.cbSize = sizeof(run);
    run.fMask = SEE_MASK_NOASYNC | SEE_MASK_NOCLOSEPROCESS;
    run.hwnd = hwnd;
    // No "runas": the installer asks for elevation itself and keeps its first,
    // unelevated process, which restarts the tray as the user. Elevated from
    // the start it has none, and the tray would come back elevated.
    run.lpFile = installer->path.c_str();
    run.lpParameters = L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART";
    run.nShow = SW_HIDE;
    if (!ShellExecuteExW(&run) || run.hProcess == nullptr)
    {
        InstallerFile::Close(*installer);
        return false;
    }
    // The installer reads its files out of this same .exe by its path while
    // it runs (its elevated part too), so it stays locked until the
    // installer is done - or until this tray exits, which the installer
    // makes it do once it has the file open itself.
    HANDLE file = installer->file;
    HANDLE process = run.hProcess;
    std::thread([file, process]
    {
        WaitForSingleObject(process, INFINITE);
        CloseHandle(process);
        CloseHandle(file);
    }).detach();
    return true;
}
