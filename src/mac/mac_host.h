// What TypingSession asks of the Mac: the settings file, the files in the
// data folder, the keyboard's letter rows.
//
//   ~/Library/Application Support/TapCorrect/settings.conf, learned_words.txt,
//   shortcuts.txt, excluded_apps.txt
#pragma once

#include <string>

#include "excluded_apps.h"
#include "keyboard_layout.h"
#include "linux_settings.h"
#include "typing_session.h"

class MacHost : public TypingHost
{
public:
    const LinuxSettings &Settings();
    // Whether the user (or the list we start with) leaves this app alone.
    bool Excludes(const std::string &bundleIdentifier);

    LanguageChoice ReadLanguageChoice() override;
    long LearnedWordsVersion() override;
    bool ShortcutsOn() override { return Settings().shortcuts; }
    std::wstring DictionaryFolder() override;
    std::string ReadLearnedWords() override;
    std::string ReadShortcuts() override;
    void SaveLearnedLines(std::string lines) override;
    void SaveTakeBack(std::wstring word) override;

private:
    LinuxSettings _settings;
    long long _stamp = 0;
    bool _loaded = false;
    ExcludedApps _excluded;
    long long _excludedStamp = -1;
};

// The letter rows of the keyboard layout the user types with.
KeyboardLayout CurrentKeyboardRows();
