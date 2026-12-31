#pragma once

#include "module_version.h"

#include <windows.h>
#include <string>

namespace ModuleVersion
{
    // The version current.txt in folder (with its trailing backslash) names;
    // empty without one, or while it is being written.
    inline std::string Installed(const std::wstring &folder)
    {
        HANDLE file = CreateFileW((folder + kCurrentFile).c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return {};
        char content[128];
        DWORD read = 0;
        BOOL ok = ReadFile(file, content, sizeof(content), &read, nullptr);
        CloseHandle(file);
        return ok ? Parse(std::string_view(content, read)) : std::string();
    }
}
