#include "loader_module.h"
#include "class_factory.h"
#include "../tip/guids.h"
#include "registration.h"

#include <atomic>

HINSTANCE g_hInst = nullptr;

namespace
{
    std::atomic<LONG> g_objCount{0};
}

void DllAddRef()
{
    ++g_objCount;
}

void DllRelease()
{
    --g_objCount;
}

std::wstring GetModulePath()
{
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(g_hInst, path, MAX_PATH);
    return std::wstring(path, len);
}

std::wstring GetModuleDirectory()
{
    std::wstring path = GetModulePath();
    size_t lastSlash = path.find_last_of(L"\\/");
    return lastSlash == std::wstring::npos ? L"" : path.substr(0, lastSlash + 1);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/)
{
    switch (reason)
    {
    case DLL_PROCESS_ATTACH:
        g_hInst = hModule;
        DisableThreadLibraryCalls(hModule);
        break;
    case DLL_PROCESS_DETACH:
    default:
        break;
    }
    return TRUE;
}

// The exported entry points let no C++ exception out into the caller.
STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void **ppv)
try
{
    if (ppv == nullptr)
        return E_INVALIDARG;
    *ppv = nullptr;

    if (rclsid != CLSID_PredictiveInputTextService)
        return CLASS_E_CLASSNOTAVAILABLE;

    ClassFactory *factory = new (std::nothrow) ClassFactory();
    if (factory == nullptr)
        return E_OUTOFMEMORY;

    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}
catch (...)
{
    return E_UNEXPECTED;
}

STDAPI DllCanUnloadNow()
{
    return (g_objCount.load() == 0) ? S_OK : S_FALSE;
}

STDAPI DllRegisterServer()
try
{
    return RegisterTextService();
}
catch (...)
{
    return E_UNEXPECTED;
}

STDAPI DllUnregisterServer()
try
{
    return UnregisterTextService();
}
catch (...)
{
    return E_UNEXPECTED;
}
