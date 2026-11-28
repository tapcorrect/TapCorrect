#include "logging.h"

#ifdef _DEBUG

#include <windows.h>

namespace Logging
{
    void Debug(const std::wstring &message)
    {
        std::wstring line = L"[PredictiveInput] " + message + L"\n";
        OutputDebugStringW(line.c_str());
    }
}

#endif
