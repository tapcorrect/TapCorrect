#include "mac_host.h"

#import <Carbon/Carbon.h>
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

KeyboardLayout CurrentKeyboardRows()
{
    TISInputSourceRef source = TISCopyCurrentKeyboardLayoutInputSource();
    if (source == nullptr)
        return KeyboardLayout::Qwerty();
    // The data belongs to the source, which is released at the end.
    auto data = static_cast<CFDataRef>(TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData));
    if (data == nullptr)
    {
        CFRelease(source);
        return KeyboardLayout::Qwerty();
    }
    auto layout = reinterpret_cast<const UCKeyboardLayout *>(CFDataGetBytePtr(data));
    auto row = [layout](std::initializer_list<UInt16> keys)
    {
        std::wstring text;
        for (UInt16 key : keys)
        {
            UInt32 dead = 0;
            UniChar chars[4];
            UniCharCount length = 0;
            OSStatus status = UCKeyTranslate(layout, key, kUCKeyActionDisplay, 0, LMGetKbdType(),
                kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, chars);
            text += status == noErr && length == 1 ? static_cast<wchar_t>(chars[0]) : L' ';
        }
        return text;
    };
    KeyboardLayout rows(
        row({ kVK_ANSI_Q, kVK_ANSI_W, kVK_ANSI_E, kVK_ANSI_R, kVK_ANSI_T, kVK_ANSI_Y, kVK_ANSI_U, kVK_ANSI_I, kVK_ANSI_O,
            kVK_ANSI_P, kVK_ANSI_LeftBracket, kVK_ANSI_RightBracket }),
        row({ kVK_ANSI_A, kVK_ANSI_S, kVK_ANSI_D, kVK_ANSI_F, kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L,
            kVK_ANSI_Semicolon, kVK_ANSI_Quote }),
        row({ kVK_ANSI_Z, kVK_ANSI_X, kVK_ANSI_C, kVK_ANSI_V, kVK_ANSI_B, kVK_ANSI_N, kVK_ANSI_M, kVK_ANSI_Comma,
            kVK_ANSI_Period, kVK_ANSI_Slash }));
    CFRelease(source);
    return rows;
}
