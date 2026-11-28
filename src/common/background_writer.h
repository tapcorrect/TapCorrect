#pragma once

#include <functional>

// Writes that must never hold up typing: appending a learned word or a
// diagnostics line on the app's thread, inside the key handler, would wait
// for the other processes' file lock. Queue()
// hands them to a thread-pool thread and returns at once; they run one
// after another, in the order queued, so a learned word and its "-word"
// take-back never swap. In a DLL the module stays loaded until the queue
// is empty (a reference held while a drain is pending).
namespace BackgroundWriter
{
    void Queue(std::function<void()> write);
}
