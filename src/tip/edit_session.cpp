#include "edit_session.h"

namespace
{
    // TSF runs and releases a session on the thread that asked for it.
    thread_local int t_alive = 0;
}

CallbackEditSession::CallbackEditSession(Callback callback)
    : _refCount(1)
    , _callback(std::move(callback))
{
    ++t_alive;
}

CallbackEditSession::~CallbackEditSession()
{
    --t_alive;
}

bool CallbackEditSession::AnyOnThisThread()
{
    return t_alive > 0;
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
