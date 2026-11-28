#include "process_security.h"

#include <aclapi.h>
#include <sddl.h>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace
{
    std::atomic<bool> g_squatted{ false };

    // This process's token information of one class, or empty.
    std::vector<BYTE> TokenInfo(TOKEN_INFORMATION_CLASS what)
    {
        std::vector<BYTE> buffer;
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return buffer;
        DWORD size = 0;
        GetTokenInformation(token, what, nullptr, 0, &size);
        if (size > 0)
        {
            buffer.resize(size);
            if (!GetTokenInformation(token, what, buffer.data(), size, &size))
                buffer.clear();
        }
        CloseHandle(token);
        return buffer;
    }

    DWORD IntegrityRid()
    {
        std::vector<BYTE> info = TokenInfo(TokenIntegrityLevel);
        if (info.empty())
            return SECURITY_MANDATORY_HIGH_RID; // unknown: as careful as elevated
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL *>(info.data())->Label.Sid;
        return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
    }

    // The current user's SID, kept for the process's lifetime.
    const std::vector<BYTE> &UserSid()
    {
        static const std::vector<BYTE> sid = []
        {
            std::vector<BYTE> info = TokenInfo(TokenUser);
            std::vector<BYTE> copy;
            if (!info.empty())
            {
                PSID user = reinterpret_cast<TOKEN_USER *>(info.data())->User.Sid;
                copy.assign(static_cast<BYTE *>(user), static_cast<BYTE *>(user) + GetLengthSid(user));
            }
            return copy;
        }();
        return sid;
    }

    // Owner and full access: this user; full access: SYSTEM; medium label,
    // no write up. A security descriptor in LocalAlloc'ed memory.
    struct Descriptor
    {
        PSECURITY_DESCRIPTOR sd = nullptr;
        SECURITY_ATTRIBUTES attributes{ sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE };

        Descriptor()
        {
            const std::vector<BYTE> &user = UserSid();
            LPWSTR userText = nullptr;
            if (user.empty() || !ConvertSidToStringSidW(const_cast<BYTE *>(user.data()), &userText))
                return;
            std::wstring sddl = std::wstring(L"O:") + userText + L"D:P(A;;GA;;;" + userText + L")(A;;GA;;;SY)S:(ML;;NW;;;ME)";
            LocalFree(userText);
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr))
                attributes.lpSecurityDescriptor = sd;
        }
        ~Descriptor()
        {
            if (sd != nullptr)
                LocalFree(sd);
        }
        Descriptor(const Descriptor &) = delete;
        Descriptor &operator=(const Descriptor &) = delete;

        // Null when it couldn't be made: then nothing is created at all.
        SECURITY_ATTRIBUTES *Get() { return sd != nullptr ? &attributes : nullptr; }
    };
}

namespace ProcessSecurity
{
    bool MayWriteUserFiles()
    {
        static const bool mayWrite = []
        {
            // The elevated half of a user's split token (UAC on): the user's
            // other programs run at medium integrity and can change the
            // folder.
            std::vector<BYTE> elevation = TokenInfo(TokenElevationType);
            if (elevation.size() < sizeof(TOKEN_ELEVATION_TYPE) ||
                *reinterpret_cast<TOKEN_ELEVATION_TYPE *>(elevation.data()) == TokenElevationTypeFull)
            {
                return false;
            }
            // Above medium without a split token: SYSTEM and services, or an
            // administrator with UAC off. The latter runs every program at
            // high integrity - nothing of the user's runs with fewer rights
            // and could have planted a link - so only system level is out.
            DWORD rid = IntegrityRid();
            return rid < SECURITY_MANDATORY_SYSTEM_RID;
        }();
        return mayWrite;
    }

    bool IsTrusted(HANDLE object)
    {
        PSID owner = nullptr;
        PACL sacl = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (GetSecurityInfo(object, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION,
            &owner, nullptr, nullptr, &sacl, &sd) != ERROR_SUCCESS)
        {
            return false;
        }
        const std::vector<BYTE> &user = UserSid();
        bool ownerOk = owner != nullptr &&
            ((!user.empty() && EqualSid(owner, const_cast<BYTE *>(user.data()))) ||
             IsWellKnownSid(owner, WinBuiltinAdministratorsSid) || IsWellKnownSid(owner, WinLocalSystemSid));
        // No label counts as medium.
        bool labelOk = true;
        for (DWORD i = 0; sacl != nullptr && i < sacl->AceCount; ++i)
        {
            ACE_HEADER *ace = nullptr;
            if (!GetAce(sacl, i, reinterpret_cast<void **>(&ace)) || ace->AceType != SYSTEM_MANDATORY_LABEL_ACE_TYPE)
                continue;
            PSID label = &reinterpret_cast<SYSTEM_MANDATORY_LABEL_ACE *>(ace)->SidStart;
            DWORD rid = *GetSidSubAuthority(label, *GetSidSubAuthorityCount(label) - 1);
            labelOk = labelOk && rid >= SECURITY_MANDATORY_MEDIUM_RID;
        }
        LocalFree(sd);
        return ownerOk && labelOk;
    }

    HANDLE CreateMapping(const wchar_t *name, DWORD size, bool *created)
    {
        if (created != nullptr)
            *created = false;
        Descriptor security;
        if (security.Get() == nullptr)
            return nullptr;
        HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, security.Get(), PAGE_READWRITE, 0, size, name);
        DWORD error = GetLastError();
        if (mapping == nullptr)
        {
            // The name taken by an object of another kind, or one this user
            // may not open.
            if (error == ERROR_INVALID_HANDLE || error == ERROR_ACCESS_DENIED)
                g_squatted = true;
            return nullptr;
        }
        if (error == ERROR_ALREADY_EXISTS)
        {
            if (!IsTrusted(mapping))
            {
                CloseHandle(mapping);
                g_squatted = true;
                return nullptr;
            }
        }
        else if (created != nullptr)
        {
            *created = true;
        }
        return mapping;
    }

    HANDLE OpenMappingForRead(const wchar_t *name)
    {
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | READ_CONTROL, FALSE, name);
        if (mapping != nullptr && !IsTrusted(mapping))
        {
            CloseHandle(mapping);
            return nullptr;
        }
        return mapping;
    }

    HANDLE OpenLockMutex(const wchar_t *name)
    {
        Descriptor security;
        if (security.Get() == nullptr)
            return nullptr;
        HANDLE mutex = CreateMutexExW(security.Get(), name, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE | READ_CONTROL);
        if (mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS && !IsTrusted(mutex))
        {
            CloseHandle(mutex);
            return nullptr;
        }
        return mutex;
    }

    Instance ClaimSingleInstance(const wchar_t *name, HANDLE &mutex)
    {
        mutex = nullptr;
        Descriptor security;
        if (security.Get() == nullptr)
            return Instance::Blocked;
        HANDLE handle = CreateMutexExW(security.Get(), name, CREATE_MUTEX_INITIAL_OWNER,
            SYNCHRONIZE | MUTEX_MODIFY_STATE | READ_CONTROL);
        DWORD error = GetLastError();
        if (handle == nullptr)
        {
            // Access denied: a tray started elevated by an older version
            // (its mutex then had an administrators-only default security).
            if (error == ERROR_ACCESS_DENIED)
                return Instance::AnotherRunning;
            g_squatted = true;
            return Instance::Blocked;
        }
        if (error == ERROR_ALREADY_EXISTS)
        {
            bool trusted = IsTrusted(handle);
            CloseHandle(handle);
            if (trusted)
                return Instance::AnotherRunning;
            g_squatted = true;
            return Instance::Blocked;
        }
        mutex = handle;
        return Instance::First;
    }

    bool Squatted()
    {
        return g_squatted;
    }
}
