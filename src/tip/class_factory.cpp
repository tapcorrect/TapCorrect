#include "class_factory.h"
#include "dllmain.h"
#include "text_service.h"

#include <new>

ClassFactory::ClassFactory()
    : _refCount(1)
{
    DllAddRef();
}

STDMETHODIMP ClassFactory::QueryInterface(REFIID riid, void **ppvObj)
{
    if (ppvObj == nullptr)
        return E_INVALIDARG;

    if (riid == IID_IUnknown || riid == IID_IClassFactory)
    {
        *ppvObj = static_cast<IClassFactory *>(this);
    }
    else
    {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) ClassFactory::AddRef()
{
    return InterlockedIncrement(&_refCount);
}

STDMETHODIMP_(ULONG) ClassFactory::Release()
{
    LONG count = InterlockedDecrement(&_refCount);
    if (count == 0)
    {
        DllRelease();
        delete this;
    }
    return count;
}

// No exception from TextService's construction may reach COM's caller.
STDMETHODIMP ClassFactory::CreateInstance(IUnknown *pUnkOuter, REFIID riid, void **ppvObj)
try
{
    if (ppvObj == nullptr)
        return E_INVALIDARG;
    *ppvObj = nullptr;

    if (pUnkOuter != nullptr)
        return CLASS_E_NOAGGREGATION;

    TextService *service = new (std::nothrow) TextService();
    if (service == nullptr)
        return E_OUTOFMEMORY;

    HRESULT hr = service->QueryInterface(riid, ppvObj);
    service->Release();
    return hr;
}
catch (...)
{
    return E_UNEXPECTED;
}

STDMETHODIMP ClassFactory::LockServer(BOOL fLock)
{
    if (fLock)
        DllAddRef();
    else
        DllRelease();
    return S_OK;
}
