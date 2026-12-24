#pragma once

#include <cstdint>

// How well an app keeps up with the keys: for the diagnostics file (whether
// a word left uncorrected was the app's doing), and for how many keys an app
// can be sent at once. Times in milliseconds.
namespace AppLag
{
    // A wait this long is felt, and an app that keeps up never shows it.
    constexpr uint64_t kFeltMs = 300;
    // Longer than this is no wait for the app any more: the key typed
    // nothing, or the time isn't a key's.
    constexpr uint64_t kNoWaitMs = 60 * 1000;

    // Which waits are worth a line: an app that lags all the time must not
    // fill the file. One line, then for a while only a longer wait.
    class Sparse
    {
    public:
        bool Worth(uint64_t now, uint64_t waited)
        {
            constexpr uint64_t kQuietMs = 10 * 1000;
            if (waited < kFeltMs || waited > kNoWaitMs)
                return false;
            if (_recorded != 0 && now - _recordedAt < kQuietMs && waited <= _recorded)
                return false;
            _recorded = waited;
            _recordedAt = now;
            return true;
        }

    private:
        uint64_t _recorded = 0;
        uint64_t _recordedAt = 0;
    };

    // How long the app takes to show a key, from what it has shown: the
    // middle one of the times the last five keys took. A hang says nothing
    // about it - nothing comes for a while, then everything at once, and
    // after that the app may be as quick as before; a single key typed into
    // a hang looks like a slow app for that one key, a page that is slow
    // for every key looks like one for all of them.
    class Pace
    {
    public:
        void KeyTyped(uint64_t now)
        {
            ++_typed;
            _lastKeyAt = now;
        }
        // The app reported a changed text. missing: how many of the typed
        // keys it lacks (TypedKeysMissing).
        void Reported(uint64_t now, int missing)
        {
            if (missing < 0 || static_cast<uint64_t>(missing) > _typed)
            {
                _known = false;
                return;
            }
            uint64_t shown = _typed - static_cast<uint64_t>(missing);
            if (_known && shown > _shown && now >= _at)
            {
                // Catching up: that many keys since its last report. Or
                // keeping up: the one key typed since. Several keys at once
                // from a text that had them all: a hang, or two keys in one
                // report - no evidence.
                uint64_t gained = shown - _shown;
                if (_missing > 0)
                    Seen(static_cast<double>(now - _at) / static_cast<double>(gained), gained);
                else if (gained == 1 && missing == 0 && now >= _lastKeyAt)
                    Seen(static_cast<double>(now - _lastKeyAt), 1);
            }
            _known = true;
            _shown = shown;
            _missing = missing;
            _at = now;
        }
        // Keys we sent it ourselves: that many, shown after that long.
        void OwnKeys(uint64_t keys, uint64_t took)
        {
            if (keys > 0)
                Seen(static_cast<double>(took) / static_cast<double>(keys), keys);
        }
        // The caret went elsewhere, or the text changed otherwise: the next
        // report starts over. What is known of the pace stays.
        void Forget() { _known = false; }
        // Milliseconds a key; negative while nothing is known.
        double Ms() const
        {
            if (_count == 0)
                return -1.0;
            double sorted[kKeys];
            for (int i = 0; i < _count; ++i)
            {
                int at = i;
                for (; at > 0 && sorted[at - 1] > _seen[i]; --at)
                    sorted[at] = sorted[at - 1];
                sorted[at] = _seen[i];
            }
            // Of two or four the quicker middle one.
            return sorted[(_count - 1) / 2];
        }

    private:
        static constexpr int kKeys = 5;

        // That many keys took that long each.
        void Seen(double ms, uint64_t keys)
        {
            for (uint64_t key = 0; key < keys && key < static_cast<uint64_t>(kKeys); ++key)
            {
                _seen[_next] = ms;
                _next = (_next + 1) % kKeys;
                if (_count < kKeys)
                    ++_count;
            }
        }

        uint64_t _typed = 0;
        uint64_t _lastKeyAt = 0;
        bool _known = false;
        uint64_t _shown = 0;
        int _missing = 0;
        uint64_t _at = 0;
        double _seen[kKeys] = {};
        int _next = 0;
        int _count = 0;
    };

    // Keys typed that the app hasn't shown yet.
    class Unreported
    {
    public:
        void KeyTyped(uint64_t now)
        {
            if (_keys++ == 0)
                _since = now;
        }
        // The app reported a changed text: how long the first key typed
        // since its last report waited for that (0 without one), and how
        // many keys were typed meanwhile.
        uint64_t Reported(uint64_t now, int &keys)
        {
            keys = _keys;
            uint64_t waited = _keys > 0 ? now - _since : 0;
            _keys = 0;
            return waited;
        }
        // The caret went elsewhere, or a key that types nothing: what was
        // typed before isn't waited for.
        void Forget() { _keys = 0; }

    private:
        int _keys = 0;
        uint64_t _since = 0;
    };
}
