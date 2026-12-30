#!/usr/bin/env bash
# Builds the Debian/Ubuntu package from a Release build:
#
#   packaging/linux/build_deb.sh <build folder> <output folder> [version]
#
# version: as on Windows, yyyy.M.d.Hmm (today's when left out).
# Needs dpkg-deb and dpkg-shlibdeps (dpkg-dev). No root: the files get
# root as owner inside the package.
#
# What goes where:
#   /usr/lib/tapcorrect/ibus-engine-tapcorrect          the engine
#   /usr/lib/tapcorrect/tapcorrect-settings             the settings window
#   /usr/share/applications/com.tapcorrect.Settings...  it in the app list
#   /usr/share/tapcorrect/dictionaries/                 the word lists
#   /usr/share/ibus/component/tapcorrect.xml            IBus finds the engine
#   /usr/share/gnome-shell/extensions/tapcorrect@...    the bar in GNOME
#   /etc/xdg/autostart/tapcorrect-setup.desktop         once per user at login
#   /usr/share/doc/tapcorrect/                          licence and notices
#
# With TC_UPDATES=1 (the packages on tapcorrect.com) also the apt source new
# versions come from, see updates/postinst. Leave it out for a package of
# your own, or the next official version replaces it.
set -euo pipefail
build=$(realpath "$1")
out=$(realpath -m "$2")
version=${3:-$(date +%Y.%-m.%-d.%-H%M)}
maintainer=${TC_MAINTAINER:-"TapCorrect <hello@tapcorrect.com>"}
here=$(dirname "$(realpath "$0")")
repo=$(realpath "$here/../..")
engine=$build/bin/ibus-engine-tapcorrect
settings=$build/bin/tapcorrect-settings
[ -x "$engine" ] || { echo "no engine at $engine"; exit 1; }
[ -x "$settings" ] || { echo "no settings window at $settings (libgtk-4-dev, libadwaita-1-dev)"; exit 1; }
[ -d "$build/bin/dictionaries" ] || { echo "no word lists at $build/bin/dictionaries"; exit 1; }
arch=$(dpkg --print-architecture)

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
root=$work/root
mkdir -p "$root/DEBIAN" "$root/usr/lib/tapcorrect" "$root/usr/share/tapcorrect" \
         "$root/usr/share/ibus/component" "$root/usr/share/gnome-shell/extensions" \
         "$root/etc/xdg/autostart" "$root/usr/share/doc/tapcorrect" "$root/usr/share/applications"

install -m 0755 -s "$engine" "$settings" "$root/usr/lib/tapcorrect/"
cp -r "$build/bin/dictionaries" "$root/usr/share/tapcorrect/"
"$engine" --xml >"$root/usr/share/ibus/component/tapcorrect.xml"
cp -r "$repo/packaging/linux/gnome-extension/tapcorrect@tapcorrect.com" "$root/usr/share/gnome-shell/extensions/"
install -m 0644 "$here/tapcorrect-setup.desktop" "$root/etc/xdg/autostart/"
install -m 0644 "$here/com.tapcorrect.Settings.desktop" "$root/usr/share/applications/"
install -m 0644 "$repo/LICENSE" "$root/usr/share/doc/tapcorrect/copyright"
install -m 0644 "$repo/THIRD_PARTY_NOTICES.md" "$root/usr/share/doc/tapcorrect/"
find "$root" -type d -exec chmod 0755 {} +
find "$root/usr/share" "$root/etc" -type f -exec chmod 0644 {} +
# Text files with Windows line ends would read as part of a value.
find "$root/usr/share/ibus" "$root/usr/share/gnome-shell" "$root/usr/share/applications" "$root/etc" -type f -exec sed -i 's/\r$//' {} +

if [ "${TC_UPDATES:-0}" = 1 ]; then
    mkdir -p "$root/usr/share/keyrings" "$root/usr/share/tapcorrect/updates"
    install -m 0644 "$here/tapcorrect-archive-keyring.gpg" "$root/usr/share/keyrings/"
    for file in tapcorrect.sources 52tapcorrect; do
        sed 's/\r$//' "$here/updates/$file" >"$root/usr/share/tapcorrect/updates/$file"
    done
    for script in postinst postrm; do
        sed 's/\r$//' "$here/updates/$script" >"$root/DEBIAN/$script"
        chmod 0755 "$root/DEBIAN/$script"
    done
    find "$root/usr/share/keyrings" "$root/usr/share/tapcorrect/updates" -type d -exec chmod 0755 {} +
    chmod 0644 "$root/usr/share/tapcorrect/updates/"*
fi

# The libraries the programs link, with the versions this build needs.
mkdir -p "$work/shlibs/debian"
printf 'Source: tapcorrect\n\nPackage: tapcorrect\nArchitecture: any\n' >"$work/shlibs/debian/control"
depends=$(cd "$work/shlibs" && dpkg-shlibdeps -O "$root/usr/lib/tapcorrect/ibus-engine-tapcorrect" "$root/usr/lib/tapcorrect/tapcorrect-settings" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')

size=$(du -sk --exclude=DEBIAN "$root" | cut -f1)
cat >"$root/DEBIAN/control" <<EOF
Package: tapcorrect
Version: $version
Architecture: $arch
Maintainer: $maintainer
Installed-Size: $size
Depends: ibus, $depends
Suggests: gnome-shell
Section: utils
Priority: optional
Homepage: https://tapcorrect.com
Description: Autocorrect and word suggestions, like on a phone
 TapCorrect corrects typos and suggests words while you type, in every
 app, with a bar of three words above the cursor: Space takes the
 highlighted word, Backspace right after gives back what you typed.
 English, German and 18 more languages; everything stays on this computer.
 .
 It is an IBus input method. After installing, log out and in once: it is
 then added as an input source next to your keyboard layout, and on GNOME
 its extension draws the bar. The settings are in the input source menu
 and in the app list ("TapCorrect").
EOF
(cd "$root" && find usr etc -type f -exec md5sum {} + >DEBIAN/md5sums)
printf '/etc/xdg/autostart/tapcorrect-setup.desktop\n' >"$root/DEBIAN/conffiles"

mkdir -p "$out"
package=$out/tapcorrect_${version}_${arch}.deb
dpkg-deb --root-owner-group -Zxz --build "$root" "$package" >/dev/null
echo "$package"
