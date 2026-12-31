// What TypingSession asks of the Mac: the settings file, the files in the
// data folder, the keyboard's letter rows.
//
//   ~/Library/Application Support/TapCorrect/settings.conf, learned_words.txt,
//   shortcuts.txt
#pragma once

#include "keyboard_layout.h"
#include "linux_settings.h"
#include "typing_session.h"

class MacHost : public TypingHost
{
public:
    const LinuxSettings &Settings();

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
};

// The letter rows of the keyboard layout the user types with.
KeyboardLayout CurrentKeyboardRows();
