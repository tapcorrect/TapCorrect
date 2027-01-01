#!/usr/bin/env bash
# The bar in GNOME Shell, invisible: a headless GNOME Shell (Wayland, a
# virtual monitor) in a private session bus and home folder, with
# TapCorrect as the input source, its GNOME extension, and a test helper
# extension. gnome_bar.py types into a GTK window, checks where the bar
# stands and saves pictures of it. Nothing reaches the desktop this runs on.
#
#   tests/linux_e2e/gnome_bar.sh <build folder> <folder for the pictures> [scale]
#   tests/linux_e2e/gnome_bar.sh --installed <folder for the pictures> [scale]
#
# TC_ORCA=1: with the screen reader Orca running, orca_speech.py types
# instead and shows what Orca says (Orca's own log goes to the folder).
#
# --installed: TapCorrect as the package installed it (installed.sh puts
# the package's files in place): the engine, its component and the
# extension from their system folders, and nothing set up beforehand: the
# package's login entry does that, and its result is checked.
set -euo pipefail
installed=false
if [ "$1" = --installed ]; then
    installed=true
    engine=/usr/lib/tapcorrect/ibus-engine-tapcorrect
else
    engine=$(realpath "$1")/bin/ibus-engine-tapcorrect
fi
out=$(realpath -m "$2")
scale=${3:-2}
here=$(dirname "$(realpath "$0")")
repo=$(realpath "$here/../..")
[ -x "$engine" ] || { echo "no engine at $engine"; exit 1; }
mkdir -p "$out"

# Never the real screen or session.
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_RUNTIME_DIR IBUS_ADDRESS GTK_IM_MODULE IBUS_COMPONENT_PATH
work=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$work"' EXIT
export HOME=$work/home XDG_CONFIG_HOME=$work/home/.config XDG_DATA_HOME=$work/home/.local/share
export XDG_CACHE_HOME=$work/home/.cache XDG_RUNTIME_DIR=$work/run GSETTINGS_BACKEND=keyfile
export LANG=en_US.UTF-8 NO_AT_BRIDGE=1 XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=GNOME
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"

# The test helper always; the build's extension and component unless
# installed.
extensions=$XDG_DATA_HOME/gnome-shell/extensions
mkdir -p "$extensions"
cp -r "$here/gnome/tapcorrect-test@tapcorrect.com" "$extensions/"
if ! $installed; then
    cp -r "$repo/packaging/linux/gnome-extension/tapcorrect@tapcorrect.com" "$extensions/"
    # The engine as an IBus component from the build, started by
    # ibus-daemon with --ibus as an installed one is. The system's folder
    # stays first: ibus-daemon exits without its own components.
    export IBUS_COMPONENT_PATH=/usr/share/ibus/component:$work/component
    mkdir -p "$work/component"
    "$engine" --xml | sed "s|<exec>.*</exec>|<exec>$engine --ibus</exec>|" >"$work/component/tapcorrect.xml"
fi

mkdir -p "$XDG_CONFIG_HOME/tapcorrect"
printf 'enabled=1\nlanguage=de\nlanguages=en,de\nautodetect=0\n' >"$XDG_CONFIG_HOME/tapcorrect/settings.conf"

gsettings set org.gnome.shell disable-user-extensions false
gsettings set org.gnome.shell welcome-dialog-last-shown-version '999'
gsettings set org.gnome.desktop.interface scaling-factor "$scale"
gsettings set org.gnome.desktop.interface enable-animations false
gsettings set org.gnome.desktop.a11y.applications screen-keyboard-enabled false
if [ -n "${TC_ORCA:-}" ]; then
    unset NO_AT_BRIDGE
    gsettings set org.gnome.desktop.interface toolkit-accessibility true
    gsettings set org.gnome.desktop.a11y.applications screen-reader-enabled true
    sed -i 's/language=de/language=en/' "$XDG_CONFIG_HOME/tapcorrect/settings.conf"
fi
if $installed; then
    gsettings set org.gnome.shell enabled-extensions "['tapcorrect-test@tapcorrect.com']"
else
    gsettings set org.gnome.shell enabled-extensions "['tapcorrect@tapcorrect.com', 'tapcorrect-test@tapcorrect.com']"
    gsettings set org.gnome.desktop.input-sources sources "[('xkb', 'de'), ('ibus', 'tapcorrect')]"
    gsettings set org.gnome.desktop.input-sources mru-sources "[('ibus', 'tapcorrect'), ('xkb', 'de')]"
fi
export TC_WORK=$work TC_HERE=$here TC_OUT=$out TC_INSTALLED=$installed

dbus-run-session -- bash -c '
    # GNOME leaves starting IBus to systemd where the unit is installed;
    # there is no systemd here.
    ibus-daemon --panel disable >"$TC_WORK/ibus.log" 2>&1 &
    for _ in $(seq 100); do [ "$(ibus address 2>/dev/null)" != "(null)" ] && [ -n "$(ibus address 2>/dev/null)" ] && break; sleep 0.1; done
    gnome-shell --headless --wayland --no-x11 --virtual-monitor 1280x720 >"$TC_WORK/shell.log" 2>&1 &
    for _ in $(seq 200); do
        gdbus introspect --session --dest com.tapcorrect.Test --object-path /com/tapcorrect/Test >/dev/null 2>&1 && break
        sleep 0.1
    done
    code=0
    if $TC_INSTALLED; then
        bash "$TC_HERE/setup_checks.sh" || code=1
        sleep 1
    fi
    export WAYLAND_DISPLAY=wayland-0 GDK_BACKEND=wayland
    sleep 1
    if [ -n "${TC_ORCA:-}" ]; then
        # Without a speech server it only writes down what it would say.
        # It asks an X screen for the keyboard; a real session has one.
        Xvfb :77 -screen 0 1280x720x24 >/dev/null 2>&1 &
        sleep 1
        # Ubuntu 24.04'"'"'s accessibility library ends Orca over a warning of
        # the D-Bus library otherwise, whatever is typed.
        DBUS_FATAL_WARNINGS=0 PYTHONFAULTHANDLER=1 DISPLAY=:77 orca --replace --debug-file "$TC_OUT/orca.log" >"$TC_OUT/orca-output.log" 2>&1 &
        reader=$!
        sleep 7
        grep -q "ORCA: Initialized" "$TC_OUT/orca.log" || { echo "Orca does not start"; tail -40 "$TC_OUT/orca-output.log"; }
        python3 "$TC_HERE/orca_speech.py" "$TC_OUT" || code=1
        # Where it stood, should it have hung.
        kill -ABRT $reader 2>/dev/null || true
    else
        python3 "$TC_HERE/gnome_bar.py" "$TC_OUT" || code=1
    fi
    if [ $code -ne 0 ]; then echo "--- ibus"; ibus list-engine 2>&1 | grep -i -B1 tapcorrect; tail -20 "$TC_WORK/ibus.log"; echo "--- shell log"; grep -v "^$" "$TC_WORK/shell.log" | tail -40; fi
    exit $code
'
