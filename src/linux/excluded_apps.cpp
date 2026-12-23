#include "excluded_apps.h"

#include <algorithm>
#include <sstream>

#include "linux_settings.h"

namespace
{
    // Every name lowercase, as Normalized returns them. The first one is
    // what the file calls the app: never change it.
    const std::vector<ExcludedApp> kDefaults = {
        { "Visual Studio Code", { "code", "code_code", "com.visualstudio.code", "code-url-handler" } },
        { "Visual Studio Code - Insiders", { "code-insiders", "code-insiders_code-insiders", "code - insiders" } },
        { "VSCodium", { "codium", "vscodium", "codium_codium", "com.vscodium.codium" } },
        { "Cursor", { "cursor", "cursor-url-handler" } },
        { "Zed", { "dev.zed.zed", "zed" } },
        { "GNOME Builder", { "org.gnome.builder" } },
        { "JetBrains Rider", { "jetbrains-rider", "rider_rider" } },
        { "IntelliJ IDEA", { "jetbrains-idea", "jetbrains-idea-ce", "intellij-idea-community_intellij-idea-community",
            "intellij-idea-ultimate_intellij-idea-ultimate" } },
        { "PyCharm", { "jetbrains-pycharm", "jetbrains-pycharm-ce", "pycharm-community_pycharm-community",
            "pycharm-professional_pycharm-professional" } },
        { "WebStorm", { "jetbrains-webstorm", "webstorm_webstorm" } },
        { "CLion", { "jetbrains-clion", "clion_clion" } },
        { "GoLand", { "jetbrains-goland", "goland_goland" } },
        { "PhpStorm", { "jetbrains-phpstorm", "phpstorm_phpstorm" } },
        { "RubyMine", { "jetbrains-rubymine", "rubymine_rubymine" } },
        { "DataGrip", { "jetbrains-datagrip", "datagrip_datagrip" } },
        { "RustRover", { "jetbrains-rustrover", "rustrover_rustrover" } },
        { "Android Studio", { "jetbrains-studio", "android-studio", "android-studio_android-studio", "com.google.androidstudio" } },
        { "KeePass", { "keepass2", "keepass" } },
        { "KeePassXC", { "org.keepassxc.keepassxc", "keepassxc", "keepassxc_keepassxc" } },
        { "1Password", { "1password", "com.onepassword.onepassword" } },
        { "Bitwarden", { "bitwarden", "bitwarden_bitwarden", "com.bitwarden" } },
        { "Enpass", { "enpass" } },
        { "Keeper", { "keeperpasswordmanager", "keeper password manager" } },
        { "NordPass", { "nordpass", "nordpass_nordpass" } },
        { "Proton Pass", { "proton-pass", "proton pass" } },
        { "Password Safe", { "pwsafe", "passwordsafe" } },
        { "KeeWeb", { "keeweb" } },
        { "Secrets", { "org.gnome.world.secrets" } },
        { "Passwords and Keys", { "org.gnome.seahorse.application", "seahorse" } },
        { "KWalletManager", { "org.kde.kwalletmanager5", "org.kde.kwalletmanager", "kwalletmanager5", "kwalletmanager" } },
    };

    const std::vector<std::string> kTerminals = {
        "org.gnome.terminal", "gnome-terminal", "gnome-terminal-server", "org.gnome.ptyxis", "org.gnome.console", "kgx",
        "org.kde.konsole", "konsole", "org.kde.yakuake", "yakuake", "xfce4-terminal", "mate-terminal", "lxterminal", "qterminal",
        "io.elementary.terminal", "com.gexperts.tilix", "tilix", "terminator", "guake", "kitty", "alacritty", "foot",
        "footclient", "org.wezfurlong.wezterm", "com.mitchellh.ghostty", "com.raggesilver.blackbox", "dev.warp.warp", "xterm",
        "debian-xterm", "uxterm", "debian-uxterm",
    };

    bool Shares(const std::vector<std::string> &a, const std::vector<std::string> &normalized)
    {
        return std::any_of(a.begin(), a.end(), [&](const std::string &id) {
            return std::find(normalized.begin(), normalized.end(), ExcludedApps::Normalized(id)) != normalized.end();
        });
    }

    // What the file can hold: no line breaks, no field separators.
    std::string Plain(std::string text, char separator)
    {
        for (char &c : text)
            if (static_cast<unsigned char>(c) < ' ' || c == separator)
                c = ' ';
        return text;
    }
}

const std::vector<ExcludedApp> &ExcludedApps::Defaults() { return kDefaults; }

bool ExcludedApps::IsTerminal(const std::vector<std::string> &ids) { return Shares(ids, kTerminals); }

std::string ExcludedApps::Normalized(std::string_view id)
{
    std::string text(id);
    for (char &c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    constexpr std::string_view suffix = ".desktop";
    // Some names end in it themselves ("com.bitwarden.desktop"): all of them
    // go, so a name stays the same when normalized again.
    while (text.size() > suffix.size() && text.ends_with(suffix))
        text.resize(text.size() - suffix.size());
    return text;
}

ExcludedApps ExcludedApps::Load(const std::filesystem::path &file)
{
    ExcludedApps apps;
    std::istringstream lines(ReadWholeFile(file));
    std::string line;
    while (std::getline(lines, line))
    {
        if (line.size() < 2 || (line[0] != '-' && line[0] != '+'))
            continue;
        std::istringstream fields(line.substr(1));
        std::string ids;
        std::string name;
        std::getline(fields, ids, '\t');
        std::getline(fields, name);
        ExcludedApp app;
        std::istringstream all(ids);
        for (std::string id; std::getline(all, id, ',');)
            if (!id.empty())
                app.ids.push_back(Normalized(id));
        if (app.ids.empty())
            continue;
        app.name = name.empty() ? app.ids[0] : name;
        if (line[0] == '-')
            apps._takenOut.push_back(app.ids[0]);
        else
            apps._added.push_back(std::move(app));
    }
    return apps;
}

bool ExcludedApps::Save(const std::filesystem::path &file) const
{
    std::string text;
    for (const std::string &id : _takenOut)
        text += "-" + id + "\n";
    for (const ExcludedApp &app : _added)
    {
        std::string ids;
        for (const std::string &id : app.ids)
            ids += (ids.empty() ? "" : ",") + id;
        text += "+" + ids + "\t" + Plain(app.name, '\t') + "\n";
    }
    return WriteWholeFile(file, text);
}

bool ExcludedApps::Excludes(const std::vector<std::string> &ids) const
{
    if (IsTerminal(ids))
        return true;
    for (const ExcludedApp &app : _added)
        if (Shares(ids, app.ids))
            return true;
    for (const ExcludedApp &app : kDefaults)
        if (Shares(ids, app.ids) && std::find(_takenOut.begin(), _takenOut.end(), app.ids[0]) == _takenOut.end())
            return true;
    return false;
}

void ExcludedApps::Set(const ExcludedApp &app, bool excluded)
{
    ExcludedApp stored{ app.name, {} };
    for (const std::string &id : app.ids)
    {
        std::string plain = Plain(Normalized(id), ',');
        if (!plain.empty() && std::find(stored.ids.begin(), stored.ids.end(), plain) == stored.ids.end())
            stored.ids.push_back(plain);
    }
    std::erase_if(_added, [&](const ExcludedApp &one) { return Shares(stored.ids, one.ids); });
    bool known = false;
    for (const ExcludedApp &one : kDefaults)
    {
        if (!Shares(stored.ids, one.ids))
            continue;
        known = true;
        std::erase(_takenOut, one.ids[0]);
        if (!excluded)
            _takenOut.push_back(one.ids[0]);
    }
    if (excluded && !known && !stored.ids.empty())
        _added.push_back(std::move(stored));
}
