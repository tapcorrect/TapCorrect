#pragma once

#include <msctf.h>
#include <functional>

// A generic ITfEditSession that just runs a callback with the edit cookie
// it's granted. Needed anywhere we must touch an ITfRange outside of a sink
// callback that already hands us one (e.g. ITfTextLayoutSink::OnLayoutChange
// gets no cookie, unlike ITfTextEditSink::OnEndEdit).
class CallbackEditSession : public ITfEditSession
{
public:
    using Callback = std::function<void(TfEditCookie)>;

    explicit CallbackEditSession(Callback callback);

    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP DoEditSession(TfEditCookie ec) override;

private:
    ~CallbackEditSession() = default;

    LONG _refCount;
    Callback _callback;
};
