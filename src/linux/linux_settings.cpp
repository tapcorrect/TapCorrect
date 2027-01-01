#include "linux_settings.h"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include "utf8.h"

namespace
{
    // The user's home folder: $HOME, else the password database. Empty when
    // neither names one; nothing is written then (never a shared folder
    // such as /tmp, where another user could plant a link).
    std::filesystem::path Home()
    {
        const char *home = std::getenv("HOME");
        if (home != nullptr && *home == '/')
            return std::filesystem::path(home);
        if (const passwd *entry = getpwuid(getuid()); entry != nullptr && entry->pw_dir != nullptr && *entry->pw_dir == '/')
            return std::filesystem::path(entry->pw_dir);
        return {};
    }

#ifndef __APPLE__
    std::filesystem::path XdgFolder(const char *variable, const char *fallback)
    {
        const char *value = std::getenv(variable);
        if (value != nullptr && *value == '/')
            return std::filesystem::path(value);
        std::filesystem::path home = Home();
        return home.empty() ? home : home / fallback;
    }
#endif

    // The folder of one of our files, created for this user only. False
    // for a path that isn't absolute (no home folder).
    bool MakeFolderFor(const std::filesystem::path &file)
    {
        std::filesystem::path folder = file.parent_path();
        if (!folder.is_absolute())
            return false;
        std::error_code error;
        if (std::filesystem::create_directories(folder, error))
            std::filesystem::permissions(folder, std::filesystem::perms::owner_all, error);
        return std::filesystem::is_directory(folder, error);
    }

    // Opens a file for writing, readable by this user only, never through
    // a symbolic link.
    int OpenForWriting(const std::filesystem::path &file, int flags)
    {
        return ::open(file.c_str(), O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC | flags, S_IRUSR | S_IWUSR);
    }

    bool WriteAll(int fd, const std::string &text)
    {
        size_t done = 0;
        while (done < text.size())
        {
            ssize_t written = ::write(fd, text.data() + done, text.size() - done);
            if (written < 0)
                return false;
            done += static_cast<size_t>(written);
        }
        return true;
    }

    std::optional<Languages::Language> LanguageOf(std::string_view shortCode)
    {
        return Languages::FromShortCode(Utf8ToWide(std::string(shortCode)));
    }

    std::string Trim(std::string text)
    {
        size_t start = text.find_first_not_of(" \t\r");
        size_t end = text.find_last_not_of(" \t\r");
        return start == std::string::npos ? std::string() : text.substr(start, end - start + 1);
    }
}

LinuxSettings LinuxSettings::Defaults()
{
    LinuxSettings settings;
    // LANG=de_DE.UTF-8: German.
    const char *lang = std::getenv("LANG");
    if (lang != nullptr && std::string_view(lang).size() >= 2)
    {
        if (auto language = LanguageOf(std::string_view(lang, 2)))
            settings.language = *language;
        // LANG=en_IN.UTF-8: India.
        if (std::string_view(lang).size() >= 5 && lang[2] == '_')
        {
            std::wstring region = Utf8ToWide(std::string(lang + 3, 2));
            settings.hinglish = Languages::KeepsHinglishByDefault(region);
            settings.spelling = Languages::DefaultSpelling(region);
        }
    }
    for (const Languages::Info &info : Languages::kTable)
    {
        if (info.tickedByDefault || info.language == settings.language)
            settings.languages |= Languages::Bit(info.language);
    }
    return settings;
}

unsigned LinuxSettings::Detected(const char *lang, const std::vector<std::string> &layouts)
{
    auto idOf = [](std::optional<Languages::Language> language) -> unsigned short
    { return language ? Languages::InfoOf(*language).windowsLanguage : 0; };
    std::vector<unsigned short> keyboards;
    for (const std::string &full : layouts)
    {
        const std::string layout = full.substr(0, full.find('+'));
        // Named after a country, "se" for sv_SE; those shared by several
        // or without one of the table's countries by hand.
        if (layout == "us" || layout == "gb")
            keyboards.push_back(idOf(Languages::Language::English));
        else if (layout == "latam")
            keyboards.push_back(idOf(Languages::Language::Spanish));
        else if (layout == "pt" || layout == "br")
            keyboards.push_back(idOf(Languages::Language::Portuguese));
        else if (layout == "ara")
            keyboards.push_back(idOf(Languages::Language::Arabic));
        else if (layout == "at")
            keyboards.push_back(idOf(Languages::Language::German));
        for (const Languages::Info &info : Languages::kTable)
        {
            std::string country = WideToUtf8(info.code);
            country = country.substr(country.find('_') + 1);
            for (char &c : country)
                c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            if (country == layout)
                keyboards.push_back(info.windowsLanguage);
        }
    }
    const std::string_view session = lang != nullptr ? lang : "";
    return Languages::DetectedOn(idOf(session.size() >= 2 ? LanguageOf(session.substr(0, 2)) : std::nullopt), keyboards);
}

LinuxSettings LinuxSettings::Load(const std::filesystem::path &file)
{
    LinuxSettings settings = Defaults();
    std::istringstream lines(ReadWholeFile(file));
    std::string line;
    while (std::getline(lines, line))
    {
        size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos)
            continue;
        std::string key = Trim(line.substr(0, equals));
        std::string value = Trim(line.substr(equals + 1));
        bool on = value == "1" || value == "true" || value == "yes";
        if (key == "enabled")
            settings.enabled = on;
        else if (key == "autodetect")
            settings.autoDetect = on;
        else if (key == "sentencestarts")
            settings.sentenceStarts = on;
        else if (key == "hinglish")
            settings.hinglish = on;
        else if (key == "spelling")
        {
            settings.spelling = value == "american" ? Languages::Spelling::American
                : value == "british" ? Languages::Spelling::British : Languages::Spelling::Both;
        }
        else if (key == "shortcuts")
            settings.shortcuts = on;
        else if (key == "bar")
            settings.bar = on;
        else if (key == "compact")
            settings.compact = on;
        else if (key == "highlightmargin")
            settings.highlightMargin = on;
        else if (key == "opacity" || key == "wordsopacity")
        {
            int percent = 0;
            const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), percent);
            if (error == std::errc() && end == value.data() + value.size() && percent >= 0 && percent <= 100)
                (key == "opacity" ? settings.opacity.background : settings.opacity.words) = percent;
            settings.opacity = BarLook::Limited(settings.opacity.background, settings.opacity.words);
        }
        else if (key == "design")
        {
            for (const BarLook::DesignInfo &info : BarLook::kDesigns)
                if (value == info.id)
                    settings.look.design = info.design;
        }
        else if (key == "color")
        {
            for (int i = 0; i < HighlightPalette::kCount; ++i)
                if (value == HighlightPalette::kPresets[i].id)
                    settings.look.highlight = i;
            if (auto color = BarLook::FromHex(value))
            {
                settings.look.highlight = HighlightPalette::kOwnColor;
                settings.look.highlightColor = *color;
            }
        }
        else if (key == "strongcolor")
            settings.look.strong = on;
        else if (key == "ownbackground")
            settings.look.ownBackground = BarLook::FromHex(value).value_or(settings.look.ownBackground);
        else if (key == "owntext")
            settings.look.ownText = BarLook::FromHex(value).value_or(settings.look.ownText);
        else if (key == "ownhighlight")
            settings.look.ownHighlight = BarLook::FromHex(value); // anything else: the accent
        else if (key == "ownframe")
            settings.look.ownFrame = BarLook::FromHex(value); // anything else: made from the two above
        else if (key == "language")
        {
            if (auto language = LanguageOf(value))
                settings.language = *language;
        }
        else if (key == "languages")
        {
            unsigned languages = 0;
            std::istringstream codes(value);
            std::string code;
            while (std::getline(codes, code, ','))
            {
                if (auto language = LanguageOf(Trim(code)))
                    languages |= Languages::Bit(*language);
            }
            if (languages != 0)
                settings.languages = languages;
        }
    }
    settings.languages |= Languages::Bit(settings.language);
    return settings;
}

bool LinuxSettings::Save(const std::filesystem::path &file) const
{
    std::string text;
    text += "enabled=" + std::string(enabled ? "1" : "0") + "\n";
    text += "language=" + WideToUtf8(Languages::InfoOf(language).shortCode) + "\n";
    std::string codes;
    for (const Languages::Info &info : Languages::kTable)
    {
        if ((languages & Languages::Bit(info.language)) != 0)
            codes += (codes.empty() ? "" : ",") + WideToUtf8(info.shortCode);
    }
    text += "languages=" + codes + "\n";
    text += "autodetect=" + std::string(autoDetect ? "1" : "0") + "\n";
    text += "sentencestarts=" + std::string(sentenceStarts ? "1" : "0") + "\n";
    text += "hinglish=" + std::string(hinglish ? "1" : "0") + "\n";
    text += "spelling=" + std::string(spelling == Languages::Spelling::American ? "american"
        : spelling == Languages::Spelling::British ? "british" : "both") + "\n";
    text += "shortcuts=" + std::string(shortcuts ? "1" : "0") + "\n";
    text += "bar=" + std::string(bar ? "1" : "0") + "\n";
    text += "compact=" + std::string(compact ? "1" : "0") + "\n";
    text += "highlightmargin=" + std::string(highlightMargin ? "1" : "0") + "\n";
    text += "opacity=" + std::to_string(opacity.background) + "\n";
    text += "wordsopacity=" + std::to_string(opacity.words) + "\n";
    text += "design=" + std::string(BarLook::InfoOf(look.design).id) + "\n";
    text += "color=" + (look.highlight >= 0 && look.highlight < HighlightPalette::kCount
        ? std::string(HighlightPalette::kPresets[look.highlight].id) : BarLook::ToHex(look.highlightColor)) + "\n";
    text += "strongcolor=" + std::string(look.strong ? "1" : "0") + "\n";
    text += "ownbackground=" + BarLook::ToHex(look.ownBackground) + "\n";
    text += "owntext=" + BarLook::ToHex(look.ownText) + "\n";
    text += "ownhighlight=" + (look.ownHighlight ? BarLook::ToHex(*look.ownHighlight) : std::string("accent")) + "\n";
    text += "ownframe=" + (look.ownFrame ? BarLook::ToHex(*look.ownFrame) : std::string("auto")) + "\n";
    return WriteWholeFile(file, text);
}

bool WriteWholeFile(const std::filesystem::path &file, const std::string &text)
{
    // Written beside it and moved over it: a reader never sees half of it.
    if (!MakeFolderFor(file))
        return false;
    std::filesystem::path temporary = file;
    temporary += ".new";
    int fd = OpenForWriting(temporary, O_TRUNC);
    if (fd < 0)
        return false;
    bool written = WriteAll(fd, text);
    written = ::close(fd) == 0 && written;
    if (!written)
        return false;
    std::error_code error;
    std::filesystem::rename(temporary, file, error);
    return !error;
}

namespace LinuxPaths
{
#ifdef __APPLE__
    // One folder for all of it, where the Mac keeps an app's files.
    std::filesystem::path DataFolder()
    {
        std::filesystem::path home = Home();
        return home.empty() ? home : home / "Library/Application Support/TapCorrect";
    }
    std::filesystem::path ConfigFolder() { return DataFolder(); }
#else
    std::filesystem::path ConfigFolder() { return XdgFolder("XDG_CONFIG_HOME", ".config") / "tapcorrect"; }
    std::filesystem::path DataFolder() { return XdgFolder("XDG_DATA_HOME", ".local/share") / "tapcorrect"; }
#endif

    std::filesystem::path DictionaryFolder()
    {
        std::error_code error;
        std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
        if (!error)
        {
            std::filesystem::path beside = self.parent_path() / "dictionaries";
            if (std::filesystem::is_directory(beside, error))
                return beside;
        }
        return "/usr/share/tapcorrect/dictionaries";
    }
}

std::string ReadWholeFile(const std::filesystem::path &file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in.is_open())
        return {};
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

bool AppendToFile(const std::filesystem::path &file, const std::string &text)
{
    if (!MakeFolderFor(file))
        return false;
    int fd = OpenForWriting(file, O_APPEND);
    if (fd < 0)
        return false;
    bool written = WriteAll(fd, text);
    return ::close(fd) == 0 && written;
}

long long FileStamp(const std::filesystem::path &file)
{
    std::error_code error;
    auto time = std::filesystem::last_write_time(file, error);
    if (error)
        return 0;
    auto size = std::filesystem::file_size(file, error);
    return static_cast<long long>(time.time_since_epoch().count()) ^ static_cast<long long>(error ? 0 : size);
}
