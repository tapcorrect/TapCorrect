#pragma once

#include <windows.h>

// The tray speaks German on a German Windows and English everywhere else,
// like the bar's key hints: the menu, the settings window, notifications
// and on-screen confirmations. Non-ASCII letters are written as code
// points - these sources are read in the ANSI codepage.
namespace TrayText
{
    inline bool German()
    {
        return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_GERMAN;
    }

    inline const wchar_t *Pick(const wchar_t *english, const wchar_t *german)
    {
        return German() ? german : english;
    }
}
