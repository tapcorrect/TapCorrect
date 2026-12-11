#pragma once

#include <windows.h>
#include <string>
#include <string_view>

// Where the learned words (src/prediction/learned_words.h) live:
// %LOCALAPPDATA%\PredictiveInput\learned_words.txt, one per Windows user,
// shared by every app the text service runs in and by the tray app (which
// lists and removes them). Plain UTF-8, one word per line, one line each
// time the word was kept.
//
// While typing, the file is only ever appended to (one short line - rare,
// only when a word is learned); the tray app rewrites it when the user
// removes words. A named mutex keeps the two apart. The tray watches the
// folder and publishes a version number in shared memory
// (LanguageState::LearnedWordsVersion); every text service instance
// re-reads the file only when that changed, so nothing touches the disk
// per keystroke.
//
// Only the tray app creates the folder and the file. A packaged (MSIX) app
// such as Windows 11 Notepad that *creates* a
// file or folder under AppData gets it in a private per-app copy nobody
// else sees, while changes to an *existing* file go to the real one
// (Microsoft's MSIX docs, "AppData operations") - so the text service only
// ever appends to the file the tray made.
namespace LearnedWordsFile
{
    std::wstring Path();

    // Tray app only: the folder and an empty file, created if they don't
    // exist yet. Returns the folder; empty if it can't be created.
    std::wstring EnsureFile();

    // The whole file; empty if there's none (nothing learned yet).
    std::string Read();

    // Appends one line for word to the existing file - never creates it
    // (see above). False if that failed (the word then only counts in this
    // process until it restarts).
    bool Append(std::wstring_view word);
    // The same for the line that takes one of them back (Ctrl+Z right after
    // the word was learned - see LearnedWords).
    bool TakeBack(std::wstring_view word);
    // Either one: appends a whole line, as above.
    bool AppendLine(const std::string &line);

    // Tray app only: replaces the whole file (after the user removed
    // words). Written to a temporary file first and moved over the old
    // one, so a reader never sees half of it.
    bool Write(const std::string &content);

    // The user's own shortcuts and the shipped ones they removed
    // (UserShortcuts in src/prediction/text_shortcuts.h), in the same
    // folder: shortcuts.txt. Only the tray writes it (WriteShortcuts,
    // whole, like Write); the text service reads it whenever
    // LanguageState::LearnedWordsVersion changed - the tray's folder watch
    // covers it too. Empty if there's none.
    std::wstring ShortcutsPath();
    std::string ReadShortcuts();
    bool WriteShortcuts(const std::string &content);

    // What Read and Write do, for any file of the folder.
    std::string ReadFrom(const std::wstring &path);
    bool WriteTo(const std::wstring &path, const std::string &content);

    // Tray app only: a change notification for the folder
    // (FindFirstChangeNotification), signaled whenever the file is written
    // or replaced; nullptr if it can't be watched. Re-arm with
    // FindNextChangeNotification.
    HANDLE WatchChanges();
}
