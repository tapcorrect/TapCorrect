#!/usr/bin/env bash
# Run by gnome_bar.sh --installed inside the test session: what the
# session does at login (the package's autostart entry), then whether it
# set TapCorrect up, and that a second login changes nothing.
code=0
expect() {
    if [ "$2" = "$3" ]; then echo "PASS  setup: $1"; else echo "FAIL  setup: $1: got $2, expected $3"; code=1; fi
}
starts_with() {
    case $2 in "$3"*) echo "PASS  setup: $1";; *) echo "FAIL  setup: $1: got $2"; code=1;; esac
}
contains() {
    case $2 in *"$3"*) echo "PASS  setup: $1";; *) echo "FAIL  setup: $1: got $2"; code=1;; esac
}

command=$(sed -n 's/^Exec=//p' /etc/xdg/autostart/tapcorrect-setup.desktop)
$command
sources=$(gsettings get org.gnome.desktop.input-sources sources)
expect "the layout, then TapCorrect, as input sources" "$sources" "[('xkb', 'us'), ('ibus', 'tapcorrect')]"
starts_with "TapCorrect is the current source" "$(gsettings get org.gnome.desktop.input-sources mru-sources)" "[('ibus', 'tapcorrect')"
contains "the extension is on" "$(gsettings get org.gnome.shell enabled-extensions)" "'tapcorrect@tapcorrect.com'"
expect "the marker is written" "$([ -e "$XDG_CONFIG_HOME/tapcorrect/setup-done" ] && echo yes)" "yes"

# The shell runs already when the login setup does (as at a real login),
# and reads the recent sources only at its start: TapCorrect must become
# current in it anyway, without the test switching it.
shell_source=
for _ in $(seq 50); do
    shell_source=$(gdbus call --session --dest com.tapcorrect.Test --object-path /com/tapcorrect/Test \
        --method com.tapcorrect.Test.Bar | sed -n 's/.*"source":"\([^"]*\)".*/\1/p')
    [ "$shell_source" = tapcorrect ] && break
    sleep 0.1
done
expect "the running shell switches to TapCorrect" "$shell_source" "tapcorrect"

# The user takes TapCorrect out; the next login leaves it out.
gsettings set org.gnome.desktop.input-sources sources "[('xkb', 'us')]"
$command
expect "runs once only" "$(gsettings get org.gnome.desktop.input-sources sources)" "[('xkb', 'us')]"
gsettings set org.gnome.desktop.input-sources sources "$sources"
exit $code
