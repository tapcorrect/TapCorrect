#pragma once

#include <windows.h>

// The emergency brake: the
// text service runs on the app's own thread, so anything slow in it - or
// in an edit it asks the app for - holds up every key in that app. Each
// call from the app (a key, a text change) is timed; if they keep being
// slow, the text service steps aside in this process until the app
// restarts: no bar, no key taken, nothing replaced - typing goes straight
// to the app. A one-off pause (the app's own garbage collection, a page
// fault) doesn't trip it.
namespace Brake
{
    // Stepped aside in this process.
    bool Engaged();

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

    // The call under way did a one-time job that isn't typing (loading the
    // word lists on the first key in an app): it isn't counted.
    void ExcuseCurrent();
}
