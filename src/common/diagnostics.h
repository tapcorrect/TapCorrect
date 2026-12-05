#pragma once

#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

// Diagnostics: a local record of what the text service did with the words
// the user typed - every correction and completion applied, every one taken
// back with Backspace, every word kept, dismissed, learned - one line each
// in %LOCALAPPDATA%\PredictiveInput\diagnostics.log. For improving the
// rules from real use: a correction taken back is a wrong one, and its
// exact words become a test case (tests/suggestion_cases.txt).
//
// Only in the diagnostics build (PI_DIAGNOSTICS, CMakeLists.txt), a
// separate build with its own installer and update manifest, meant for
// collecting cases on test machines (its installers are published next to
// the regular ones, so anyone can install it). The regular build has none
// of it - no settings page, no file, Record a no-op - so it can't be
// switched on there. In the diagnostics build it's off by default; the
// switch is the settings window's "Diagnostics" page. Only ever a local file - nothing is sent anywhere, so the
// product promise stands: nothing typed leaves the machine. The file holds
// single words, never the text around them, and nothing from a password or
// other non-prose field (the text service doesn't work there at all).
//
// Written like the learned-words file (learned_words_file.h): only the tray
// creates it, the text service only appends to an existing one - a packaged
// app that created a file under AppData would get a private copy nobody
// else sees. A named mutex keeps the writers apart.
namespace Diagnostics
{
    // Whether this is the diagnostics build at all (PI_DIAGNOSTICS).
    constexpr bool IsAvailableInThisBuild()
    {
#ifdef PI_DIAGNOSTICS
        return true;
#else
        return false;
#endif
    }

    // The setting (registry). Tray-only writer: it also publishes the value
    // in shared memory (LanguageState::IsDiagnosticsOn), where the text
    // service reads it - a packaged app can see a stale registry.
    bool IsEnabledSetting();
    void SetEnabled(bool enabled);

    std::wstring Path();
    // Tray only: the folder and an empty file, created if they don't exist.
    // Returns the path; empty if it can't be created.
    std::wstring EnsureFile();
    // Tray only: empties the file.
    bool Clear();

    // One line, appended: local time, build version, this process's
    // executable, language ("de"/"en"; "-" where there is none), the event
    // and its fields, tab-separated. Nothing is written while the setting
    // is off, which costs one shared-memory read - events are rare (one
    // per correction, not per keystroke).
    void Record(std::wstring_view language, std::wstring_view event,
        std::span<const std::wstring_view> fields);
    // Nothing is recorded from this process, whatever the tray says: the
    // unit tests run on a PC whose tray may have recording on, and must
    // not write into the real file.
    void OffInThisProcess();
    void Record(std::wstring_view language, std::wstring_view event,
        std::initializer_list<std::wstring_view> fields = {});

    // Never a password: a word goes into the file only if it's a plain word
    // - letters (any script), apostrophes and hyphens, 2 to 32 of them -
    // and is written as "*" otherwise. Password fields are never looked at
    // in the first place (the text service doesn't run there), but a
    // password typed into an ordinary text field by mistake is still
    // possible, and nearly every password has a digit or a symbol in it.
    // (One made of letters only, in such a field, corrected and taken
    // back, would still be recorded - the remaining risk, in a build only
    // the developer uses.)
    bool IsPlainWord(std::wstring_view word);
    std::wstring Masked(std::wstring_view word);

    // The line Record writes, UTF-8 with a line feed; a tab or line break
    // inside a field becomes a space, so a line stays one line.
    std::string FormatLine(std::wstring_view time, std::wstring_view version, std::wstring_view app,
        std::wstring_view language, std::wstring_view event, std::span<const std::wstring_view> fields);
    std::string FormatLine(std::wstring_view time, std::wstring_view version, std::wstring_view app,
        std::wstring_view language, std::wstring_view event, std::initializer_list<std::wstring_view> fields);
}
