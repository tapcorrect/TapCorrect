#include "installer_file.h"

#include "../common/update_manifest.h"

#include <bcrypt.h>

namespace
{
    constexpr wchar_t kFolderPrefix[] = L"update-";
    constexpr wchar_t kFileName[] = L"PredictiveInput-Update.exe";

    // The whole file, read through the handle, hashed; empty if it can't be.
    std::string HashThroughHandle(HANDLE file, size_t maxBytes)
    {
        LARGE_INTEGER size{};
        LARGE_INTEGER start{};
        if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > static_cast<LONGLONG>(maxBytes) ||
            !SetFilePointerEx(file, start, nullptr, FILE_BEGIN))
        {
            return "";
        }
        std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
        DWORD read = 0;
        if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())
            return "";
        return UpdateManifest::Sha256Hex(bytes.data(), bytes.size());
    }

    // A new folder with a name nobody can guess, or empty.
    std::wstring NewFolder(const std::wstring &parent)
    {
        if (parent.empty() || (!CreateDirectoryW(parent.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS))
            return L"";
        unsigned char random[12]{};
        if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
            return L"";
        static const wchar_t kDigits[] = L"0123456789abcdef";
        std::wstring folder = parent + L"\\" + kFolderPrefix;
        for (unsigned char byte : random)
        {
            folder += kDigits[byte >> 4];
            folder += kDigits[byte & 15];
        }
        // Fails if it exists: only a folder made just now is used.
        return CreateDirectoryW(folder.c_str(), nullptr) ? folder : L"";
    }
}

namespace InstallerFile
{
    std::optional<Locked> SaveAndLock(const std::wstring &parent, const std::string &bytes, const std::string &sha256,
        size_t maxBytes)
    {
        if (bytes.empty() || bytes.size() > maxBytes)
            return std::nullopt;
        std::wstring folder = NewFolder(parent);
        if (folder.empty())
            return std::nullopt;
        Locked locked;
        locked.path = folder + L"\\" + kFileName;
        locked.sha256 = sha256;
        HANDLE file = CreateFileW(locked.path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return std::nullopt;
        DWORD written = 0;
        bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
        CloseHandle(file);
        if (!ok)
            return std::nullopt;

        // Another program may have replaced the file since it was closed:
        // what counts is what this handle reads. No write or delete sharing.
        locked.file = CreateFileW(locked.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (locked.file == INVALID_HANDLE_VALUE)
            return std::nullopt;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(locked.file, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0 ||
            HashThroughHandle(locked.file, maxBytes) != sha256)
        {
            Close(locked);
            return std::nullopt;
        }
        return locked;
    }

    bool StillMatches(const Locked &locked, size_t maxBytes)
    {
        return locked.file != INVALID_HANDLE_VALUE && !locked.sha256.empty() &&
            HashThroughHandle(locked.file, maxBytes) == locked.sha256;
    }

    void Close(Locked &locked)
    {
        if (locked.file != INVALID_HANDLE_VALUE)
            CloseHandle(locked.file);
        locked.file = INVALID_HANDLE_VALUE;
    }

    void DeleteOld(const std::wstring &parent)
    {
        if (parent.empty())
            return;
        DeleteFileW((parent + L"\\" + kFileName).c_str());
        WIN32_FIND_DATAW found{};
        HANDLE find = FindFirstFileW((parent + L"\\" + kFolderPrefix + L"*").c_str(), &found);
        if (find == INVALID_HANDLE_VALUE)
            return;
        do
        {
            std::wstring folder = parent + L"\\" + found.cFileName;
            // A link is removed, never followed.
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                DeleteFileW((folder + L"\\" + kFileName).c_str());
            RemoveDirectoryW(folder.c_str());
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
}
