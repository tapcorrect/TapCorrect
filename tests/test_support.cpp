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
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach/mach.h>
#endif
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
#ifdef __APPLE__
    char file[4096];
    uint32_t size = sizeof(file);
    if (_NSGetExecutablePath(file, &size) != 0)
        return L"";
    std::wstring path = Utf8ToWide(std::filesystem::canonical(file).string());
#else
    std::wstring path = Utf8ToWide(std::filesystem::read_symlink("/proc/self/exe").string());
#endif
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

#ifdef __APPLE__

MemoryUse ProcessMemory()
{
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS)
        return {};
    return { info.resident_size / (1024.0 * 1024.0), info.resident_size_max / (1024.0 * 1024.0) };
}

#else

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
#endif

std::optional<CaseLanguage> ParseCaseLanguage(const std::wstring &field)
{
    CaseLanguage result;
    size_t slash = field.find(L'/');
    if (slash != std::wstring::npos)
        result.keyboard = field.substr(slash + 1);
    std::wstring codes = field.substr(0, slash);
    // "en<de": detected as English, German picked in the tray.
    if (size_t from = codes.find(L'<'); from != std::wstring::npos)
    {
        result.main = Languages::FromShortCode(codes.substr(from + 1));
        if (!result.main)
            return std::nullopt;
        codes[from] = L'+';
    }
    bool first = true;
    for (const std::wstring &code : Split(codes, L"+"))
    {
        std::optional<Languages::Language> language = Languages::FromShortCode(code);
        if (!language)
            return std::nullopt;
        if (first)
            result.language = *language;
        first = false;
        result.written |= Languages::Bit(*language);
    }
    return result;
}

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

KeyboardLayout ItalianKeyboard()
{
    // e grave, o grave, a grave and u grave are keys right of p and l.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', L'i', L'o', L'p', 0x00E8, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00F2, 0x00E0, 0x00F9, 0 };
    return KeyboardLayout(top, middle, L"zxcvbnm");
}

KeyboardLayout PortugueseKeyboard()
{
    // The c with cedilla right of "l", in Portugal and Brazil alike.
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00E7, 0 };
    return KeyboardLayout(L"qwertyuiop", middle, L"zxcvbnm");
}

KeyboardLayout FrenchKeyboard()
{
    // AZERTY; u grave is a key right of m. e acute, e grave, c cedilla and
    // a grave are on the number row, which autocorrect doesn't read.
    const wchar_t middle[] = { L'q', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', L'm', 0x00F9, 0 };
    return KeyboardLayout(L"azertyuiop", middle, L"wxcvbn");
}

KeyboardLayout SwedishKeyboard()
{
    // a ring is right of p, o and a umlaut right of l.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', L'i', L'o', L'p', 0x00E5, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00F6, 0x00E4, 0 };
    return KeyboardLayout(top, middle, L"zxcvbnm");
}

KeyboardLayout RussianKeyboard()
{
    const wchar_t top[] = { 0x0439, 0x0446, 0x0443, 0x043A, 0x0435, 0x043D, 0x0433, 0x0448, 0x0449, 0x0437, 0x0445, 0x044A, 0 };
    const wchar_t middle[] = { 0x0444, 0x044B, 0x0432, 0x0430, 0x043F, 0x0440, 0x043E, 0x043B, 0x0434, 0x0436, 0x044D, 0 };
    const wchar_t bottom[] = { 0x044F, 0x0447, 0x0441, 0x043C, 0x0438, 0x0442, 0x044C, 0x0431, 0x044E, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout UkrainianKeyboard()
{
    // As the Russian one, with i, ie and yi for yeru, e and the hard sign.
    const wchar_t top[] = { 0x0439, 0x0446, 0x0443, 0x043A, 0x0435, 0x043D, 0x0433, 0x0448, 0x0449, 0x0437, 0x0445, 0x0457, 0 };
    const wchar_t middle[] = { 0x0444, 0x0456, 0x0432, 0x0430, 0x043F, 0x0440, 0x043E, 0x043B, 0x0434, 0x0436, 0x0454, 0 };
    const wchar_t bottom[] = { 0x044F, 0x0447, 0x0441, 0x043C, 0x0438, 0x0442, 0x044C, 0x0431, 0x044E, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout TurkishKeyboard()
{
    // Turkish Q: the i without a dot where others have i, the dotted one
    // right of s with cedilla.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', 0x0131, L'o', L'p', 0x011F, 0x00FC, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x015F, L'i', 0 };
    const wchar_t bottom[] = { L'z', L'x', L'c', L'v', L'b', L'n', L'm', 0x00F6, 0x00E7, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout CzechKeyboard()
{
    // QWERTZ with u acute and u with ring; the other marked letters are on
    // the number row, which is no letter row here.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'z', L'u', L'i', L'o', L'p', 0x00FA, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x016F, 0 };
    return KeyboardLayout(top, middle, L"yxcvbnm");
}

KeyboardLayout RomanianKeyboard()
{
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', L'i', L'o', L'p', 0x0103, 0x00EE, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x0219, 0x021B, 0x00E2, 0 };
    return KeyboardLayout(top, middle, L"zxcvbnm");
}

KeyboardLayout GreekKeyboard()
{
    // The question mark is where others have q; the tonos is a dead key
    // right of lambda.
    const wchar_t top[] = { L';', 0x03C2, 0x03B5, 0x03C1, 0x03C4, 0x03C5, 0x03B8, 0x03B9, 0x03BF, 0x03C0, 0 };
    const wchar_t middle[] = { 0x03B1, 0x03C3, 0x03B4, 0x03C6, 0x03B3, 0x03B7, 0x03BE, 0x03BA, 0x03BB, 0 };
    const wchar_t bottom[] = { 0x03B6, 0x03C7, 0x03C8, 0x03C9, 0x03B2, 0x03BD, 0x03BC, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout HebrewKeyboard()
{
    // Marks where others have q and w.
    const wchar_t top[] = { L'/', L'\'', 0x05E7, 0x05E8, 0x05D0, 0x05D8, 0x05D5, 0x05DF, 0x05DD, 0x05E4, 0 };
    const wchar_t middle[] = { 0x05E9, 0x05D3, 0x05D2, 0x05DB, 0x05E2, 0x05D9, 0x05D7, 0x05DC, 0x05DA, 0x05E3, 0 };
    const wchar_t bottom[] = { 0x05D6, 0x05E1, 0x05D1, 0x05D4, 0x05E0, 0x05DE, 0x05E6, 0x05EA, 0x05E5, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout ArabicKeyboard()
{
    // The fifth key of the bottom row writes two letters, lam and alef;
    // Windows names it after its Latin letter.
    const wchar_t top[] = { 0x0636, 0x0635, 0x062B, 0x0642, 0x0641, 0x063A, 0x0639, 0x0647, 0x062E, 0x062D, 0x062C, 0x062F, 0 };
    const wchar_t middle[] = { 0x0634, 0x0633, 0x064A, 0x0628, 0x0644, 0x0627, 0x062A, 0x0646, 0x0645, 0x0643, 0x0637, 0 };
    const wchar_t bottom[] = { 0x0626, 0x0621, 0x0624, 0x0631, L'b', 0x0649, 0x0629, 0x0648, 0x0632, 0x0638, 0 };
    return KeyboardLayout(top, middle, bottom);
}

KeyboardLayout DanishKeyboard()
{
    // a ring right of p; ae, then o with stroke, right of l.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', L'i', L'o', L'p', 0x00E5, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00E6, 0x00F8, 0 };
    return KeyboardLayout(top, middle, L"zxcvbnm");
}

KeyboardLayout NorwegianKeyboard()
{
    // As the Danish one, with those two the other way round.
    const wchar_t top[] = { L'q', L'w', L'e', L'r', L't', L'y', L'u', L'i', L'o', L'p', 0x00E5, 0 };
    const wchar_t middle[] = { L'a', L's', L'd', L'f', L'g', L'h', L'j', L'k', L'l', 0x00F8, 0x00E6, 0 };
    return KeyboardLayout(top, middle, L"zxcvbnm");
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
        : name == L"it" ? ItalianKeyboard() : name == L"pt" ? PortugueseKeyboard()
        : name == L"fr" ? FrenchKeyboard()
        : name == L"ru" ? RussianKeyboard() : name == L"uk" ? UkrainianKeyboard() : name == L"tr" ? TurkishKeyboard()
        : name == L"cs" ? CzechKeyboard() : name == L"ro" ? RomanianKeyboard() : name == L"el" ? GreekKeyboard()
        : name == L"he" ? HebrewKeyboard() : name == L"ar" ? ArabicKeyboard()
        : name == L"da" ? DanishKeyboard() : name == L"nb" ? NorwegianKeyboard()
        : name == L"sv" ? SwedishKeyboard() : name == L"swiss" ? SwissKeyboard() : KeyboardLayout::Qwerty();
}
