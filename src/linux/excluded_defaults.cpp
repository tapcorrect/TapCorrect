// The apps left alone from the start on Linux (excluded_apps.h).
#include "excluded_apps.h"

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
}

const std::vector<ExcludedApp> &ExcludedApps::Defaults() { return kDefaults; }
const std::vector<std::string> &ExcludedApps::Terminals() { return kTerminals; }
