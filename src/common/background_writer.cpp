#include "background_writer.h"

#include <windows.h>
#include <deque>

namespace
{
    SRWLOCK g_lock = SRWLOCK_INIT;
    std::deque<std::function<void()>> g_queue;
    // A drain is pending or running; only one at a time keeps the order.
    bool g_draining = false;

    // Runs everything queued, then reports the queue empty - under the
    // lock, so a write queued in between starts a new drain instead of
    // being left behind.
    void DrainQueue()
    {
        for (;;)
        {
            std::function<void()> write;
            AcquireSRWLockExclusive(&g_lock);
            if (g_queue.empty())
            {
                g_draining = false;
                ReleaseSRWLockExclusive(&g_lock);
                return;
            }
            write = std::move(g_queue.front());
            g_queue.pop_front();
            ReleaseSRWLockExclusive(&g_lock);
            try
            {
                write();
            }
            catch (...)
            {
                // A failed write is dropped, as a timed-out lock always was.
            }
        }
    }

    void CALLBACK Drain(PTP_CALLBACK_INSTANCE instance, void *context)
    {
        DrainQueue();
        // The reference Queue took on this module, released only once this
        // callback has returned - the code it runs is still ours until then.
        if (context != nullptr)
            FreeLibraryWhenCallbackReturns(instance, static_cast<HMODULE>(context));
    }
}

namespace BackgroundWriter
{
    void Queue(std::function<void()> write)
    {
        bool start = false;
        AcquireSRWLockExclusive(&g_lock);
        try
        {
            g_queue.push_back(std::move(write));
            if (!g_draining)
                start = g_draining = true;
        }
        catch (...)
        {
            ReleaseSRWLockExclusive(&g_lock);
            return;
        }
        ReleaseSRWLockExclusive(&g_lock);
        if (!start)
            return;

        // Keep this module loaded while the drain is pending (COM may unload
        // a text service's DLL once it says it can be). Not needed in an
        // .exe, which isn't unloaded.
        HMODULE self = nullptr;
        bool inDll = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                         reinterpret_cast<LPCWSTR>(&DrainQueue), &self) &&
                     self != GetModuleHandleW(nullptr);
        if (!inDll && self != nullptr)
        {
            FreeLibrary(self);
            self = nullptr;
        }
        if (!TrySubmitThreadpoolCallback(Drain, self, nullptr))
        {
            // No thread pool: write here, as before.
            if (self != nullptr)
                FreeLibrary(self);
            DrainQueue();
        }
    }
}
