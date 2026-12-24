#!/usr/bin/env bash
# The IBus typing tests, invisible: a virtual X screen (Xvfb), a private
# session bus, a private home folder, ibus-daemon and the engine from the
# build, then e2e_ibus.py. Nothing reaches the desktop this runs on.
#
#   tests/linux_e2e/run.sh <build folder> [en] [de]
#
# TC_BAR=panel (IBus' candidate list, as GNOME draws it) or window (the
# engine's own bar, as on other X11 desktops: no GNOME, no Wayland, so the
# engine picks it by itself); both when unset. TC_SHOTS=<folder> saves
# pictures of the own bar.
set -euo pipefail
build=$(realpath "$1"); shift
here=$(dirname "$(realpath "$0")")
engine=$build/bin/ibus-engine-tapcorrect
[ -x "$engine" ] || { echo "no engine at $engine"; exit 1; }

# Never the real screen or session.
# No test moves a mouse pointer.
if grep -nE 'mousemove|POINTER_DEVICE|xdotool.*click' "$(dirname "$0")"/*.py "$(dirname "$0")"/gnome/*/*.js; then
    echo "these lines would move the mouse pointer"; exit 1
fi
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_RUNTIME_DIR IBUS_ADDRESS
work=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$work"' EXIT
export HOME=$work/home XDG_CONFIG_HOME=$work/home/.config XDG_DATA_HOME=$work/home/.local/share
export XDG_CACHE_HOME=$work/home/.cache XDG_RUNTIME_DIR=$work/run GSETTINGS_BACKEND=keyfile
export LANG=en_US.UTF-8 GTK_IM_MODULE=ibus NO_AT_BRIDGE=1
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"

# One no other run on this machine has.
number=$((90 + RANDOM % 400))
while [ -e /tmp/.X11-unix/X$number ] || ! mkdir "/tmp/tc-display-$number" 2>/dev/null; do number=$((number + 1)); done
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf "$work" "/tmp/tc-display-$number"' EXIT
display=:$number
Xvfb "$display" -screen 0 1280x800x24 -nolisten tcp >"$work/xvfb.log" 2>&1 &
export DISPLAY=$display
for _ in $(seq 50); do xdpyinfo >/dev/null 2>&1 && break; sleep 0.1; done

export TAPCORRECT_BAR_PROPERTY=1
unset XDG_CURRENT_DESKTOP XDG_SESSION_TYPE TAPCORRECT_BAR
code=0
for mode in ${TC_BAR:-panel window}; do
    echo "=== the bar: $mode"
    # Each mode from a clean slate: nothing learned, no settings.
    rm -rf "$XDG_DATA_HOME/tapcorrect" "$XDG_CONFIG_HOME/tapcorrect" "$XDG_CONFIG_HOME/ibus"
    if [ "$mode" = panel ]; then export TAPCORRECT_BAR=panel; else unset TAPCORRECT_BAR; fi
    TC_BAR=$mode dbus-run-session -- bash -c '
        ibus-daemon --panel=disable --emoji-extension=disable --replace --verbose >"'"$work"'/ibus.log" 2>&1 &
        for _ in $(seq 100); do ibus address >/dev/null 2>&1 && [ "$(ibus address)" != "(null)" ] && break; sleep 0.1; done
        "'"$engine"'" >"'"$work"'/engine.log" 2>&1 &
        sleep 0.5
        python3 "'"$here"'/e2e_ibus.py" "$@"
        code=$?
        if [ $code -ne 0 ]; then echo "--- engine log"; tail -20 "'"$work"'/engine.log"; echo "--- ibus log"; tail -20 "'"$work"'/ibus.log"; fi
        # The next mode must not find this daemon (its address file is per display).
        ibus exit >/dev/null 2>&1
        wait
        exit $code
    ' bash "$@" || code=1
done
exit $code
