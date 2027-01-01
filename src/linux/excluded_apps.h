// The apps TapCorrect does nothing in, on Linux and the Mac: code editors
// and password managers from the start (the lists: excluded_defaults.cpp of
// each), the user's own choice on top. The counterpart of
// src/common/app_exclusions on Windows.
//
// An app is known by several names, compared without case: its desktop
// file ("org.keepassxc.KeePassXC"), its window class ("code"); on the Mac by
// its bundle identifier ("com.apple.dt.Xcode"). One match is enough.
//
//   ~/.config/tapcorrect/excluded_apps.txt (on the Mac in Application
//   Support/TapCorrect), only what differs from the defaults, so a new
//   default reaches everyone and one the user took out stays out:
//     -code                            a default taken out (its first name)
//     +org.gnome.texteditor<TAB>Text Editor    added: names, comma-separated
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct ExcludedApp
{
    std::string name; // for the list
    std::vector<std::string> ids;
};

class ExcludedApps
{
public:
    static const std::vector<ExcludedApp> &Defaults();
    // Terminals: left out whatever the list says, as commands aren't prose
    // and a terminal has no text a correction could replace.
    static const std::vector<std::string> &Terminals();
    static bool IsTerminal(const std::vector<std::string> &ids);
    // As names are compared and stored: lowercase, without ".desktop".
    static std::string Normalized(std::string_view id);

    static ExcludedApps Load(const std::filesystem::path &file);
    bool Save(const std::filesystem::path &file) const;

    // Whether an app known by any of these names is left alone.
    bool Excludes(const std::vector<std::string> &ids) const;
    void Set(const ExcludedApp &app, bool excluded);
    // Those the user added.
    const std::vector<ExcludedApp> &Added() const { return _added; }

private:
    std::vector<std::string> _takenOut; // first names of defaults
    std::vector<ExcludedApp> _added;
};
