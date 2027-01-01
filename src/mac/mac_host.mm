#include "mac_host.h"

#import <Foundation/Foundation.h>

#include "utf8.h"

const LinuxSettings &MacHost::Settings()
{
    const std::filesystem::path file = LinuxPaths::SettingsFile();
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
    const std::filesystem::path file = LinuxPaths::ExcludedAppsFile();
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
    choice.sentenceStarts = settings.sentenceStarts;
    choice.spelling = settings.spelling;
    return choice;
}

long MacHost::LearnedWordsVersion()
{
    return static_cast<long>(FileStamp(LinuxPaths::LearnedWordsFile()) * 31 + FileStamp(LinuxPaths::ShortcutsFile()));
}

std::wstring MacHost::DictionaryFolder()
{
    NSString *folder = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"dictionaries"];
    return Utf8ToWide(std::string(folder.UTF8String) + "/");
}

std::string MacHost::ReadLearnedWords() { return ReadWholeFile(LinuxPaths::LearnedWordsFile()); }
std::string MacHost::ReadShortcuts() { return ReadWholeFile(LinuxPaths::ShortcutsFile()); }
void MacHost::SaveLearnedLines(std::string lines) { AppendToFile(LinuxPaths::LearnedWordsFile(), lines); }
void MacHost::SaveTakeBack(std::wstring word) { AppendToFile(LinuxPaths::LearnedWordsFile(), LearnedWords::TakeBackLine(word)); }
