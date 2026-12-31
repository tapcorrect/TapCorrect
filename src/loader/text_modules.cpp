#include "text_modules.h"
#include "loader_module.h"
#include "../common/installed_module.h"

#include <algorithm>
#include <deque>

namespace
{
    SRWLOCK g_lock = SRWLOCK_INIT;
    // A deque: what is in it never moves.
    std::deque<TextModules::Module> g_modules;

    const TextModules::Module *Find(const std::wstring &file)
    {
        auto found = std::find_if(g_modules.begin(), g_modules.end(), [&](const auto &module) { return module.file == file; });
        return found != g_modules.end() ? &*found : nullptr;
    }
}

const TextModules::Module *TextModules::Current()
{
    std::wstring folder = GetModuleDirectory();
    std::wstring file = ModuleVersion::FileName(ModuleVersion::Installed(folder));

    AcquireSRWLockShared(&g_lock);
    const Module *known = Find(file);
    ReleaseSRWLockShared(&g_lock);
    if (known != nullptr)
        return known;

    // By its full path, from the loader's own folder, and what it needs from
    // System32 only: nothing in the app's folder or on the search path.
    HMODULE library = LoadLibraryExW((folder + file).c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr)
        return nullptr;
    Module module;
    module.file = file;
    module.create = reinterpret_cast<ModuleContract::Create>(GetProcAddress(library, ModuleContract::kCreate));
    module.isQuiet = reinterpret_cast<ModuleContract::IsQuiet>(GetProcAddress(library, ModuleContract::kIsQuiet));
    if (module.create == nullptr || module.isQuiet == nullptr)
        return nullptr;

    AcquireSRWLockExclusive(&g_lock);
    // Another thread may have been faster.
    known = Find(file);
    if (known == nullptr)
    {
        try
        {
            known = &g_modules.emplace_back(std::move(module));
        }
        catch (...)
        {
            known = nullptr;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    return known;
}
