// The apps left alone from the start on the Mac (excluded_apps.h), by their
// bundle identifiers.
#include "excluded_apps.h"

namespace
{
    // Every name lowercase, as Normalized returns them. The first one is
    // what the file calls the app: never change it.
    const std::vector<ExcludedApp> kDefaults = {
        // Apps to write code in.
        { "Xcode", { "com.apple.dt.xcode" } },
        { "Visual Studio Code", { "com.microsoft.vscode" } },
        { "Visual Studio Code - Insiders", { "com.microsoft.vscodeinsiders" } },
        { "VSCodium", { "com.vscodium" } },
        { "Cursor", { "com.todesktop.230313mzl4w4u92" } },
        { "Zed", { "dev.zed.zed", "dev.zed.zed-preview" } },
        { "Sublime Text", { "com.sublimetext.4", "com.sublimetext.3" } },
        { "Nova", { "com.panic.nova" } },
        { "BBEdit", { "com.barebones.bbedit" } },
        { "JetBrains Rider", { "com.jetbrains.rider" } },
        { "IntelliJ IDEA", { "com.jetbrains.intellij", "com.jetbrains.intellij.ce" } },
        { "PyCharm", { "com.jetbrains.pycharm", "com.jetbrains.pycharm.ce" } },
        { "WebStorm", { "com.jetbrains.webstorm" } },
        { "CLion", { "com.jetbrains.clion" } },
        { "GoLand", { "com.jetbrains.goland" } },
        { "PhpStorm", { "com.jetbrains.phpstorm" } },
        { "RubyMine", { "com.jetbrains.rubymine" } },
        { "DataGrip", { "com.jetbrains.datagrip" } },
        { "RustRover", { "com.jetbrains.rustrover" } },
        { "Android Studio", { "com.google.android.studio" } },
        // Password managers.
        { "Passwords", { "com.apple.passwords" } },
        { "Keychain Access", { "com.apple.keychainaccess" } },
        { "1Password", { "com.1password.1password", "com.agilebits.onepassword7" } },
        { "Bitwarden", { "com.bitwarden" } },
        { "KeePassXC", { "org.keepassxc.keepassxc", "org.keepassx.keepassxc" } },
        { "Enpass", { "in.sinew.enpass-desktop", "in.sinew.enpass-desktop.app" } },
        { "Keeper", { "com.keepersecurity.passwordmanager" } },
        { "Dashlane", { "com.dashlane.dashlanephonefinal" } },
        { "NordPass", { "com.nordsec.nordpass" } },
        { "Proton Pass", { "me.proton.pass.electron" } },
        // Searching for apps and files by name, no sentences.
        { "Spotlight", { "com.apple.spotlight" } },
        { "Alfred", { "com.runningwithcrayons.alfred" } },
        { "Raycast", { "com.raycast.macos" } },
    };

    const std::vector<std::string> kTerminals = {
        "com.apple.terminal", "com.googlecode.iterm2", "com.mitchellh.ghostty", "net.kovidgoyal.kitty", "org.alacritty",
        "com.github.wez.wezterm", "dev.warp.warp-stable", "co.zeit.hyper", "org.tabby",
    };
}

const std::vector<ExcludedApp> &ExcludedApps::Defaults() { return kDefaults; }
const std::vector<std::string> &ExcludedApps::Terminals() { return kTerminals; }
