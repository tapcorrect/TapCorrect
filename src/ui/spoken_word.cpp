#include "spoken_word.h"

#include <oleauto.h>
#include <uiautomation.h>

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
    IRawElementProviderSimple *element = nullptr;
    if (FAILED(hostOf(window, &element)) || element == nullptr)
        return;
    BSTR text = SysAllocString(word.c_str());
    BSTR kind = SysAllocString(L"TapCorrect.Word");
    if (text != nullptr && kind != nullptr)
        raise(element, NotificationKind_ActionCompleted, NotificationProcessing_All, text, kind);
    SysFreeString(text);
    SysFreeString(kind);
    element->Release();
}
