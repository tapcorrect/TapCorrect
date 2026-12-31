#pragma once

#include "../common/module_contract.h"

#include <string>

// The text services loaded into this process, one per version.
//
// None is ever unloaded: a thread hook, a window or a queued call may still
// lead into it long after its last object is gone, and that would take the
// app down. An unused one costs address space, no memory of its own to speak
// of - its word lists go with its last object.
namespace TextModules
{
    struct Module
    {
        std::wstring file;
        ModuleContract::Create create = nullptr;
        ModuleContract::IsQuiet isQuiet = nullptr;
    };

    // The one that is installed now, loaded if it isn't yet; nullptr if it
    // can't be. The pointer stays valid.
    const Module *Current();
}
