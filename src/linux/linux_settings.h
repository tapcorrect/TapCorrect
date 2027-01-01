#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "bar_look.h"
#include "languages.h"

// The settings on Linux: one small text file, read again whenever it
// changes (the settings menu writes it). An input method engine is one
// process for every app, so no shared memory is needed as on Windows.
//
//   ~/.config/tapcorrect/settings.conf     enabled=1, language=de, ...
//   ~/.config/tapcorrect/excluded_apps.txt (see excluded_apps.h)
//   ~/.local/share/tapcorrect/learned_words.txt, shortcuts.txt
//
// (XDG_CONFIG_HOME and XDG_DATA_HOME are followed.) The Mac has the same
// files, all in ~/Library/Application Support/TapCorrect.
struct LinuxSettings
{
    bool enabled = true;
    Languages::Language language = Languages::Language::English;
    // Languages::Bit of each language written; language always counts.
    unsigned languages = 0;
    bool autoDetect = true;
    // A word typed small at the start of a sentence gets a capital.
    bool sentenceStarts = true;
    // Words of Hindi in Latin letters are left as typed.
    bool hinglish = false;
    // The English spelling offered.
    Languages::Spelling spelling = Languages::Spelling::Both;
    bool shortcuts = false;
    bool bar = true;
    // The bar's design and colors.
    BarLook::Choice look;
    bool compact = false;
    // The highlight keeps off its segment's edges instead of filling it.
    bool highlightMargin = false;
    // How much of the bar's background is seen, in percent.
    BarLook::Opacity opacity;

    // The defaults for this user: the language of the session (LANG),
    // English and German written, as on Windows.
    static LinuxSettings Defaults();
    // The languages a new user starts with: those of the session (LANG) and
    // of the keyboard layouts, by their XKB names ("de+nodeadkeys").
    static unsigned Detected(const char *lang, const std::vector<std::string> &layouts);
    // From the file, or the defaults for what it doesn't say.
    static LinuxSettings Load(const std::filesystem::path &file);
    bool Save(const std::filesystem::path &file) const;
};

namespace LinuxPaths
{
    std::filesystem::path ConfigFolder();
    std::filesystem::path DataFolder();
    inline std::filesystem::path SettingsFile() { return ConfigFolder() / "settings.conf"; }
    inline std::filesystem::path LearnedWordsFile() { return DataFolder() / "learned_words.txt"; }
    inline std::filesystem::path ExcludedAppsFile() { return ConfigFolder() / "excluded_apps.txt"; }
    inline std::filesystem::path ShortcutsFile() { return DataFolder() / "shortcuts.txt"; }
    // The word lists: next to the program (a build), else where the
    // package puts them.
    std::filesystem::path DictionaryFolder();
}

// A file's whole content; empty if there's none.
std::string ReadWholeFile(const std::filesystem::path &file);
// Replaces the file's content in one step (written beside it, then moved
// over it), creating its folder if needed.
bool WriteWholeFile(const std::filesystem::path &file, const std::string &text);
// Appends text, creating the file and its folder if needed.
bool AppendToFile(const std::filesystem::path &file, const std::string &text);
// When the file last changed, as a number that changes with it (0: none).
long long FileStamp(const std::filesystem::path &file);
