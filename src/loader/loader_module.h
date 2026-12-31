#pragma once

#include <windows.h>
#include <string>

// Module-wide state, defined in dllmain.cpp.
extern HINSTANCE g_hInst;

// Live objects, for DllCanUnloadNow.
void DllAddRef();
void DllRelease();

std::wstring GetModulePath();
// With the trailing backslash.
std::wstring GetModuleDirectory();
