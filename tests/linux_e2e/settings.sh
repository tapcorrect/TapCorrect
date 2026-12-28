#!/usr/bin/env bash
# The settings window, invisible: a virtual X screen (Xvfb), a private
# session bus and home folder, then tapcorrect-settings --self-test (it
# works its own switches, ticks, entries and buttons and checks the files
# the engine reads) and --shots (every page as a picture, at twice the
# size). English and German.
#
#   tests/linux_e2e/settings.sh <build folder> [picture folder]
set -euo pipefail
build=$(realpath "$1")
shots=${2:+$(realpath -m "$2")}
app=$build/bin/tapcorrect-settings
[ -x "$app" ] || { echo "no settings window at $app"; exit 1; }

# Never the real screen or session.
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_RUNTIME_DIR
work=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$work"' EXIT
export HOME=$work/home XDG_CACHE_HOME=$work/home/.cache XDG_RUNTIME_DIR=$work/run
export GSETTINGS_BACKEND=memory NO_AT_BRIDGE=1 GTK_A11Y=none GDK_DEBUG=no-portals GDK_BACKEND=x11 GSK_RENDERER=cairo
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
# Installed apps besides the machine's own: two for the self-test, a few
# for the pictures.
export XDG_DATA_DIRS=$work/share:/usr/share
mkdir -p "$work/share/applications"
app_file() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=true\nIcon=%s\nStartupWMClass=%s\nCategories=%s\n' "$2" "$3" "$4" "$5" >"$work/share/applications/$1.desktop"; }
app_file com.example.Fjord "Fjord Notes" accessories-text-editor fjord-notes "Utility;"
app_file com.example.FjordTerminal "Fjord Terminal" utilities-terminal fjord-terminal "System;TerminalEmulator;"
app_file org.keepassxc.KeePassXC KeePassXC dialog-password keepassxc "Utility;"
app_file code "Visual Studio Code" text-x-script Code "Development;IDE;"
app_file firefox_firefox Firefox web-browser firefox "Network;WebBrowser;"

display=:$((90 + RANDOM % 100))
Xvfb "$display" -screen 0 1600x1000x24 -nolisten tcp >"$work/xvfb.log" 2>&1 &
export DISPLAY=$display
for _ in $(seq 50); do xdpyinfo >/dev/null 2>&1 && break; sleep 0.1; done

code=0
for lang in en_US.UTF-8 de_DE.UTF-8; do
    echo "=== $lang"
    export LANG=$lang
    # Each language from a clean slate.
    export XDG_CONFIG_HOME=$work/$lang/config XDG_DATA_HOME=$work/$lang/data
    # What GTK says on the way goes to a log, shown when something fails.
    dbus-run-session -- "$app" --self-test 2>"$work/app.log" || { code=1; cat "$work/app.log"; }
    if [ -n "$shots" ]; then
        # A few words learned and an own shortcut, so the lists show rows.
        mkdir -p "$XDG_DATA_HOME/tapcorrect"
        for _ in 1 2 3; do printf 'Fjordblick\nKowalski\nhehr\nQwerty\n'; done >"$XDG_DATA_HOME/tapcorrect/learned_words.txt"
        printf 'hlw\tHallo Welt\n' >"$XDG_DATA_HOME/tapcorrect/shortcuts.txt"
        # A week of use: the card about a star shows.
        printf 'since=1700000000\n' >"$XDG_DATA_HOME/tapcorrect/star_hint.txt"
        mkdir -p "$shots/${lang%%_*}"
        dbus-run-session -- "$app" --shots "$shots/${lang%%_*}" 2>"$work/app.log" || { code=1; cat "$work/app.log"; }
    fi
done
exit $code
