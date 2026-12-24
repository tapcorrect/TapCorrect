#include "brake.h"
#include "../common/diagnostics.h"
#include "../common/logging.h"

#include <atomic>
#include <string>

namespace
{
    // A call this slow counts; this many of them within the window, or a
    // single one past kStopMs, and the brake engages. A key that takes
    // 150 ms is felt; the engine itself takes well under 1 ms a word.
    // Debug builds are about ten times slower throughout.
#ifdef _DEBUG
    constexpr double kScale = 10.0;
#else
    constexpr double kScale = 1.0;
#endif
    constexpr double kSlowMs = 150.0 * kScale;
    constexpr double kStopMs = 1000.0 * kScale;
    constexpr int kSlowCount = 3;
    constexpr ULONGLONG kWindowMs = 60 * 1000;

    std::atomic<bool> g_engaged{ false };
    SRWLOCK g_lock = SRWLOCK_INIT;
    ULONGLONG g_slowTimes[kSlowCount] = {};
    int g_slowNext = 0;

    thread_local int t_depth = 0;
    thread_local bool t_excused = false;

    double Frequency()
    {
        static const double frequency = []
        {
            LARGE_INTEGER f{};
            QueryPerformanceFrequency(&f);
            return static_cast<double>(f.QuadPart);
        }();
        return frequency;
    }

    void Engage(const wchar_t *what, double ms, int slowCalls)
    {
        if (g_engaged.exchange(true))
            return;
        std::wstring took = std::to_wstring(static_cast<int>(ms)) + L" ms";
        std::wstring calls = std::to_wstring(slowCalls);
        Logging::Debug(L"BRAKE engaged: " + std::wstring(what) + L" took " + took + L" (" + calls +
            L" slow calls) - stepping aside in this app until it restarts");
        Diagnostics::Record(L"-", L"brake", { std::wstring_view(what), std::wstring_view(took), std::wstring_view(calls) });
    }
}

namespace Brake
{
    bool Engaged()
    {
        return g_engaged.load(std::memory_order_relaxed);
    }

    Timer::Timer(const wchar_t *what)
        : _what(what), _outermost(t_depth++ == 0)
    {
        if (_outermost)
        {
            t_excused = false;
            QueryPerformanceCounter(&_start);
        }
    }

    Timer::~Timer()
    {
        --t_depth;
        if (!_outermost || t_excused || Engaged())
            return;
        LARGE_INTEGER end{};
        QueryPerformanceCounter(&end);
        double ms = static_cast<double>(end.QuadPart - _start.QuadPart) * 1000.0 / Frequency();
        if (ms < kSlowMs)
            return;
        if (ms >= kStopMs)
        {
            Engage(_what, ms, 1);
            return;
        }
        // The last kSlowCount slow calls: the oldest of them inside the
        // window means that many within it.
        ULONGLONG now = GetTickCount64();
        AcquireSRWLockExclusive(&g_lock);
        g_slowTimes[g_slowNext] = now;
        g_slowNext = (g_slowNext + 1) % kSlowCount;
        ULONGLONG oldest = g_slowTimes[g_slowNext];
        ReleaseSRWLockExclusive(&g_lock);
        Logging::Debug(L"slow: " + std::wstring(_what) + L" took " + std::to_wstring(static_cast<int>(ms)) + L" ms");
        // Our own time on the app's thread, with the app's answers to what
        // we asked of it: against the lines that say the app made a key wait.
        std::wstring took = std::to_wstring(static_cast<int>(ms)) + L" ms";
        Diagnostics::Record(L"-", L"slow", { std::wstring_view(_what), std::wstring_view(took) });
        if (oldest != 0 && now - oldest <= kWindowMs)
            Engage(_what, ms, kSlowCount);
    }

    void ExcuseCurrent()
    {
        t_excused = true;
    }
}
