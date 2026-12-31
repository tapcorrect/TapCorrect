#pragma once

#include <windows.h>

// Registers/unregisters the text service COM object and its TSF language
// profile machine-wide (HKEY_LOCAL_MACHINE). Requires an elevated process:
// TSF's profile database lives under HKLM, so a non-admin caller gets a
// bare E_FAIL from the registration APIs.
HRESULT RegisterTextService();
HRESULT UnregisterTextService();
