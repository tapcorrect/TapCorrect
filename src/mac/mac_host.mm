#include "mac_host.h"

#import <Foundation/Foundation.h>

#include "utf8.h"

namespace
{
    std::filesystem::path DataFile(const char *name)
    {
        NSString *folder = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
        if (folder == nil)
            return {};
        return std::filesystem::path(folder.fileSystemRepresentation) / "TapCorrect" / name;
    }
    std::filesystem::path SettingsFile() { return DataFile("settings.conf"); }
    std::filesystem::path LearnedWordsFile() { return DataFile("learned_words.txt"); }
    std::filesystem::path ExcludedAppsFile() { return DataFile("excluded_apps.txt"); }
    std::filesystem::path ShortcutsFile() { return DataFile("shortcuts.txt"); }
}

const LinuxSettings &MacHost::Settings()
{
    const std::filesystem::path file = SettingsFile();
    const long long stamp = FileStamp(file);
    if (!_loaded || stamp != _stamp)
    {
        _settings = LinuxSettings::Load(file);
        _stamp = stamp;
        _loaded = true;
    }
    return _settings;
}

bool MacHost::Excludes(const std::string &bundleIdentifier)
{
    const std::filesystem::path file = ExcludedAppsFile();
    const long long stamp = FileStamp(file);
    if (stamp != _excludedStamp)
    {
        _excluded = ExcludedApps::Load(file);
        _excludedStamp = stamp;
    }
    return _excluded.Excludes({ bundleIdentifier });
}

TypingHost::LanguageChoice MacHost::ReadLanguageChoice()
{
    const LinuxSettings &settings = Settings();
    LanguageChoice choice;
    choice.chosen = settings.language;
    choice.languages = settings.languages;
    choice.autoDetect = settings.autoDetect;
    choice.hinglish = settings.hinglish;
    choice.spelling = settings.spelling;
    return choice;
}

long MacHost::LearnedWordsVersion()
{
    return static_cast<long>(FileStamp(LearnedWordsFile()) * 31 + FileStamp(ShortcutsFile()));
}

std::wstring MacHost::DictionaryFolder()
{
    NSString *folder = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"dictionaries"];
    return Utf8ToWide(std::string(folder.UTF8String) + "/");
}

std::string MacHost::ReadLearnedWords() { return ReadWholeFile(LearnedWordsFile()); }
std::string MacHost::ReadShortcuts() { return ReadWholeFile(ShortcutsFile()); }
void MacHost::SaveLearnedLines(std::string lines) { AppendToFile(LearnedWordsFile(), lines); }
void MacHost::SaveTakeBack(std::wstring word) { AppendToFile(LearnedWordsFile(), LearnedWords::TakeBackLine(word)); }
