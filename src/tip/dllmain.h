#pragma once

#include <windows.h>
#include <string>

// Module-wide state, defined in dllmain.cpp.
extern HINSTANCE g_hInst;

// Directory containing this DLL, trailing backslash included - resources
// (dictionaries, ...) are resolved relative to this, never the process's
// working directory, since a text service loaded into an arbitrary host app
// has no control over that.
std::wstring GetModuleDirectory();
