#pragma once

#include "utf8.h"

#include <filesystem>
#include <string>

// The engine takes file paths as wide strings (the text service gets them
// from Windows). This makes one a path the standard streams open on every
// platform: unchanged on Windows, where paths are UTF-16; as UTF-8
// elsewhere, where paths are bytes and UTF-8 is the convention.
inline std::filesystem::path FilePath(const std::wstring &path)
{
#ifdef _WIN32
    return std::filesystem::path(path);
#else
    return std::filesystem::path(WideToUtf8(path));
#endif
}
