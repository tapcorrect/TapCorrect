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

    // Whether one made on this thread still lives: under way, or queued by
    // an app that hasn't run it yet.
    static bool AnyOnThisThread();

private:
    ~CallbackEditSession();

    LONG _refCount;
    Callback _callback;
};
