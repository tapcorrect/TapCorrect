#include "test_support.h"

#include "../src/prediction/utf8.h"

#include <cstdio>
#include <cwchar>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>
#endif

namespace
{
    int g_failures = 0;
    int g_passes = 0;
}

void Check(const std::wstring &what, bool ok)
{
    if (ok)
    {
        ++g_passes;
        return;
    }
    ++g_failures;
    wprintf(L"  FAIL  %ls\n", Show(what).c_str());
}

int PassedChecks()
{
    return g_passes;
}

int FailedChecks()
{
    return g_failures;
}

std::wstring Show(const std::wstring &text)
{
    std::wstring out;
    for (wchar_t c : text)
    {
        if (c == L'\n')
            out += L"\\n";
        else if (c >= 0x20 && c < 0x7F)
            out += c;
        else
        {
            wchar_t buf[16];
            std::swprintf(buf, 16, L"\\u{%04X}", static_cast<unsigned>(c));
            out += buf;
        }
    }
    return out;
}

#ifdef _WIN32

std::optional<std::wstring> Env(const wchar_t *name)
{
    wchar_t value[256];
    DWORD length = GetEnvironmentVariableW(name, value, 256);
    if (length == 0 || length >= 256)
        return std::nullopt;
    return std::wstring(value, length);
}

std::wstring ExecutableFolder()
{
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring folder(path);
    folder.resize(folder.find_last_of(L"\\/") + 1);
    return folder;
}

std::wstring TempFolder()
{
    wchar_t temp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, temp);
    return temp;
}

wchar_t PathSeparator()
{
    return L'\\';
}

unsigned long ProcessId()
{
    return GetCurrentProcessId();
}

MemoryUse ProcessMemory()
{
    PROCESS_MEMORY_COUNTERS memory{};
    GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory));
    return { memory.WorkingSetSize / (1024.0 * 1024.0), memory.PeakWorkingSetSize / (1024.0 * 1024.0) };
}

#else

std::optional<std::wstring> Env(const wchar_t *name)
{
    const char *value = std::getenv(WideToUtf8(name).c_str());
    if (value == nullptr || *value == 0)
        return std::nullopt;
    return Utf8ToWide(value);
}

std::wstring ExecutableFolder()
{
    std::wstring path = Utf8ToWide(std::filesystem::read_symlink("/proc/self/exe").string());
    path.resize(path.find_last_of(L'/') + 1);
    return path;
}

std::wstring TempFolder()
{
    std::wstring temp = Utf8ToWide(std::filesystem::temp_directory_path().string());
    if (temp.empty() || temp.back() != L'/')
        temp += L'/';
    return temp;
}

wchar_t PathSeparator()
{
    return L'/';
}

unsigned long ProcessId()
{
    return static_cast<unsigned long>(getpid());
}

MemoryUse ProcessMemory()
{
    // VmRSS and VmHWM in /proc/self/status, in kB: what the working set
    // and its peak are on Windows.
    MemoryUse use;
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
    {
        if (line.starts_with("VmRSS:"))
            use.now = std::atof(line.c_str() + 6) / 1024.0;
        else if (line.starts_with("VmHWM:"))
            use.peak = std::atof(line.c_str() + 6) / 1024.0;
    }
    return use;
}

#endif

std::vector<std::wstring> Split(const std::wstring &line, const std::wstring &separator)
{
    std::vector<std::wstring> fields;
    size_t start = 0;
    for (;;)
    {
        size_t at = line.find(separator, start);
        if (at == std::wstring::npos)
        {
            fields.push_back(line.substr(start));
            return fields;
        }
        fields.push_back(line.substr(start, at - start));
        start = at + separator.size();
    }
}

std::wstring Unescape(const std::wstring &field)
{
    std::wstring out;
    for (size_t i = 0; i < field.size(); ++i)
    {
        if (field[i] == L'\\' && i + 1 < field.size() && field[i + 1] == L'n')
        {
            out += L'\n';
            ++i;
        }
        else
        {
            out += field[i];
        }
    }
    return out;
}

KeyboardLayout SpanishKeyboard()
{
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00F1, 0 };
    return KeyboardLayout(L"qwertyuiop", middle, L"zxcvbnm");
}

KeyboardLayout SwissKeyboard()
{
    KeyboardLayout keyboard = KeyboardLayout::Qwertz();
    keyboard.SetWritesSharpS(false);
    return keyboard;
}

KeyboardLayout KeyboardNamed(const std::wstring &name)
{
    return name == L"qwertz" ? KeyboardLayout::Qwertz() : name == L"es" ? SpanishKeyboard()
        : name == L"swiss" ? SwissKeyboard() : KeyboardLayout::Qwerty();
}
