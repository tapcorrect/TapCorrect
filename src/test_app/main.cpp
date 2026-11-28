// Lightweight smoke test: confirms the text service COM object can be
// activated once registered (via scripts/register.ps1, run as Administrator)
// and that TSF sees its profile as enabled/active. Does not touch TSF
// registration itself - that logic lives in src/tip/registration.cpp and is
// exercised through regsvr32.
#include <windows.h>
#include <msctf.h>
#include <cstdio>

#include "../tip/guids.h"

int wmain()
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr))
    {
        wprintf(L"CoInitializeEx failed: 0x%08lX\n", hr);
        return 1;
    }

    ITfTextInputProcessorEx *tip = nullptr;
    hr = CoCreateInstance(CLSID_PredictiveInputTextService, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfTextInputProcessorEx, reinterpret_cast<void **>(&tip));

    if (SUCCEEDED(hr))
    {
        wprintf(L"OK: text service CLSID activates and implements ITfTextInputProcessorEx.\n");
        tip->Release();
    }
    else
    {
        wprintf(L"FAILED to activate text service: 0x%08lX\n", hr);
        wprintf(L"Is it registered? Run scripts\\register.ps1 as Administrator first.\n");
    }

    ITfInputProcessorProfiles *profiles = nullptr;
    ITfInputProcessorProfileMgr *profileMgr = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
        IID_ITfInputProcessorProfiles, reinterpret_cast<void **>(&profiles))))
    {
        profiles->QueryInterface(IID_ITfInputProcessorProfileMgr, reinterpret_cast<void **>(&profileMgr));
    }

    // The profile is registered for every language (LANGID 0xFFFF) under
    // the speech category - see src/tip/registration.cpp. TSF only
    // activates it while it's enabled.
    if (profileMgr != nullptr)
    {
        TF_INPUTPROCESSORPROFILE profile{};
        HRESULT profileHr = profileMgr->GetProfile(TF_PROFILETYPE_INPUTPROCESSOR, 0xFFFF,
            CLSID_PredictiveInputTextService, GUID_PredictiveInputProfile, nullptr, &profile);
        if (SUCCEEDED(profileHr))
        {
            wprintf(L"Profile (LANGID 0xFFFF): enabled=%d active=%d\n",
                (profile.dwFlags & TF_IPP_FLAG_ENABLED) != 0,
                (profile.dwFlags & TF_IPP_FLAG_ACTIVE) != 0);
        }
        else
        {
            wprintf(L"GetProfile failed: 0x%08lX (registration incomplete?)\n", profileHr);
        }
        profileMgr->Release();
    }

    // The old keyboard-TIP build must be gone after registering the
    // current one (RemoveLegacyKeyboardRegistration) - any of its profiles
    // still listed here means a dead entry in the user's Win+Space list.
    if (profiles != nullptr)
    {
        const struct { LANGID id; const wchar_t *name; } langs[] = {
            { MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN), L"de-DE" },
            { MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), L"en-US" },
        };

        bool legacyFound = false;
        for (const auto &lang : langs)
        {
            IEnumTfLanguageProfiles *enumProfiles = nullptr;
            if (FAILED(profiles->EnumLanguageProfiles(lang.id, &enumProfiles)))
                continue;

            TF_LANGUAGEPROFILE lp{};
            ULONG fetched = 0;
            while (enumProfiles->Next(1, &lp, &fetched) == S_OK && fetched == 1)
            {
                if (IsEqualCLSID(lp.clsid, CLSID_LegacyKeyboardTextService))
                {
                    legacyFound = true;
                    wprintf(L"LEGACY keyboard profile still registered for %s (active=%d) - re-run scripts\\register.ps1\n",
                        lang.name, lp.fActive);
                }
            }
            enumProfiles->Release();
        }
        if (!legacyFound)
            wprintf(L"No legacy keyboard profile registered.\n");

        profiles->Release();
    }

    CoUninitialize();
    return SUCCEEDED(hr) ? 0 : 1;
}
