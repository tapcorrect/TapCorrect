#pragma once

#include <windows.h>
#include <string>

// Module-wide state, defined in dllmain.cpp.
extern HINSTANCE g_hInst;

// Global outstanding-object count, used by DllCanUnloadNow.
// Every live ClassFactory / TextService increments this on construction
// and decrements it on destruction.
void DllAddRef();
void DllRelease();

std::wstring GetModulePath();

// Directory containing this DLL, trailing backslash included - resources
// (dictionaries, ...) are resolved relative to this, never the process's
// working directory, since a TIP loaded into an arbitrary host app has no
// control over that.
std::wstring GetModuleDirectory();
