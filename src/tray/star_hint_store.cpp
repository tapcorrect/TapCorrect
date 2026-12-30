#include "star_hint_store.h"

#include "../common/star_hint.h"

#include <windows.h>
#include <ctime>

namespace
{
    constexpr wchar_t kSinceValue[] = L"StarHintSince";
    constexpr wchar_t kAnsweredValue[] = L"StarHintAnswered";

    bool ReadNumber(const wchar_t *key, const wchar_t *value, ULONGLONG &number)
    {
        DWORD size = sizeof(number);
        return RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_QWORD, nullptr, &number, &size) == ERROR_SUCCESS;
    }

    bool Exists(const wchar_t *key, const wchar_t *value)
    {
        return RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_ANY, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }

    // FILETIME ticks (100 ns since 1601), as InstalledAt is kept.
    long long UnixSeconds(ULONGLONG ticks)
    {
        constexpr long long kUnixEpoch = 11'644'473'600LL;
        return ticks == 0 ? 0 : static_cast<long long>(ticks / 10'000'000ULL) - kUnixEpoch;
    }
}

void StarHintStore::NoteStart(long long now, const wchar_t *key)
{
    if (Exists(key, kSinceValue))
        return;
    ULONGLONG installed = 0;
    bool usedBefore = ReadNumber(key, L"InstalledAt", installed) || Exists(key, L"Language");
    ULONGLONG since = static_cast<ULONGLONG>(StarHint::Start(usedBefore, UnixSeconds(installed), now));
    RegSetKeyValueW(HKEY_CURRENT_USER, key, kSinceValue, REG_QWORD, &since, sizeof(since));
}

bool StarHintStore::IsWeekOver(long long now, const wchar_t *key)
{
    ULONGLONG since = 0;
    return ReadNumber(key, kSinceValue, since) && StarHint::IsWeekOver(static_cast<long long>(since), now);
}

bool StarHintStore::IsDue(long long now, const wchar_t *key)
{
    ULONGLONG since = 0;
    return ReadNumber(key, kSinceValue, since) &&
        StarHint::IsDue(static_cast<long long>(since), Exists(key, kAnsweredValue), now);
}

void StarHintStore::SetAnswered(const wchar_t *key)
{
    DWORD answered = 1;
    RegSetKeyValueW(HKEY_CURRENT_USER, key, kAnsweredValue, REG_DWORD, &answered, sizeof(answered));
}

long long StarHintStore::Now()
{
    return static_cast<long long>(std::time(nullptr));
}
