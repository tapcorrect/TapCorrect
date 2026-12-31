#pragma once

#include <string>
#include <string_view>

// Which text service is installed. Its file is named after its version, and
// current.txt next to the loader holds that version: written after the file
// is there, so whoever reads it finds the file.
namespace ModuleVersion
{
    constexpr wchar_t kCurrentFile[] = L"current.txt";
    constexpr wchar_t kFilePrefix[] = L"PredictiveInputText";
    // A development build has no current.txt, and the plain name.
    constexpr wchar_t kPlainFile[] = L"PredictiveInputText.dll";

    // The version in the content of current.txt; empty if it isn't one. It
    // becomes part of a path: digits, small letters, single dots and
    // hyphens, nothing else.
    inline std::string Parse(std::string_view content)
    {
        while (!content.empty() && (content.back() == '\r' || content.back() == '\n' || content.back() == ' '))
            content.remove_suffix(1);
        constexpr size_t kLongest = 64;
        if (content.empty() || content.size() > kLongest)
            return {};
        char previous = '.';
        for (char c : content)
        {
            bool plain = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z');
            bool separator = (c == '.' || c == '-') && previous != '.' && previous != '-';
            if (!plain && !separator)
                return {};
            previous = c;
        }
        return std::string(content);
    }

    inline std::wstring FileName(std::string_view version)
    {
        if (version.empty())
            return kPlainFile;
        return std::wstring(kFilePrefix) + L"-" + std::wstring(version.begin(), version.end()) + L".dll";
    }

    // The version as one number for the tray's shared memory: only ever
    // compared for being another one. 0 for no version (a development build).
    constexpr long Number(std::string_view version)
    {
        if (version.empty())
            return 0;
        unsigned hash = 2166136261u;
        for (char c : version)
            hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
        long number = static_cast<long>(hash & 0x7FFFFFFFu);
        return number != 0 ? number : 1;
    }

    // This build's own.
#ifndef PI_VERSION
#define PI_VERSION ""
#endif
#ifdef PI_DIAGNOSTICS
    constexpr std::string_view kSuffix = "-diagnostics";
#else
    constexpr std::string_view kSuffix = "";
#endif
    inline std::string Own()
    {
        std::string version = PI_VERSION;
        return version.empty() ? version : version + std::string(kSuffix);
    }
}
