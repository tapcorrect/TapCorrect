#include "registration.h"
#include "../tip/guids.h"
#include "loader_module.h"
#include "../common/product.h"

#include <msctf.h>
#include <objbase.h>

// TSF's classic profile database lives under
// HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\CTF\TIP\{clsid}\..., which
// ITfInputProcessorProfileMgr::RegisterProfile writes to internally.
// That means registration requires an elevated (administrator) process -
// per-user HKCU registration fails with a bare E_FAIL, caused by
// ERROR_ACCESS_DENIED on that HKLM subtree. COM registration is
// therefore also placed in HKLM, matching how machine-wide text services are
// conventionally installed, rather than splitting registration across hives.
//
// The text service is registered under the SPEECH category for every
// language (LANGID 0xFFFF, the same as Windows' own speech text service
// SpTip.dll), not as a keyboard. TSF keeps at most one text service active
// per category, so a speech-category service runs alongside whatever
// keyboard layout the user picked instead of replacing it: nothing to
// select via Win+Space, no entry in that list, and the user's physical
// layout is never touched. On Windows 11 it still becomes the
// foreground key event sink in every app, so Space and Backspace handling
// works exactly as it did as a keyboard TIP. The call sequence follows the
// one real Windows 11 precedent (OpenLess, PR #1143), minus the
// immersive-app capability: that needs the DLL somewhere AppContainer
// processes can read (e.g. Program Files), not build\bin - revisit once
// there's an installer.
namespace
{
    constexpr LANGID kAllLanguages = 0xFFFF;

    std::wstring GuidToString(REFGUID guid)
    {
        wchar_t buf[64];
        StringFromGUID2(guid, buf, ARRAYSIZE(buf));
        return buf;
    }

    LSTATUS RegisterComServer()
    {
        std::wstring clsidStr = GuidToString(CLSID_PredictiveInputTextService);
        std::wstring keyPath = L"Software\\Classes\\CLSID\\" + clsidStr;

        HKEY key = nullptr;
        LSTATUS status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, keyPath.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr);
        if (status != ERROR_SUCCESS)
            return status;

        RegSetValueExW(key, nullptr, 0, REG_SZ,
            reinterpret_cast<const BYTE *>(Product::kDisplayName),
            static_cast<DWORD>((wcslen(Product::kDisplayName) + 1) * sizeof(wchar_t)));
        RegCloseKey(key);

        std::wstring inprocPath = keyPath + L"\\InprocServer32";
        status = RegCreateKeyExW(HKEY_LOCAL_MACHINE, inprocPath.c_str(), 0, nullptr,
            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &key, nullptr);
        if (status != ERROR_SUCCESS)
            return status;

        std::wstring modulePath = GetModulePath();
        RegSetValueExW(key, nullptr, 0, REG_SZ,
            reinterpret_cast<const BYTE *>(modulePath.c_str()),
            static_cast<DWORD>((modulePath.size() + 1) * sizeof(wchar_t)));

        const wchar_t threadingModel[] = L"Apartment";
        RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ,
            reinterpret_cast<const BYTE *>(threadingModel), sizeof(threadingModel));

        RegCloseKey(key);
        return ERROR_SUCCESS;
    }

    void UnregisterComServer(REFCLSID clsid)
    {
        std::wstring keyPath = L"Software\\Classes\\CLSID\\" + GuidToString(clsid);
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, keyPath.c_str());
    }

    // Removes what the old keyboard-TIP build registered (its own CLSID, a
    // de-DE keyboard profile, the keyboard category), so upgrading doesn't
    // leave a dead "Autocorrect (all languages)" entry in the user's
    // Win+Space list. Every call is a harmless no-op on a machine that
    // never had that build.
    void RemoveLegacyKeyboardRegistration(ITfInputProcessorProfiles *profiles,
        ITfInputProcessorProfileMgr *profileMgr, ITfCategoryMgr *categoryMgr)
    {
        categoryMgr->UnregisterCategory(CLSID_LegacyKeyboardTextService, GUID_TFCAT_TIP_KEYBOARD,
            CLSID_LegacyKeyboardTextService);
        // TF_URP_ALLPROFILES: the LANGID argument is ignored, every profile
        // of that CLSID goes.
        profileMgr->UnregisterProfile(CLSID_LegacyKeyboardTextService,
            MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN), GUID_LegacyKeyboardProfile, TF_URP_ALLPROFILES);
        profiles->Unregister(CLSID_LegacyKeyboardTextService);
        UnregisterComServer(CLSID_LegacyKeyboardTextService);
    }

    struct TsfManagers
    {
        ITfInputProcessorProfiles *profiles = nullptr;
        ITfInputProcessorProfileMgr *profileMgr = nullptr;
        ITfCategoryMgr *categoryMgr = nullptr;

        HRESULT Create()
        {
            HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                IID_ITfInputProcessorProfiles, reinterpret_cast<void **>(&profiles));
            if (SUCCEEDED(hr))
                hr = profiles->QueryInterface(IID_ITfInputProcessorProfileMgr, reinterpret_cast<void **>(&profileMgr));
            if (SUCCEEDED(hr))
            {
                hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                    IID_ITfCategoryMgr, reinterpret_cast<void **>(&categoryMgr));
            }
            return hr;
        }

        ~TsfManagers()
        {
            if (categoryMgr != nullptr)
                categoryMgr->Release();
            if (profileMgr != nullptr)
                profileMgr->Release();
            if (profiles != nullptr)
                profiles->Release();
        }
    };

    HRESULT RegisterProfileAndCategories(const TsfManagers &tsf)
    {
        // Clears anything a previous registration of this CLSID left behind.
        tsf.profiles->Unregister(CLSID_PredictiveInputTextService);

        HRESULT hr = tsf.profiles->Register(CLSID_PredictiveInputTextService);
        if (SUCCEEDED(hr))
        {
            hr = tsf.profiles->AddLanguageProfile(CLSID_PredictiveInputTextService, kAllLanguages,
                GUID_PredictiveInputProfile, Product::kProfileName,
                static_cast<ULONG>(wcslen(Product::kProfileName)), nullptr, 0, 0);
        }
        if (SUCCEEDED(hr))
        {
            hr = tsf.profiles->EnableLanguageProfile(CLSID_PredictiveInputTextService, kAllLanguages,
                GUID_PredictiveInputProfile, TRUE);
        }
        if (SUCCEEDED(hr))
        {
            hr = tsf.profileMgr->RegisterProfile(
                CLSID_PredictiveInputTextService,
                kAllLanguages,
                GUID_PredictiveInputProfile,
                Product::kProfileName,
                static_cast<ULONG>(wcslen(Product::kProfileName)),
                nullptr,    // no icon - nothing displays one for this profile
                0,
                0,
                nullptr,    // hklsubstitute: never replaces the user's layout
                0,
                TRUE,       // bEnabledByDefault - TSF only activates enabled profiles
                TF_IPP_CAPS_SYSTRAYSUPPORT);
        }
        if (SUCCEEDED(hr))
        {
            hr = tsf.categoryMgr->RegisterCategory(CLSID_PredictiveInputTextService,
                GUID_TFCAT_TIP_SPEECH, CLSID_PredictiveInputTextService);
        }
        if (SUCCEEDED(hr))
        {
            hr = tsf.categoryMgr->RegisterCategory(CLSID_PredictiveInputTextService,
                GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT, CLSID_PredictiveInputTextService);
        }
        return hr;
    }
}

HRESULT RegisterTextService()
{
    if (RegisterComServer() != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(GetLastError());

    HRESULT hr = CoInitialize(nullptr);
    bool needUninit = SUCCEEDED(hr);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        return hr;

    {
        TsfManagers tsf;
        hr = tsf.Create();
        if (SUCCEEDED(hr))
        {
            RemoveLegacyKeyboardRegistration(tsf.profiles, tsf.profileMgr, tsf.categoryMgr);
            hr = RegisterProfileAndCategories(tsf);
        }
    }

    if (needUninit)
        CoUninitialize();

    if (FAILED(hr))
        UnregisterTextService();

    return hr;
}

HRESULT UnregisterTextService()
{
    HRESULT hr = CoInitialize(nullptr);
    bool needUninit = SUCCEEDED(hr);

    {
        TsfManagers tsf;
        if (SUCCEEDED(tsf.Create()))
        {
            tsf.categoryMgr->UnregisterCategory(CLSID_PredictiveInputTextService,
                GUID_TFCAT_TIP_SPEECH, CLSID_PredictiveInputTextService);
            tsf.categoryMgr->UnregisterCategory(CLSID_PredictiveInputTextService,
                GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT, CLSID_PredictiveInputTextService);
            tsf.profileMgr->UnregisterProfile(CLSID_PredictiveInputTextService, kAllLanguages,
                GUID_PredictiveInputProfile, TF_URP_ALLPROFILES);
            tsf.profiles->Unregister(CLSID_PredictiveInputTextService);

            RemoveLegacyKeyboardRegistration(tsf.profiles, tsf.profileMgr, tsf.categoryMgr);
        }
    }

    if (needUninit)
        CoUninitialize();

    UnregisterComServer(CLSID_PredictiveInputTextService);
    return S_OK;
}
