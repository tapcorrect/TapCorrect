#include "stale_apps.h"
#include "open_apps.h"
#include "../common/module_version.h"

#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cwchar>
#include <map>
#include <optional>
#include <string>

namespace
{
    constexpr wchar_t kTipFileName[] = L"PredictiveInputTIP.dll";
    // CLSID_PredictiveInputTextService (src/tip/guids.h).
    constexpr wchar_t kTipServerKey[] =
        L"SOFTWARE\\Classes\\CLSID\\{E5007226-A15A-4617-8A76-10D3A5C06A99}\\InprocServer32";

    // What tells two builds of the DLL apart: the linker's time stamp (or,
    // with /Brepro, a hash of the content), the image size and the checksum.
    struct PeIdentity
    {
        DWORD timeDateStamp = 0;
        DWORD sizeOfImage = 0;
        DWORD checkSum = 0;
        bool operator==(const PeIdentity &other) const
        {
            return timeDateStamp == other.timeDateStamp && sizeOfImage == other.sizeOfImage &&
                checkSum == other.checkSum;
        }
    };

    // From the first bytes of an image, as a file or as mapped in memory -
    // the headers are the same in both.
    std::optional<PeIdentity> ParseHeaders(const BYTE *data, size_t size)
    {
        if (size < sizeof(IMAGE_DOS_HEADER))
            return std::nullopt;
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(data);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 ||
            static_cast<size_t>(dos->e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > size)
        {
            return std::nullopt;
        }
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(data + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
            return std::nullopt;
        return PeIdentity{ nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage, nt->OptionalHeader.CheckSum };
    }

    // The file new apps load: where the text service is registered.
    std::wstring RegisteredTipPath()
    {
        wchar_t path[MAX_PATH] = {};
        DWORD size = sizeof(path);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, kTipServerKey, nullptr, RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS)
            return path;
        return L"";
    }

    std::optional<PeIdentity> FileIdentity(const std::wstring &path)
    {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return std::nullopt;
        BYTE header[4096];
        DWORD read = 0;
        BOOL ok = ReadFile(file, header, sizeof(header), &read, nullptr);
        CloseHandle(file);
        if (!ok)
            return std::nullopt;
        return ParseHeaders(header, read);
    }

    enum class Holds
    {
        Nothing,   // we may not look, or couldn't read it
        Absent,    // looked: no text service loaded
        Current,
        Older,
    };

    Holds ReadWhatProcessHolds(HANDLE process, const PeIdentity &current)
    {
        Holds result = Holds::Nothing;
        HMODULE modules[1024];
        DWORD needed = 0;
        if (EnumProcessModulesEx(process, modules, sizeof(modules), &needed, LIST_MODULES_64BIT))
        {
            result = Holds::Absent;
            // With the loader (src/loader) the app changes over by itself.
            const size_t prefixLength = std::size(ModuleVersion::kFilePrefix) - 1;
            DWORD count = std::min<DWORD>(needed / sizeof(HMODULE), static_cast<DWORD>(std::size(modules)));
            for (DWORD i = 0; i < count; ++i)
            {
                wchar_t name[MAX_PATH];
                if (GetModuleBaseNameW(process, modules[i], name, MAX_PATH) == 0)
                    continue;
                if (_wcsnicmp(name, ModuleVersion::kFilePrefix, prefixLength) == 0)
                    return Holds::Current;
                if (_wcsicmp(name, kTipFileName) != 0 || result != Holds::Absent)
                    continue;
                BYTE header[4096];
                SIZE_T read = 0;
                if (!ReadProcessMemory(process, modules[i], header, sizeof(header), &read))
                {
                    result = Holds::Nothing;
                    continue;
                }
                auto loaded = ParseHeaders(header, read);
                result = !loaded ? Holds::Nothing : *loaded == current ? Holds::Current : Holds::Older;
            }
        }
        return result;
    }

    // What a process was found to hold. Walking another process's module
    // list costs a remote read per module, and the menu asks on every open,
    // so the answer is kept: a loaded DLL stays loaded until the process
    // exits (the start time tells a reused pid apart), and the registered
    // file changes only with an update. "Nothing" and "Absent" are asked
    // again after a while - the text service may load later.
    struct Remembered
    {
        ULONGLONG started = 0;
        PeIdentity current;
        Holds holds = Holds::Nothing;
        bool appContainer = false;
        ULONGLONG checkedAt = 0;
    };
    std::map<DWORD, Remembered> g_remembered;
    constexpr ULONGLONG kRecheckNothingMs = 30000;

    bool IsAppContainer(HANDLE process)
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(process, TOKEN_QUERY, &token))
            return false;
        DWORD isAppContainer = 0;
        DWORD size = 0;
        BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &isAppContainer, sizeof(isAppContainer), &size);
        CloseHandle(token);
        return ok && isAppContainer != 0;
    }

    Remembered WhatProcessHolds(DWORD pid, const PeIdentity &current)
    {
        HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
        if (process == nullptr)
            return {};
        FILETIME created{}, exited{}, kernel{}, user{};
        GetProcessTimes(process, &created, &exited, &kernel, &user);
        ULONGLONG started = (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime;
        ULONGLONG now = GetTickCount64();
        auto known = g_remembered.find(pid);
        if (known != g_remembered.end() && known->second.started == started && known->second.current == current &&
            ((known->second.holds != Holds::Nothing && known->second.holds != Holds::Absent) ||
                now - known->second.checkedAt < kRecheckNothingMs))
        {
            CloseHandle(process);
            return known->second;
        }
        Remembered found{ started, current, ReadWhatProcessHolds(process, current), IsAppContainer(process), now };
        CloseHandle(process);
        g_remembered[pid] = found;
        return found;
    }
}

namespace StaleApps
{
    bool CanCheck()
    {
        return FileIdentity(RegisteredTipPath()).has_value();
    }

    ULONGLONG RegisteredSince()
    {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        std::wstring path = RegisteredTipPath();
        if (path.empty() || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
            return 0;
        return (static_cast<ULONGLONG>(data.ftCreationTime.dwHighDateTime) << 32) | data.ftCreationTime.dwLowDateTime;
    }

    std::vector<Checked> Check(ULONGLONG installedAt)
    {
        std::vector<Checked> holders;
        auto current = FileIdentity(RegisteredTipPath());
        if (!current)
            return holders;

        std::vector<DWORD> checked;
        for (auto &[app, pid] : OpenApps::Windows())
        {
            if (app.exe == L"explorer.exe" || AppExclusions::IsExcluded(app.exe) ||
                std::find(checked.begin(), checked.end(), pid) != checked.end())
            {
                continue;
            }
            checked.push_back(pid);
            Remembered found = WhatProcessHolds(pid, *current);
            bool older = found.holds == Holds::Older;
            bool isCurrent = found.holds == Holds::Current;
            // Open since before the install, without the text service.
            bool notYet = found.holds == Holds::Absent && installedAt != 0 && found.started != 0 &&
                found.started < installedAt && !found.appContainer;
            if (!isCurrent && !older && !notYet)
                continue;
            auto known = std::find_if(holders.begin(), holders.end(), [&](const Checked &c) { return c.app.exe == app.exe; });
            if (known == holders.end())
                holders.push_back({ std::move(app), older, notYet, isCurrent });
            else
            {
                known->older = known->older || older;
                known->notYet = known->notYet || notYet;
                known->current = known->current || isCurrent;
            }
        }
        return holders;
    }

    std::vector<AppExclusions::App> Find()
    {
        std::vector<AppExclusions::App> stale;
        for (auto &holder : Check())
        {
            if (holder.older)
                stale.push_back(std::move(holder.app));
        }
        OpenApps::SortByName(stale);
        return stale;
    }

    std::vector<AppExclusions::App> FindNotYetActive(ULONGLONG installedAt)
    {
        std::vector<AppExclusions::App> notYet;
        if (installedAt == 0)
            return notYet;
        for (auto &holder : Check(installedAt))
        {
            // An app with another window that has it already isn't named.
            if (holder.notYet && !holder.older && !holder.current)
                notYet.push_back(std::move(holder.app));
        }
        OpenApps::SortByName(notYet);
        return notYet;
    }

    std::wstring JoinNames(const std::vector<AppExclusions::App> &apps, bool german)
    {
        const wchar_t *and_ = german ? L" und " : L" and ";
        // At most four names, so the notice and the menu line stay short.
        constexpr size_t kMaxNames = 4;
        size_t named = apps.size() <= kMaxNames ? apps.size() : kMaxNames - 1;
        std::wstring text;
        for (size_t i = 0; i < named; ++i)
        {
            if (i > 0)
                text += i + 1 == named && named == apps.size() ? and_ : L", ";
            text += apps[i].displayName;
        }
        if (named < apps.size())
            text += and_ + std::to_wstring(apps.size() - named) + (german ? L" weitere" : L" more");
        return text;
    }
}
