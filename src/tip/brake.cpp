#include "brake.h"
#include "../common/diagnostics.h"
#include "../common/logging.h"

#include <algorithm>
#include <atomic>
#include <iterator>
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
    constexpr ULONGLONG kWindowMs = 60 * 1000;

    Brake::Pauses g_pauses;
    std::atomic<void (*)(int)> g_tell{ nullptr };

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
}

namespace Brake
{
    bool Engaged()
    {
        return g_pauses.Engaged(GetTickCount64());
    }

    void Release()
    {
        g_pauses.Release(GetTickCount64());
    }

    void OnPause(void (*tell)(int minutes))
    {
        g_tell = tell;
    }

    int Pauses::Call(double ms, ULONGLONG now)
    {
        if (ms < kSlowMs || Engaged(now))
            return 0;
        AcquireSRWLockExclusive(&_lock);
        // The last kSlowCount slow calls: the oldest of them inside the
        // window means that many within it.
        _slowTimes[_slowNext] = now;
        _slowNext = (_slowNext + 1) % kSlowCount;
        ULONGLONG oldest = _slowTimes[_slowNext];
        int minutes = 0;
        // Another thread's call may have engaged it since the look above.
        if (!Engaged(now) && (ms >= kStopMs || (oldest != 0 && now - oldest <= kWindowMs)))
        {
            if (now - _until.load(std::memory_order_relaxed) >= kCalmMs)
                _next = 0;
            minutes = kMinutes[_next];
            _next = (std::min)(_next + 1, static_cast<int>(std::size(kMinutes)) - 1);
            // The pause starts over with counting.
            std::fill(std::begin(_slowTimes), std::end(_slowTimes), 0ULL);
            _until.store(now + minutes * 60ULL * 1000, std::memory_order_relaxed);
        }
        ReleaseSRWLockExclusive(&_lock);
        return minutes;
    }

    void Pauses::Release(ULONGLONG now)
    {
        AcquireSRWLockExclusive(&_lock);
        if (Engaged(now))
            _until.store(now, std::memory_order_relaxed);
        ReleaseSRWLockExclusive(&_lock);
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
        // Our own time on the app's thread, with the app's answers to what
        // we asked of it: against the lines that say the app made a key wait.
        std::wstring took = std::to_wstring(static_cast<int>(ms)) + L" ms";
        Logging::Debug(L"slow: " + std::wstring(_what) + L" took " + took);
        Diagnostics::Record(L"-", L"slow", { std::wstring_view(_what), std::wstring_view(took) });
        int minutes = g_pauses.Call(ms, GetTickCount64());
        if (minutes == 0)
            return;
        std::wstring pause = std::to_wstring(minutes) + L" min";
        Logging::Debug(L"BRAKE engaged: " + std::wstring(_what) + L" took " + took + L" - stepping aside in this app for " + pause);
        Diagnostics::Record(L"-", L"brake", { std::wstring_view(_what), std::wstring_view(took), std::wstring_view(pause) });
        if (auto tell = g_tell.load())
            tell(minutes);
    }

    bool InCall()
    {
        return t_depth > 0;
    }

    void ExcuseCurrent()
    {
        t_excused = true;
    }
}
