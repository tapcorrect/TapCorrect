#include "last_check.h"

namespace
{
    // Days between two dates, whatever the time of day.
    long long DaysBetween(SYSTEMTIME from, SYSTEMTIME to)
    {
        auto midnight = [](SYSTEMTIME time)
        {
            time.wHour = time.wMinute = time.wSecond = time.wMilliseconds = 0;
            FILETIME file{};
            SystemTimeToFileTime(&time, &file);
            return static_cast<long long>((static_cast<ULONGLONG>(file.dwHighDateTime) << 32) | file.dwLowDateTime);
        };
        constexpr long long kDay = 24LL * 60 * 60 * 10'000'000;
        return (midnight(to) - midnight(from)) / kDay;
    }
}

std::wstring LastCheck::Text(const SYSTEMTIME &checked, const SYSTEMTIME &now, bool german, const wchar_t *locale)
{
    std::wstring text = german ? L"Zuletzt gepr\x00FC" L"ft: " : L"Last checked: ";
    if (checked.wYear == 0)
        return text + (german ? L"noch nie" : L"never");
    wchar_t time[64] = {};
    GetTimeFormatEx(locale, TIME_NOSECONDS, &checked, nullptr, time, ARRAYSIZE(time));
    long long days = DaysBetween(checked, now);
    if (days == 0)
        text += german ? L"heute" : L"today";
    else if (days == 1)
        text += german ? L"gestern" : L"yesterday";
    else
    {
        wchar_t date[64] = {};
        GetDateFormatEx(locale, DATE_SHORTDATE, &checked, nullptr, date, ARRAYSIZE(date), nullptr);
        text += date;
    }
    return text + L", " + time;
}
