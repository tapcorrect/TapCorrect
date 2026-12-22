#pragma once

#include <windows.h>
#include <string>

// "Last checked: today, 14:32" on the settings window's Updates page.
namespace LastCheck
{
    // Both in local time. The day as a word for today and yesterday, as a
    // date before that (or if the clock was set back); the date and the
    // time as the user's Windows region writes them. A year of 0: never.
    std::wstring Text(const SYSTEMTIME &checked, const SYSTEMTIME &now, bool german, const wchar_t *locale = LOCALE_NAME_USER_DEFAULT);
}
