// Diagnostics for a crash, without a full debugger, using our own PDB:
//
//   symresolve <dllpath> <hexOffset>
//     Resolves a module-relative crash offset (as Windows Error Reporting /
//     Event Viewer "Application Error" events report it) to function and
//     source file:line.
//
//   symresolve --dump <file.dmp> [<folder with PredictiveInputTIP.dll + .pdb>]
//     Reads a minidump (Windows Error Reporting's LocalDumps, as the sandbox
//     collects them - see scripts\sandbox_inside.ps1): the exception (code,
//     address, module + offset), then the crashed thread's stack - walked
//     with DbgHelp as far as the modules can be loaded from this PC (Windows'
//     own are the same build as the sandbox's), and after that every value
//     on the stack that points into a module, since the walk stops at the
//     first module this PC has in another version (Edge's). Our own
//     addresses come with function and file:line.
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#pragma comment(lib, "dbghelp.lib")

namespace
{
    struct Module
    {
        DWORD64 base = 0;
        DWORD size = 0;
        std::wstring path;   // as in the dump
        std::wstring name;   // file name
        bool loaded = false; // symbols loaded on this PC
    };

    struct Range
    {
        DWORD64 start = 0;
        DWORD64 size = 0;
        const BYTE *data = nullptr;
    };

    const BYTE *g_dump = nullptr;
    std::vector<Module> g_modules;
    std::vector<Range> g_ranges;
    HANDLE g_process = nullptr;

    const Module *ModuleOf(DWORD64 address)
    {
        for (const Module &module : g_modules)
        {
            if (address >= module.base && address < module.base + module.size)
                return &module;
        }
        return nullptr;
    }

    bool ReadDump(DWORD64 address, void *buffer, size_t size)
    {
        for (const Range &range : g_ranges)
        {
            if (address >= range.start && address + size <= range.start + range.size)
            {
                memcpy(buffer, range.data + (address - range.start), size);
                return true;
            }
        }
        return false;
    }

    BOOL CALLBACK ReadMemoryRoutine(HANDLE, DWORD64 address, PVOID buffer, DWORD size, LPDWORD read)
    {
        if (!ReadDump(address, buffer, size))
            return FALSE;
        *read = size;
        return TRUE;
    }

    // "module+offset", with function and file:line where the symbols loaded.
    std::wstring Describe(DWORD64 address)
    {
        const Module *module = ModuleOf(address);
        if (module == nullptr)
            return L"?";
        wchar_t text[512];
        swprintf_s(text, L"%s+0x%llx", module->name.c_str(), address - module->base);
        std::wstring out = text;
        if (!module->loaded)
            return out;
        char buffer[sizeof(SYMBOL_INFOW) + MAX_SYM_NAME * sizeof(wchar_t)] = {};
        PSYMBOL_INFOW symbol = reinterpret_cast<PSYMBOL_INFOW>(buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
        symbol->MaxNameLen = MAX_SYM_NAME;
        DWORD64 displacement = 0;
        if (SymFromAddrW(g_process, address, &displacement, symbol))
        {
            swprintf_s(text, L"  %s+0x%llx", symbol->Name, displacement);
            out += text;
        }
        DWORD lineDisplacement = 0;
        IMAGEHLP_LINEW64 line{};
        line.SizeOfStruct = sizeof(line);
        if (SymGetLineFromAddrW64(g_process, address, &lineDisplacement, &line))
        {
            swprintf_s(text, L"  %s:%lu", line.FileName, line.LineNumber);
            out += text;
        }
        return out;
    }

    std::wstring DumpString(RVA rva)
    {
        const MINIDUMP_STRING *s = reinterpret_cast<const MINIDUMP_STRING *>(g_dump + rva);
        return std::wstring(s->Buffer, s->Length / sizeof(wchar_t));
    }

    int ReadMinidump(const wchar_t *path, const wchar_t *ourFolder)
    {
        HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            wprintf(L"can't open %s (%lu)\n", path, GetLastError());
            return 1;
        }
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        g_dump = static_cast<const BYTE *>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        if (g_dump == nullptr)
        {
            wprintf(L"can't map %s (%lu)\n", path, GetLastError());
            return 1;
        }
        PVOID base = const_cast<BYTE *>(g_dump);
        PMINIDUMP_DIRECTORY directory = nullptr;
        PVOID stream = nullptr;
        ULONG streamSize = 0;

        // Modules.
        if (MiniDumpReadDumpStream(base, ModuleListStream, &directory, &stream, &streamSize))
        {
            const MINIDUMP_MODULE_LIST *list = static_cast<const MINIDUMP_MODULE_LIST *>(stream);
            for (ULONG32 i = 0; i < list->NumberOfModules; ++i)
            {
                const MINIDUMP_MODULE &m = list->Modules[i];
                Module module;
                module.base = m.BaseOfImage;
                module.size = m.SizeOfImage;
                module.path = DumpString(m.ModuleNameRva);
                size_t slash = module.path.find_last_of(L"\\/");
                module.name = slash == std::wstring::npos ? module.path : module.path.substr(slash + 1);
                g_modules.push_back(module);
            }
        }
        // Memory: full dumps list it in one way, minidumps in another.
        if (MiniDumpReadDumpStream(base, Memory64ListStream, &directory, &stream, &streamSize))
        {
            const MINIDUMP_MEMORY64_LIST *list = static_cast<const MINIDUMP_MEMORY64_LIST *>(stream);
            RVA64 rva = list->BaseRva;
            for (ULONG64 i = 0; i < list->NumberOfMemoryRanges; ++i)
            {
                const MINIDUMP_MEMORY_DESCRIPTOR64 &d = list->MemoryRanges[i];
                g_ranges.push_back({ d.StartOfMemoryRange, d.DataSize, g_dump + rva });
                rva += d.DataSize;
            }
        }
        if (MiniDumpReadDumpStream(base, MemoryListStream, &directory, &stream, &streamSize))
        {
            const MINIDUMP_MEMORY_LIST *list = static_cast<const MINIDUMP_MEMORY_LIST *>(stream);
            for (ULONG32 i = 0; i < list->NumberOfMemoryRanges; ++i)
            {
                const MINIDUMP_MEMORY_DESCRIPTOR &d = list->MemoryRanges[i];
                g_ranges.push_back({ d.StartOfMemoryRange, d.Memory.DataSize, g_dump + d.Memory.Rva });
            }
        }

        // Symbols: our DLL from the folder given (the dump knows it under the
        // sandbox's path), Windows' own modules from their own paths.
        g_process = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(0x5A5A));
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        SymInitializeW(g_process, nullptr, FALSE);
        for (Module &module : g_modules)
        {
            std::wstring where;
            // An installed text service has its version in the name.
            if (_wcsicmp(module.name.c_str(), L"PredictiveInputTIP.dll") == 0 && ourFolder != nullptr)
                where = std::wstring(ourFolder) + L"\\" + module.name;
            else if (_wcsnicmp(module.name.c_str(), L"PredictiveInputText", 19) == 0 && ourFolder != nullptr)
                where = std::wstring(ourFolder) + L"\\PredictiveInputText.dll";
            else if (_wcsnicmp(module.path.c_str(), L"C:\\Windows\\", 11) == 0)
                where = module.path;
            else
                continue;
            if (GetFileAttributesW(where.c_str()) == INVALID_FILE_ATTRIBUTES)
                continue;
            module.loaded = SymLoadModuleExW(g_process, nullptr, where.c_str(), nullptr, module.base, module.size, nullptr, 0) != 0;
        }

        // The exception.
        if (!MiniDumpReadDumpStream(base, ExceptionStream, &directory, &stream, &streamSize))
        {
            wprintf(L"no exception in this dump\n");
            return 1;
        }
        const MINIDUMP_EXCEPTION_STREAM *exception = static_cast<const MINIDUMP_EXCEPTION_STREAM *>(stream);
        DWORD64 crashAddress = exception->ExceptionRecord.ExceptionAddress;
        wprintf(L"exception 0x%08lx in thread %lu at %s\n", exception->ExceptionRecord.ExceptionCode, exception->ThreadId,
            Describe(crashAddress).c_str());
        if (exception->ExceptionRecord.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && exception->ExceptionRecord.NumberParameters >= 2)
        {
            wprintf(L"  access violation: %s address 0x%llx\n",
                exception->ExceptionRecord.ExceptionInformation[0] == 0 ? L"reading" : L"writing",
                exception->ExceptionRecord.ExceptionInformation[1]);
        }

        // The crashed thread's context and stack.
        CONTEXT context{};
        if (exception->ThreadContext.DataSize >= sizeof(CONTEXT))
            memcpy(&context, g_dump + exception->ThreadContext.Rva, sizeof(CONTEXT));
        DWORD64 stackStart = 0, stackEnd = 0;
        if (MiniDumpReadDumpStream(base, ThreadListStream, &directory, &stream, &streamSize))
        {
            const MINIDUMP_THREAD_LIST *list = static_cast<const MINIDUMP_THREAD_LIST *>(stream);
            for (ULONG32 i = 0; i < list->NumberOfThreads; ++i)
            {
                const MINIDUMP_THREAD &t = list->Threads[i];
                if (t.ThreadId != exception->ThreadId)
                    continue;
                stackStart = t.Stack.StartOfMemoryRange;
                stackEnd = stackStart + t.Stack.Memory.DataSize;
                g_ranges.push_back({ stackStart, t.Stack.Memory.DataSize, g_dump + t.Stack.Memory.Rva });
                if (exception->ThreadContext.DataSize < sizeof(CONTEXT) && t.ThreadContext.DataSize >= sizeof(CONTEXT))
                    memcpy(&context, g_dump + t.ThreadContext.Rva, sizeof(CONTEXT));
            }
        }
        wprintf(L"stack 0x%llx-0x%llx, rsp 0x%llx\n\nwalked:\n", stackStart, stackEnd, context.Rsp);

        STACKFRAME64 frame{};
        frame.AddrPC.Offset = context.Rip;
        frame.AddrPC.Mode = AddrModeFlat;
        frame.AddrFrame.Offset = context.Rbp;
        frame.AddrFrame.Mode = AddrModeFlat;
        frame.AddrStack.Offset = context.Rsp;
        frame.AddrStack.Mode = AddrModeFlat;
        for (int i = 0; i < 64; ++i)
        {
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, g_process, reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(1)), &frame, &context,
                    ReadMemoryRoutine, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0)
            {
                break;
            }
            wprintf(L"  %s\n", Describe(frame.AddrPC.Offset).c_str());
        }

        wprintf(L"\non the stack (every value that points into a module, from rsp up):\n");
        int shown = 0;
        for (DWORD64 at = context.Rsp & ~7ull; at + 8 <= stackEnd && shown < 300; at += 8)
        {
            DWORD64 value = 0;
            if (!ReadDump(at, &value, sizeof(value)))
                break;
            if (ModuleOf(value) == nullptr)
                continue;
            wprintf(L"  rsp+0x%-5llx %s\n", at - context.Rsp, Describe(value).c_str());
            ++shown;
        }
        SymCleanup(g_process);
        return 0;
    }
}

int wmain(int argc, wchar_t **argv)
{
    if (argc >= 3 && wcscmp(argv[1], L"--dump") == 0)
        return ReadMinidump(argv[2], argc >= 4 ? argv[3] : nullptr);

    if (argc < 3)
    {
        wprintf(L"usage: symresolve <dllpath> <hexOffset>\n       symresolve --dump <file.dmp> [<folder with our .dll and .pdb files>]\n");
        return 1;
    }

    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    if (!SymInitializeW(process, nullptr, FALSE))
    {
        wprintf(L"SymInitializeW failed: %lu\n", GetLastError());
        return 1;
    }

    constexpr DWORD64 kFakeBase = 0x10000000;
    DWORD64 base = SymLoadModuleExW(process, nullptr, argv[1], nullptr, kFakeBase, 0, nullptr, 0);
    if (base == 0)
    {
        wprintf(L"SymLoadModuleExW failed: %lu\n", GetLastError());
        return 1;
    }

    DWORD64 offset = wcstoull(argv[2], nullptr, 16);
    DWORD64 address = base + offset;

    DWORD lineDisplacement = 0;
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    if (SymGetLineFromAddrW64(process, address, &lineDisplacement, &line))
        wprintf(L"%s:%lu\n", line.FileName, line.LineNumber);
    else
        wprintf(L"SymGetLineFromAddrW64 failed: %lu\n", GetLastError());

    DWORD64 symDisplacement = 0;
    char buffer[sizeof(SYMBOL_INFO) + MAX_SYM_NAME * sizeof(char)] = {};
    PSYMBOL_INFO symbol = reinterpret_cast<PSYMBOL_INFO>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = MAX_SYM_NAME;
    if (SymFromAddr(process, address, &symDisplacement, symbol))
        wprintf(L"function: %hs+0x%llx\n", symbol->Name, symDisplacement);

    SymCleanup(process);
    return 0;
}
