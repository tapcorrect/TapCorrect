#include "spoken_word.h"

#include <oleauto.h>
#include <uiautomation.h>
#include <atomic>
#include <new>

namespace
{
    std::wstring WordOf(const std::wstring &text)
    {
        const size_t first = text.find_first_not_of(L" \t\u00A0");
        if (first == std::wstring::npos)
            return L"";
        // Marks stay: the reader passes over them, and a word may end in one.
        return text.substr(first, text.find_last_not_of(L" \t\u00A0") - first + 1);
    }

    // Who the notification comes from: this window of this program. Windows'
    // own element for a hidden window names neither, and screen readers only
    // listen to the app that is used.
    class Sender : public IRawElementProviderSimple
    {
    public:
        Sender(HWND window, decltype(&UiaHostProviderFromHwnd) hostOf) : _window(window), _hostOf(hostOf) {}

        IFACEMETHODIMP QueryInterface(REFIID id, void **out) override
        {
            if (out == nullptr)
                return E_POINTER;
            *out = id == __uuidof(IUnknown) || id == __uuidof(IRawElementProviderSimple) ? static_cast<IRawElementProviderSimple *>(this) : nullptr;
            if (*out == nullptr)
                return E_NOINTERFACE;
            AddRef();
            return S_OK;
        }
        IFACEMETHODIMP_(ULONG) AddRef() override { return ++_references; }
        IFACEMETHODIMP_(ULONG) Release() override
        {
            const ULONG left = --_references;
            if (left == 0)
                delete this;
            return left;
        }

        IFACEMETHODIMP get_ProviderOptions(ProviderOptions *options) override
        {
            *options = ProviderOptions_ServerSideProvider;
            return S_OK;
        }
        IFACEMETHODIMP GetPatternProvider(PATTERNID, IUnknown **pattern) override
        {
            *pattern = nullptr;
            return S_OK;
        }
        IFACEMETHODIMP GetPropertyValue(PROPERTYID property, VARIANT *value) override
        {
            value->vt = VT_EMPTY;
            if (property == UIA_NativeWindowHandlePropertyId || property == UIA_ProcessIdPropertyId)
            {
                value->vt = VT_I4;
                value->lVal = property == UIA_ProcessIdPropertyId ? static_cast<LONG>(GetCurrentProcessId())
                                                                  : static_cast<LONG>(reinterpret_cast<LONG_PTR>(_window));
            }
            return S_OK;
        }
        IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple **host) override { return _hostOf(_window, host); }

    private:
        ~Sender() = default;
        std::atomic<ULONG> _references{ 1 };
        HWND _window;
        decltype(&UiaHostProviderFromHwnd) _hostOf;
    };
}

std::wstring SpokenWord::ToSay(const std::wstring &before, const std::wstring &after)
{
    const std::wstring was = WordOf(before);
    const std::wstring is = WordOf(after);
    const bool same = CompareStringOrdinal(was.c_str(), static_cast<int>(was.size()), is.c_str(), static_cast<int>(is.size()), TRUE) == CSTR_EQUAL;
    return same ? L"" : is;
}

bool SpokenWord::IsWanted()
{
    BOOL running = FALSE;
    return SystemParametersInfoW(SPI_GETSCREENREADER, 0, &running, 0) && running;
}

void SpokenWord::Say(HWND window, const std::wstring &word)
{
    if (window == nullptr || word.empty())
        return;
    // Loaded here only: no app has it in its process because of us unless a
    // screen reader runs. Never freed, it has threads of its own.
    static const HMODULE library = LoadLibraryExW(L"uiautomationcore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr)
        return;
    static const auto hostOf = reinterpret_cast<decltype(&UiaHostProviderFromHwnd)>(GetProcAddress(library, "UiaHostProviderFromHwnd"));
    // From Windows 10 1709 on.
    static const auto raise = reinterpret_cast<decltype(&UiaRaiseNotificationEvent)>(GetProcAddress(library, "UiaRaiseNotificationEvent"));
    if (hostOf == nullptr || raise == nullptr)
        return;
    Sender *sender = new (std::nothrow) Sender(window, hostOf);
    if (sender == nullptr)
        return;
    BSTR text = SysAllocString(word.c_str());
    BSTR kind = SysAllocString(L"TapCorrect.Word");
    if (text != nullptr && kind != nullptr)
        raise(sender, NotificationKind_ActionCompleted, NotificationProcessing_All, text, kind);
    SysFreeString(text);
    SysFreeString(kind);
    sender->Release();
}
