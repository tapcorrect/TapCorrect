#include "edit_session.h"

CallbackEditSession::CallbackEditSession(Callback callback)
    : _refCount(1)
    , _callback(std::move(callback))
{
}

STDMETHODIMP CallbackEditSession::QueryInterface(REFIID riid, void **ppvObj)
{
    if (ppvObj == nullptr)
        return E_INVALIDARG;

    if (riid == IID_IUnknown || riid == IID_ITfEditSession)
    {
        *ppvObj = static_cast<ITfEditSession *>(this);
    }
    else
    {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CallbackEditSession::AddRef()
{
    return InterlockedIncrement(&_refCount);
}

STDMETHODIMP_(ULONG) CallbackEditSession::Release()
{
    LONG count = InterlockedDecrement(&_refCount);
    if (count == 0)
        delete this;
    return count;
}

// Every edit session's work runs here: an exception from it must not reach
// the host app (see text_service.cpp).
STDMETHODIMP CallbackEditSession::DoEditSession(TfEditCookie ec)
try
{
    _callback(ec);
    return S_OK;
}
catch (...)
{
    return E_FAIL;
}
