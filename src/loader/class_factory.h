#pragma once

#include <unknwn.h>

// Standard IClassFactory for the single CLSID this DLL exposes.
class ClassFactory : public IClassFactory
{
public:
    ClassFactory();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IClassFactory
    STDMETHODIMP CreateInstance(IUnknown *pUnkOuter, REFIID riid, void **ppvObj) override;
    STDMETHODIMP LockServer(BOOL fLock) override;

private:
    ~ClassFactory() = default;

    LONG _refCount;
};
