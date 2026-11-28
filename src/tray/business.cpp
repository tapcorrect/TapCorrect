#include "business.h"

#include <windows.h>
#include <lm.h>
#include <lmjoin.h>

namespace
{
    constexpr wchar_t kSettingsKey[] = L"Software\\PredictiveInput";
    constexpr wchar_t kLicensedValue[] = L"BusinessLicensed";
    constexpr wchar_t kNoticeValue[] = L"BusinessNoticeShown";

    DWORD ReadDword(const wchar_t *name)
    {
        DWORD value = 0;
        DWORD size = sizeof(value);
        RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &value, &size);
        return value;
    }

    void WriteDword(const wchar_t *name, DWORD value)
    {
        RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, name, REG_DWORD, &value, sizeof(value));
    }

    bool IsDomainJoined()
    {
        LPWSTR name = nullptr;
        NETSETUP_JOIN_STATUS status = NetSetupUnknownStatus;
        if (NetGetJoinInformation(nullptr, &name, &status) != NERR_Success)
            return false;
        if (name != nullptr)
            NetApiBufferFree(name);
        return status == NetSetupDomainName;
    }

    // NetGetAadJoinInformation is Windows 10 and later; looked up at run time
    // so the tray still starts where it's missing.
    bool IsEntraJoined()
    {
        HMODULE netapi = LoadLibraryExW(L"netapi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (netapi == nullptr)
            return false;
        using GetInfo = HRESULT(WINAPI *)(PCWSTR, PDSREG_JOIN_INFO *);
        using FreeInfo = VOID(WINAPI *)(PDSREG_JOIN_INFO);
        auto getInfo = reinterpret_cast<GetInfo>(GetProcAddress(netapi, "NetGetAadJoinInformation"));
        auto freeInfo = reinterpret_cast<FreeInfo>(GetProcAddress(netapi, "NetFreeAadJoinInformation"));
        bool joined = false;
        PDSREG_JOIN_INFO info = nullptr;
        if (getInfo != nullptr && freeInfo != nullptr && SUCCEEDED(getInfo(nullptr, &info)) && info != nullptr)
        {
            joined = info->joinType == DSREG_DEVICE_JOIN;
            freeInfo(info);
        }
        FreeLibrary(netapi);
        return joined;
    }
}

namespace Business
{
    bool IsCompanyPc()
    {
        // TreatAsCompanyPc: for the tests (Windows Sandbox is never joined).
        static const bool company = ReadDword(L"TreatAsCompanyPc") != 0 || IsDomainJoined() || IsEntraJoined();
        return company;
    }

    bool IsLicensed()
    {
        return ReadDword(kLicensedValue) != 0;
    }

    void SetLicensed(bool licensed)
    {
        WriteDword(kLicensedValue, licensed ? 1 : 0);
    }

    bool NoticeShown()
    {
        return ReadDword(kNoticeValue) != 0;
    }

    void SetNoticeShown()
    {
        WriteDword(kNoticeValue, 1);
    }
}
