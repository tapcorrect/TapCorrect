#!/usr/bin/env bash
# The package as installed, without installing it: in a private mount
# namespace (no root, nothing changes outside it) the package's files
# appear at their real paths, then gnome_bar.sh --installed runs against
# them: the login setup entry, the engine started by ibus-daemon from its
# component, the word lists from /usr/share/tapcorrect, the system-wide
# GNOME extension. Plus checks that the package holds what it must.
#
#   tests/linux_e2e/installed.sh <package.deb> <folder for the pictures>
set -euo pipefail
deb=$(realpath "$1")
out=$(realpath -m "$2")
here=$(dirname "$(realpath "$0")")

if [ "${3:-}" != --inside ]; then
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    dpkg-deb -x "$deb" "$work/pkg"
    code=0
    check() { if [ -e "$work/pkg$2" ]; then echo "PASS  package: $1"; else echo "FAIL  package: $1 ($2 missing)"; code=1; fi; }
    check "the engine" /usr/lib/tapcorrect/ibus-engine-tapcorrect
    check "its IBus component" /usr/share/ibus/component/tapcorrect.xml
    check "the word lists" /usr/share/tapcorrect/dictionaries/de_DE.txt
    check "the GNOME extension" /usr/share/gnome-shell/extensions/tapcorrect@tapcorrect.com/extension.js
    check "the login setup" /etc/xdg/autostart/tapcorrect-setup.desktop
    check "the licence" /usr/share/doc/tapcorrect/copyright
    grep -q '<exec>/usr/lib/tapcorrect/ibus-engine-tapcorrect --ibus</exec>' "$work/pkg/usr/share/ibus/component/tapcorrect.xml" \
        && echo "PASS  package: the component starts the installed engine" \
        || { echo "FAIL  package: the component's exec line"; code=1; }
    unshare --user --map-root-user --mount --propagation private \
        bash "$0" "$deb" "$out" --inside "$work/pkg" || code=1
    exit $code
fi

# Inside the namespace. /usr/share and /etc: the package laid over them.
pkg=$4
mount -n -t overlay overlay -o "lowerdir=$pkg/usr/share:/usr/share" /usr/share
mount -n -t overlay overlay -o "lowerdir=$pkg/etc:/etc" /etc
# /usr/lib holds other mounts (WSL's), which an overlay refuses: a new
# /usr/lib of the real entries plus the package's folder, built aside and
# moved into place in one step (programs need the libraries in between).
stash=$(mktemp -d); fresh=$(mktemp -d)
mount -n --rbind /usr/lib "$stash"
mount -n -t tmpfs tmpfs "$fresh"
for entry in "$stash"/* "$stash"/.[!.]*; do
    [ -e "$entry" ] || [ -L "$entry" ] || continue
    name=$(basename "$entry")
    if [ -L "$entry" ]; then cp -P "$entry" "$fresh/$name"
    elif [ -d "$entry" ]; then mkdir "$fresh/$name"; mount -n --rbind "$entry" "$fresh/$name"
    else touch "$fresh/$name"; mount -n --bind "$entry" "$fresh/$name"; fi
done
mkdir "$fresh/tapcorrect"
mount -n --bind "$pkg/usr/lib/tapcorrect" "$fresh/tapcorrect"
mount -n --move "$fresh" /usr/lib
[ -x /usr/lib/tapcorrect/ibus-engine-tapcorrect ] && [ -e /usr/lib/x86_64-linux-gnu/libc.so.6 ] || { echo "FAIL  the package laid over the system"; exit 1; }
exec bash "$here/gnome_bar.sh" --installed "$out"
