#include "dllmain.h"
#include "text_service.h"
#include "../common/module_contract.h"

HINSTANCE g_hInst = nullptr;

std::wstring GetModuleDirectory()
{
    wchar_t path[MAX_PATH];
    DWORD length = GetModuleFileNameW(g_hInst, path, MAX_PATH);
    std::wstring file(path, length);
    size_t lastSlash = file.find_last_of(L"\\/");
    return lastSlash == std::wstring::npos ? L"" : file.substr(0, lastSlash + 1);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hInst = hModule;
        DisableThreadLibraryCalls(hModule);
    }
    return TRUE;
}

// What the loader calls (common/module_contract.h). No C++ exception may
// reach it, nor the app behind it.
STDAPI TapCorrectCreate(const ModuleContract::Host *host, ITfTextInputProcessorEx **service)
try
{
    if (service == nullptr)
        return E_INVALIDARG;
    *service = new TextService(host);
    return S_OK;
}
catch (...)
{
    return E_OUTOFMEMORY;
}

STDAPI_(BOOL) TapCorrectIsQuiet(ITfTextInputProcessorEx *service)
try
{
    return service != nullptr && static_cast<TextService *>(service)->IsQuiet() ? TRUE : FALSE;
}
catch (...)
{
    return FALSE;
}
