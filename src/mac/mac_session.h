// What the Mac tells about its user: the language of its texts and those of
// its keyboards.
#pragma once

namespace MacSession
{
    // The first language in System Settings, for LinuxSettings::Defaults,
    // which asks LANG: apps started by the system have none. Call it first.
    void AdoptLanguage();
    // Whether our texts are German (otherwise English).
    bool German();
    // Languages::Bit of each language a new user probably writes in.
    unsigned WrittenLanguages();
}
