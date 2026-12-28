#pragma once

// What the hint to star the project (common/star_hint.h) keeps in the
// registry: when the user's first week started, and that they answered.
namespace StarHintStore
{
    inline constexpr wchar_t kKey[] = L"Software\\PredictiveInput";

    // At the tray's start, before the install time and the language are
    // saved: either of them marks a user from an earlier version. Does
    // nothing once the start is noted, so updates never start the week again.
    void NoteStart(long long now, const wchar_t *key = kKey);
    bool IsDue(long long now, const wchar_t *key = kKey);
    // Either answer: the hint never comes again.
    void SetAnswered(const wchar_t *key = kKey);

    // Unix seconds.
    long long Now();
}
