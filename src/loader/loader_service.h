#pragma once

#include "text_modules.h"

#include <msctf.h>

// What Windows holds as the text service of one thread: starts the installed
// version and hands it the thread. When an update has installed another one,
// it stops the old and starts the new, between two words and without the app
// noticing. Everything else - the text, the keys, the bar - is between TSF
// and the version in use, which registers with TSF itself.
class LoaderService : public ITfTextInputProcessorEx
{
public:
    LoaderService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor
    STDMETHODIMP Activate(ITfThreadMgr *threadMgr, TfClientId clientId) override;
    STDMETHODIMP Deactivate() override;

    // ITfTextInputProcessorEx
    STDMETHODIMP ActivateEx(ITfThreadMgr *threadMgr, TfClientId clientId, DWORD flags) override;

private:
    ~LoaderService();

    static void STDAPICALLTYPE OtherVersion(void *context, long number);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    // Looks for a quiet moment for a while; then waits to be told again.
    void StartWaiting();
    void StopWaiting();
    void TryExchange();
    // False if it has to be tried again.
    bool Exchange();

    LONG _refCount;
    ITfThreadMgr *_threadMgr = nullptr;
    TfClientId _clientId = TF_CLIENTID_NULL;
    DWORD _flags = 0;

    ModuleContract::Host _host;
    const TextModules::Module *_module = nullptr;
    ITfTextInputProcessorEx *_service = nullptr;

    // A message-only window for the timer, only while waiting.
    HWND _window = nullptr;
    int _triesLeft = 0;
    // The number last told, and the one there was nothing to do for.
    long _wanted = 0;
    long _settled = 0;
};
