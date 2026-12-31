#pragma once

#include <windows.h>
#include <atomic>

// The emergency brake: the
// text service runs on the app's own thread, so anything slow in it - or
// in an edit it asks the app for - holds up every key in that app. Each
// call from the app (a key, a text change) is timed; if they keep being
// slow, the text service steps aside in this process for a while: no bar,
// no key taken, nothing replaced - typing goes straight to the app. A
// one-off pause (the app's own garbage collection, a page fault) doesn't
// trip it.
namespace Brake
{
    // When it engages and for how long, by the times it is given (one per
    // process below; its own type for the tests).
    class Pauses
    {
    public:
        // A call that took ms, over at now (a tick count). Returns the
        // minutes the text service steps aside for from now on, 0 for not.
        int Call(double ms, ULONGLONG now);
        // Ends a pause early; the next one is as long as it would have been.
        void Release(ULONGLONG now);
        bool Engaged(ULONGLONG now) const { return now < _until.load(std::memory_order_relaxed); }

        // A slow spell is mostly the PC's (a build, an update running):
        // one minute. An app that is slow again right after is left alone
        // longer each time, until it has gone well for half an hour.
        static constexpr int kMinutes[] = { 1, 5, 15 };
        static constexpr ULONGLONG kCalmMs = 30 * 60 * 1000;
        static constexpr int kSlowCount = 3;

    private:
        SRWLOCK _lock = SRWLOCK_INIT;
        std::atomic<ULONGLONG> _until{ 0 };
        ULONGLONG _slowTimes[kSlowCount] = {};
        int _slowNext = 0;
        int _next = 0; // in kMinutes
    };

    // Stepped aside in this process right now.
    bool Engaged();
    // Ends the pause: the text service was switched on again, or the tray restarted.
    void Release();
    // Called on the app's thread when it engages, with the minutes: must
    // not wait for anything.
    void OnPause(void (*tell)(int minutes));

    // Times one call from the app, outermost only (an edit session of ours
    // runs our own OnEndEdit inside a key - that's the same call).
    class Timer
    {
    public:
        explicit Timer(const wchar_t *what);
        ~Timer();
        Timer(const Timer &) = delete;
        Timer &operator=(const Timer &) = delete;

    private:
        const wchar_t *_what;
        LARGE_INTEGER _start{};
        bool _outermost;
    };

    // Whether a timed call is under way on this thread.
    bool InCall();

    // The call under way did a one-time job that isn't typing (loading the
    // word lists on the first key in an app): it isn't counted.
    void ExcuseCurrent();
}
