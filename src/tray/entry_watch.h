#pragma once

#include <windows.h>
#include <string>

// Watches one registry key that a program deletes and writes anew (an
// installer's entry in "Installed apps").
namespace EntryWatch
{
    // Calls look() once at the start and after every change, until it
    // returns false. The watch is set before each look: a change from then
    // on ends the wait, one from before is there to be seen. The other way
    // round, an entry written anew between the wake-up for its deletion and
    // the next watch goes unnoticed.
    template <typename Look>
    void Run(HKEY root, const std::wstring &parent, const std::wstring &name, Look look)
    {
        const std::wstring path = parent + L"\\" + name;
        HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (changed == nullptr)
            return;
        for (;;)
        {
            // The entry, or its parent while there is none.
            HKEY key = nullptr;
            bool entry = RegOpenKeyExW(root, path.c_str(), 0, KEY_NOTIFY | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS;
            if (!entry && RegOpenKeyExW(root, parent.c_str(), 0, KEY_NOTIFY | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
                break;
            LSTATUS status = RegNotifyChangeKeyValue(key, FALSE,
                entry ? REG_NOTIFY_CHANGE_LAST_SET : REG_NOTIFY_CHANGE_NAME, changed, TRUE);
            if (status != ERROR_SUCCESS)
            {
                RegCloseKey(key);
                // Deleted since it was opened: once more. Not a tight loop.
                if (status != ERROR_KEY_DELETED)
                    break;
                Sleep(10);
                continue;
            }
            // Written between the two opens: the parent's watch wouldn't
            // hear of its values.
            HKEY written = nullptr;
            if (!entry && RegOpenKeyExW(root, path.c_str(), 0, KEY_NOTIFY | KEY_WOW64_64KEY, &written) == ERROR_SUCCESS)
            {
                RegCloseKey(written);
                RegCloseKey(key);
                // Closing a watched key signals its event.
                ResetEvent(changed);
                continue;
            }
            bool more = look();
            if (more)
                WaitForSingleObject(changed, INFINITE);
            RegCloseKey(key);
            if (!more)
                break;
            // Not the signal of closing the key.
            ResetEvent(changed);
        }
        CloseHandle(changed);
    }
}
