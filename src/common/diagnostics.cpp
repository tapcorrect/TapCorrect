#include "diagnostics.h"
#include "app_exclusions.h"
#include "background_writer.h"
#include "language_state.h"
#include "process_security.h"
#include "../prediction/utf8.h"

#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cwctype>

namespace
{
    constexpr wchar_t kFolderName[] = L"PredictiveInput";
    constexpr wchar_t kFileName[] = L"diagnostics.log";
    constexpr wchar_t kMutexName[] = L"Local\\PredictiveInputDiagnostics";
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    constexpr wchar_t kSettingValue[] = L"Diagnostics";
    // How long a writer waits for the other one; a line is short. If it
    // runs out, the line is dropped rather than blocking typing.
    constexpr DWORD kLockTimeoutMs = 200;
    // Past this size nothing more is written until the file is cleared
    // (the tray menu): a forgotten switch never fills the disk.
    constexpr LONGLONG kMaxFileBytes = 64LL * 1024 * 1024;
    // OffInThisProcess.
    bool g_offInThisProcess = false;

    // The installer's version (scripts\package.ps1); a dev build has none.
#ifdef PI_VERSION
    constexpr char kVersion[] = PI_VERSION;
#else
    constexpr char kVersion[] = "";
#endif

    std::wstring FolderPath()
    {
        PWSTR localAppData = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &localAppData)))
            return L"";
        std::wstring folder = std::wstring(localAppData) + L"\\" + kFolderName;
        CoTaskMemFree(localAppData);
        return folder;
    }

    class FileLock
    {
    public:
        FileLock()
        {
            _mutex = ProcessSecurity::OpenLockMutex(kMutexName);
            if (_mutex != nullptr)
            {
                DWORD wait = WaitForSingleObject(_mutex, kLockTimeoutMs);
                _held = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
            }
        }
        ~FileLock()
        {
            if (_held)
                ReleaseMutex(_mutex);
            if (_mutex != nullptr)
                CloseHandle(_mutex);
        }
        bool Held() const { return _held; }

    private:
        HANDLE _mutex = nullptr;
        bool _held = false;
    };

    // Appends to the existing file only (see the header).
    bool AppendLine(const std::string &line)
    {
        // Never from an elevated app (process_security.h).
        if (!ProcessSecurity::MayWriteUserFiles())
            return false;
        std::wstring path = Diagnostics::Path();
        if (path.empty())
            return false;
        FileLock lock;
        if (!lock.Held())
            return false;
        HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(file, &size) && size.QuadPart < kMaxFileBytes;
        DWORD written = 0;
        ok = ok && WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
            written == line.size();
        CloseHandle(file);
        return ok;
    }

    // One field, with the characters that would break the line replaced.
    void AppendField(std::string &line, std::wstring_view field)
    {
        std::wstring clean(field);
        for (wchar_t &c : clean)
        {
            if (c == L'\t' || c == L'\n' || c == L'\r')
                c = L' ';
        }
        line += WideToUtf8(clean);
    }
}

namespace Diagnostics
{
    bool IsEnabledSetting()
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kSettingValue, RRF_RT_REG_DWORD, nullptr, &value, &size);
        return value != 0;
    }

    void SetEnabled(bool enabled)
    {
        DWORD value = enabled ? 1 : 0;
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kSettingValue, REG_DWORD, &value, sizeof(value));
        if (enabled)
            EnsureFile();
        LanguageState::WriteDiagnostics(enabled);
    }

    std::wstring Path()
    {
        std::wstring folder = FolderPath();
        return folder.empty() ? L"" : folder + L"\\" + kFileName;
    }

    std::wstring EnsureFile()
    {
        std::wstring folder = FolderPath();
        if (folder.empty() || !ProcessSecurity::MayWriteUserFiles())
            return L"";
        if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return L"";
        // OPEN_ALWAYS with no write access: creates an empty file if there's
        // none, leaves an existing one exactly as it is.
        std::wstring path = Path();
        HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return L"";
        CloseHandle(file);
        return path;
    }

    bool Clear()
    {
        std::wstring path = Path();
        if (path.empty() || !ProcessSecurity::MayWriteUserFiles())
            return false;
        FileLock lock;
        if (!lock.Held())
            return false;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        CloseHandle(file);
        return true;
    }

    void Record(std::wstring_view language, std::wstring_view event, std::initializer_list<std::wstring_view> fields)
    {
        Record(language, event, std::span<const std::wstring_view>(fields.begin(), fields.size()));
    }

    void OffInThisProcess()
    {
        g_offInThisProcess = true;
    }

    void Record(std::wstring_view language, std::wstring_view event, std::span<const std::wstring_view> fields)
    {
        if (!IsAvailableInThisBuild() || g_offInThisProcess || !LanguageState::IsDiagnosticsOn())
            return;
        SYSTEMTIME now{};
        GetLocalTime(&now);
        wchar_t time[32];
        swprintf_s(time, L"%04u-%02u-%02u %02u:%02u:%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        static const std::wstring s_exe = AppExclusions::CurrentExe();
        std::wstring version(kVersion, kVersion + sizeof(kVersion) - 1); // ASCII
        // Formatted here (the time is now), written on another thread: the
        // file lock may wait (BackgroundWriter).
        std::string line = FormatLine(time, version.empty() ? L"dev" : version, s_exe, language, event, fields);
        BackgroundWriter::Queue([line = std::move(line)]() { AppendLine(line); });
    }

    bool IsPlainWord(std::wstring_view word)
    {
        if (word.size() < 2 || word.size() > 32)
            return false;
        for (wchar_t c : word)
        {
            if (!std::iswalpha(c) && c != L'\'' && c != 0x2019 && c != L'-')
                return false;
        }
        return true;
    }

    std::wstring Masked(std::wstring_view word)
    {
        return IsPlainWord(word) ? std::wstring(word) : std::wstring(L"*");
    }

    std::string FormatLine(std::wstring_view time, std::wstring_view version, std::wstring_view app,
        std::wstring_view language, std::wstring_view event, std::initializer_list<std::wstring_view> fields)
    {
        return FormatLine(time, version, app, language, event, std::span<const std::wstring_view>(fields.begin(), fields.size()));
    }

    std::string FormatLine(std::wstring_view time, std::wstring_view version, std::wstring_view app,
        std::wstring_view language, std::wstring_view event, std::span<const std::wstring_view> fields)
    {
        std::string line;
        for (std::wstring_view field : { time, version, app, language, event })
        {
            if (!line.empty())
                line += '\t';
            AppendField(line, field);
        }
        for (std::wstring_view field : fields)
        {
            line += '\t';
            AppendField(line, field);
        }
        line += '\n';
        return line;
    }
}
