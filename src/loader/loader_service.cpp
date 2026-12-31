#include "loader_service.h"
#include "loader_module.h"

namespace
{
    constexpr wchar_t kWindowClass[] = L"TapCorrectLoader";
    constexpr UINT_PTR kTimer = 1;
    // The timer's message comes only when the thread has nothing else to do.
    constexpr UINT kTryEveryMs = 300;
    constexpr int kTries = 20;

    // Its procedure is in this module, which must stay for good then.
    bool RegisterWindowClass()
    {
        static const bool registered = []
        {
            HMODULE self = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                    reinterpret_cast<LPCWSTR>(&g_hInst), &self))
            {
                return false;
            }
            WNDCLASSEXW windowClass{ sizeof(windowClass) };
            windowClass.lpfnWndProc = DefWindowProcW;
            windowClass.hInstance = g_hInst;
            windowClass.lpszClassName = kWindowClass;
            return RegisterClassExW(&windowClass) != 0;
        }();
        return registered;
    }
}

LoaderService::LoaderService()
    : _refCount(1), _host{ sizeof(ModuleContract::Host), this, &LoaderService::OtherVersion }
{
    DllAddRef();
}

LoaderService::~LoaderService()
{
    // TSF deactivates before it lets go; an app that ends may not.
    Deactivate();
    DllRelease();
}

STDMETHODIMP LoaderService::QueryInterface(REFIID riid, void **ppvObj)
{
    if (ppvObj == nullptr)
        return E_INVALIDARG;
    if (riid != IID_IUnknown && riid != IID_ITfTextInputProcessor && riid != IID_ITfTextInputProcessorEx)
    {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    *ppvObj = static_cast<ITfTextInputProcessorEx *>(this);
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) LoaderService::AddRef()
{
    return InterlockedIncrement(&_refCount);
}

STDMETHODIMP_(ULONG) LoaderService::Release()
{
    LONG count = InterlockedDecrement(&_refCount);
    if (count == 0)
        delete this;
    return count;
}

STDMETHODIMP LoaderService::Activate(ITfThreadMgr *threadMgr, TfClientId clientId)
{
    return ActivateEx(threadMgr, clientId, 0);
}

// Every entry point here lets no C++ exception out into the app.
STDMETHODIMP LoaderService::ActivateEx(ITfThreadMgr *threadMgr, TfClientId clientId, DWORD flags)
try
{
    if (threadMgr == nullptr)
        return E_INVALIDARG;
    Deactivate();

    const TextModules::Module *module = TextModules::Current();
    ITfTextInputProcessorEx *service = nullptr;
    if (module == nullptr)
        return E_FAIL;
    HRESULT hr = module->create(&_host, &service);
    if (FAILED(hr))
        return hr;
    _threadMgr = threadMgr;
    _threadMgr->AddRef();
    _clientId = clientId;
    _flags = flags;
    _module = module;
    _service = service;
    return service->ActivateEx(threadMgr, clientId, flags);
}
catch (...)
{
    return E_FAIL;
}

STDMETHODIMP LoaderService::Deactivate()
try
{
    StopWaiting();
    if (ITfTextInputProcessorEx *service = _service)
    {
        _service = nullptr;
        _module = nullptr;
        service->Deactivate();
        service->Release();
    }
    if (_threadMgr != nullptr)
    {
        _threadMgr->Release();
        _threadMgr = nullptr;
    }
    _clientId = TF_CLIENTID_NULL;
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}

void STDAPICALLTYPE LoaderService::OtherVersion(void *context, long number)
try
{
    LoaderService *self = static_cast<LoaderService *>(context);
    if (number == self->_settled)
        return;
    self->_wanted = number;
    self->StartWaiting();
}
catch (...)
{
}

void LoaderService::StartWaiting()
{
    _triesLeft = kTries;
    if (_window != nullptr || !RegisterWindowClass())
        return;
    _window = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
    if (_window == nullptr)
        return;
    SetWindowLongPtrW(_window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetWindowLongPtrW(_window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&LoaderService::WndProc));
    if (SetTimer(_window, kTimer, kTryEveryMs, nullptr) == 0)
        StopWaiting();
}

void LoaderService::StopWaiting()
{
    if (HWND window = _window)
    {
        _window = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        DestroyWindow(window);
    }
}

LRESULT CALLBACK LoaderService::WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
try
{
    if (message == WM_TIMER && wParam == kTimer)
    {
        if (auto *self = reinterpret_cast<LoaderService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)))
        {
            // Stopping the old version may be the end of the last reference.
            self->AddRef();
            self->TryExchange();
            self->Release();
        }
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
catch (...)
{
    return 0;
}

void LoaderService::TryExchange()
{
    if (Exchange() || --_triesLeft <= 0)
        StopWaiting();
}

bool LoaderService::Exchange()
{
    if (_service == nullptr)
        return true;
    if (!_module->isQuiet(_service))
        return false;
    // Asked once per number: the installed version is this one after all, or
    // the new one doesn't start here. Then the old one simply stays.
    _settled = _wanted;
    const TextModules::Module *module = TextModules::Current();
    if (module == nullptr || module == _module)
        return true;
    ITfTextInputProcessorEx *next = nullptr;
    if (FAILED(module->create(&_host, &next)) || next == nullptr)
        return true;

    // One after the other: both register with TSF under the same client id.
    ITfTextInputProcessorEx *old = _service;
    const TextModules::Module *oldModule = _module;
    _service = next;
    _module = module;
    old->Deactivate();
    if (FAILED(next->ActivateEx(_threadMgr, _clientId, _flags)))
    {
        next->Deactivate();
        _service = old;
        _module = oldModule;
        old->ActivateEx(_threadMgr, _clientId, _flags);
        old = next;
    }
    old->Release();
    return true;
}
