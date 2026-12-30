#pragma once

#include <optional>
#include <string>
#include <vector>

#include "../src/prediction/keyboard_layout.h"
#include "../src/prediction/languages.h"

// What the unit tests share, and the little they need from the system,
// one way per platform: the checks' counts, console-safe text, the
// environment, where the executable is, its memory.

// One check: counted, and printed when it fails.
void Check(const std::wstring &what, bool ok);
int PassedChecks();
int FailedChecks();

// Console-safe: non-ASCII as \u{XXXX}, line breaks as \n.
std::wstring Show(const std::wstring &text);

// An environment variable (the measuring aids PI_VERBOSE,
// PI_OTHER_LANGUAGE_MIN, ...), or nullopt if it isn't set.
std::optional<std::wstring> Env(const wchar_t *name);

// The folder this executable is in, and a folder for temporary files,
// both ending in the path separator.
std::wstring ExecutableFolder();
std::wstring TempFolder();
wchar_t PathSeparator();
unsigned long ProcessId();

// This process's memory now and at its peak, in MB.
struct MemoryUse
{
    double now = 0;
    double peak = 0;
};
MemoryUse ProcessMemory();

// A case file's line split at separator (" | ").
std::vector<std::wstring> Split(const std::wstring &line, const std::wstring &separator);
// A case file's text: "\n" is a line break.
std::wstring Unescape(const std::wstring &field);
// A case's first field: the language typed in, the others written beside it
// and the keyboard - "de", "de/qwertz", "en+de/qwertz". nullopt for a
// language languages.h doesn't have.
struct CaseLanguage
{
    Languages::Language language = Languages::Language::English;
    unsigned written = 0; // Bit each, language among them
    std::optional<Languages::Language> main; // picked in the tray, language only detected
    std::wstring keyboard = L"qwerty";
};
std::optional<CaseLanguage> ParseCaseLanguage(const std::wstring &field);
// The keyboards a case can name: "qwerty", "qwertz", "es" (QWERTY with
// n-tilde right of l).
KeyboardLayout SpanishKeyboard();
KeyboardLayout ItalianKeyboard();
KeyboardLayout PortugueseKeyboard();
KeyboardLayout FrenchKeyboard();
KeyboardLayout SwedishKeyboard();
KeyboardLayout RussianKeyboard();
KeyboardLayout UkrainianKeyboard();
KeyboardLayout TurkishKeyboard();
KeyboardLayout CzechKeyboard();
KeyboardLayout RomanianKeyboard();
KeyboardLayout GreekKeyboard();
KeyboardLayout HebrewKeyboard();
KeyboardLayout ArabicKeyboard();
KeyboardLayout DanishKeyboard();
KeyboardLayout NorwegianKeyboard();
KeyboardLayout KeyboardNamed(const std::wstring &name);
