#include "learned_words_file.h"
#include "process_security.h"
#include "../prediction/learned_words.h"

#include <shlobj.h>

namespace
{
    constexpr wchar_t kFolderName[] = L"PredictiveInput";
    constexpr wchar_t kFileName[] = L"learned_words.txt";
    constexpr wchar_t kShortcutsFileName[] = L"shortcuts.txt";
    constexpr wchar_t kMutexName[] = L"Local\\PredictiveInputLearnedWords";

    // How long a writer waits for the other one. Appending is one short
    // line and rewriting a small file, so this is generous; if it ever
    // runs out, the write is skipped rather than blocking typing.
    constexpr DWORD kLockTimeoutMs = 200;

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
}

namespace LearnedWordsFile
{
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
        HANDLE file = CreateFileW(Path().c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        return folder;
    }

    std::string Read()
    {
        return ReadFrom(Path());
    }

    std::wstring ShortcutsPath()
    {
        std::wstring folder = FolderPath();
        return folder.empty() ? L"" : folder + L"\\" + kShortcutsFileName;
    }

    std::string ReadShortcuts()
    {
        return ReadFrom(ShortcutsPath());
    }

    std::string ReadFrom(const std::wstring &path)
    {
        std::string content;
        if (path.empty())
            return content;
        // FILE_SHARE_DELETE: the tray app can replace the file while it's open.
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return content;
        LARGE_INTEGER size{};
        // A sanity cap: the file grows by one short line per learned word.
        if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < 16 * 1024 * 1024)
        {
            content.resize(static_cast<size_t>(size.QuadPart));
            DWORD read = 0;
            if (!ReadFile(file, content.data(), static_cast<DWORD>(content.size()), &read, nullptr))
                read = 0;
            content.resize(read);
        }
        CloseHandle(file);
        return content;
    }

    bool Append(std::wstring_view word)
    {
        return AppendLine(LearnedWords::Line(word));
    }

    bool TakeBack(std::wstring_view word)
    {
        return AppendLine(LearnedWords::TakeBackLine(word));
    }

    bool AppendLine(const std::string &line)
    {
        // Never from an elevated app: the word stays learned in its memory
        // only (process_security.h).
        if (!ProcessSecurity::MayWriteUserFiles())
            return false;
        std::wstring path = Path();
        if (path.empty())
            return false;
        FileLock lock;
        if (!lock.Held())
            return false;
        // OPEN_EXISTING: never create it here - in a packaged app that would
        // be a private copy (see the header).
        HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        bool ok = WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
            written == line.size();
        CloseHandle(file);
        return ok;
    }

    bool Write(const std::string &content)
    {
        return WriteTo(Path(), content);
    }

    bool WriteShortcuts(const std::string &content)
    {
        return WriteTo(ShortcutsPath(), content);
    }

    bool WriteTo(const std::wstring &path, const std::string &content)
    {
        if (EnsureFile().empty())
            return false;
        FileLock lock;
        if (!lock.Held())
            return false;
        std::wstring temporary = path + L".new";
        HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        bool ok = content.empty() ||
            (WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) && written == content.size());
        ok = FlushFileBuffers(file) && ok;
        CloseHandle(file);
        if (ok)
            ok = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        if (!ok)
            DeleteFileW(temporary.c_str());
        return ok;
    }

    HANDLE WatchChanges()
    {
        std::wstring folder = FolderPath();
        if (folder.empty())
            return nullptr;
        HANDLE change = FindFirstChangeNotificationW(folder.c_str(), FALSE,
            FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE);
        return change == INVALID_HANDLE_VALUE ? nullptr : change;
    }
}
