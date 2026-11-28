#pragma once

#include <string>
#include <string_view>

// Debug-only diagnostics. Compiled out entirely in release builds so no
// user text can ever reach production telemetry through this path.
namespace Logging
{
#ifdef _DEBUG
    void Debug(const std::wstring &message);
#else
    inline void Debug(const std::wstring &) {}
#endif

    // Typed text inside a log line. A Debug build's log goes to
    // OutputDebugString, which any program on the PC can listen to, and the
    // text service runs in every app (elevated ones too) - so by default
    // only the length is logged. The text itself only with PI_LOG_TEXT, a
    // build option for diagnosing (build.ps1 -LogText; e2e_sandbox.ps1
    // -DebugBuild turns it on inside the throwaway sandbox).
    inline std::wstring Text(std::wstring_view text)
    {
#ifdef PI_LOG_TEXT
        return std::wstring(text);
#else
        return L"<" + std::to_wstring(text.size()) + L" chars>";
#endif
    }
}
