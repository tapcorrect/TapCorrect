#!/usr/bin/env bash
# Updates through the system's package manager, on a throwaway copy of this
# system (an overlay, gone afterwards): an older package is installed, the
# apt source of a newer one is served on this machine, and the system's
# automatic updates have to install it by themselves. The source is signed
# with a key made here.
#
#   sudo tests/linux_e2e/updates.sh <package.deb built with TC_UPDATES=1>
set -euo pipefail
deb=$(realpath "$1")
here=$(dirname "$(realpath "$0")")
repo=$(realpath "$here/../..")
[ "$(id -u)" = 0 ] || { echo "needs root (for the overlay)"; exit 1; }

if [ "${2:-}" != --inside ]; then
    exec unshare --mount --propagation private bash "$0" "$deb" --inside
fi

code=0
ok() { echo "PASS  $1"; }
bad() { echo "FAIL  $1"; code=1; }
check() { local name=$1; shift; if "$@" >/dev/null 2>&1; then ok "$name"; else bad "$name"; fi; }
not() { ! "$@"; }

work=$(mktemp -d /var/tmp/tc-updates.XXXX)
server=
trap '[ -z "$server" ] || kill $server; umount -R "$work/root" 2>/dev/null || true; umount "$work/rw" 2>/dev/null || true; rm -rf --one-file-system "$work"' EXIT
mkdir "$work/rw" "$work/root"
mount -t tmpfs tmpfs "$work/rw"
mkdir "$work/rw/upper" "$work/rw/work"
mount -t overlay overlay -o "lowerdir=/,upperdir=$work/rw/upper,workdir=$work/rw/work" "$work/root"
root=$work/root
mount -t proc proc "$root/proc"
mount --rbind /dev "$root/dev"
mount -t tmpfs tmpfs "$root/run"
mount -t tmpfs tmpfs "$root/tmp"
in_root() { chroot "$root" env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin HOME=/root LC_ALL=C.UTF-8 DEBIAN_FRONTEND=noninteractive "$@"; }
installed() { in_root dpkg-query -W -f '${Version}' tapcorrect 2>/dev/null; }
# Only our source: nothing is fetched from elsewhere.
rm -f "$root/etc/apt/sources.list" "$root"/etc/apt/sources.list.d/*
printf '#!/bin/sh\nexit 101\n' >"$root/usr/sbin/policy-rc.d"; chmod 0755 "$root/usr/sbin/policy-rc.d"

# The package as it is (older) and as a newer version of itself, both with
# the test key in place of ours.
export GNUPGHOME=$work/gnupg; mkdir -m 0700 "$GNUPGHOME"
gpg --batch --quiet --pinentry-mode loopback --passphrase '' --quick-gen-key 'Test <test@example.com>' rsa3072 sign never 2>/dev/null
gpg --batch --armor --export-secret-keys >"$work/key.asc"
gpg --batch --quiet --pinentry-mode loopback --passphrase '' --quick-gen-key 'Other <other@example.com>' rsa3072 sign never 2>/dev/null
gpg --batch --armor --export-secret-keys 'Other <other@example.com>' >"$work/other.asc"
dpkg-deb -R "$deb" "$work/tree"
check "the package brings our key" gpg --batch --show-keys "$work/tree/usr/share/keyrings/tapcorrect-archive-keyring.gpg"
gpg --batch --export 'Test <test@example.com>' >"$work/tree/usr/share/keyrings/tapcorrect-archive-keyring.gpg"
gpgconf --kill all; unset GNUPGHOME
package() { # version -> its file in the pool
    sed -i "s/^Version: .*/Version: $1/" "$work/tree/DEBIAN/control"
    dpkg-deb --root-owner-group -Zgzip -z1 --build "$work/tree" "$work/www/apt/pool/tapcorrect_$1_amd64.deb" >/dev/null
}
mkdir -p "$work/www/apt/pool"
package 2026.1.1.900; package 2026.1.1.1000; package 2026.1.2.010
publish() { "$repo/packaging/linux/apt_repo.sh" "$work/www/apt/pool/tapcorrect_$1_amd64.deb" "$work/www/apt" "$2" >/dev/null; }

publish 2026.1.1.1000 "$work/key.asc"
port=$((20000 + RANDOM % 20000))
python3 -m http.server --bind 127.0.0.1 --directory "$work/www" $port >"$work/server.log" 2>&1 &
server=$!
for _ in $(seq 50); do (echo >/dev/tcp/127.0.0.1/$port) 2>/dev/null && break; sleep 0.1; done

cp "$work/www/apt/pool/tapcorrect_2026.1.1.900_amd64.deb" "$root/tmp/old.deb"
in_root dpkg -i --force-depends /tmp/old.deb >"$work/log" 2>&1 || cat "$work/log"
[ "$(installed)" = 2026.1.1.900 ] && ok "the older version is installed" || bad "the older version is installed"
source=$root/etc/apt/sources.list.d/tapcorrect.sources
check "it added the source" grep -q '^URIs: https://tapcorrect.com/apt$' "$source"
sed -i "s|https://tapcorrect.com/apt|http://127.0.0.1:$port/apt|" "$source"

update() { in_root apt-get update -o APT::Update::Error-Mode=any >"$work/log" 2>&1; }
automatic() { in_root unattended-upgrade --debug >"$work/unattended.log" 2>&1; }
update && ok "apt reads the source, nothing to complain about" || { bad "apt reads the source"; cat "$work/log"; }
grep -q '^W:' "$work/log" && { bad "no warning from apt"; cat "$work/log"; } || ok "no warning from apt"
check "it asks for the index by its hash" grep -q 'by-hash/SHA256' "$work/server.log"
automatic || true
if [ "$(installed)" = 2026.1.1.1000 ]; then ok "the automatic updates installed the new version"; else bad "the automatic updates installed the new version ($(installed))"; tail -30 "$work/unattended.log"; fi
check "an edited source stays as it is" grep -q "127.0.0.1:$port" "$source"

# A later version, while the InRelease in a cache is still the last one.
cp "$work/www/apt/dists/stable/InRelease" "$work/InRelease.old"
publish 2026.1.2.010 "$work/key.asc"
cp "$work/www/apt/dists/stable/InRelease" "$work/InRelease.new"
cp "$work/InRelease.old" "$work/www/apt/dists/stable/InRelease"
rm -rf "$root"/var/lib/apt/lists/*
check "an InRelease older than the indices still works" update
cp "$work/InRelease.new" "$work/www/apt/dists/stable/InRelease"

# Someone else's signature.
cp -r "$work/www/apt/dists" "$work/dists.good"
publish 2026.1.2.010 "$work/other.asc"
rm -rf "$root"/var/lib/apt/lists/*
check "another key's signature is refused" not update
rm -rf "$work/www/apt/dists"; mv "$work/dists.good" "$work/www/apt/dists"

# Switched off by the user, by a line and by deleting the file.
echo 'Enabled: no' >>"$source"
update || true; automatic || true
[ "$(installed)" = 2026.1.1.1000 ] && ok "switched off, it stays on its version" || bad "switched off, it stays on its version"
sed -i '/^Enabled: no/d' "$source"
update || true; automatic || true
[ "$(installed)" = 2026.1.2.010 ] && ok "switched on again, it updates (.010 is newer than the day before)" || bad "switched on again, it updates ($(installed))"
rm "$source"
in_root dpkg -i --force-depends --force-downgrade /tmp/old.deb >/dev/null 2>&1 || true
check "a deleted source doesn't come back with a version" not test -e "$source"

in_root dpkg -r --force-depends tapcorrect >/dev/null 2>&1 || true
check "removed, nothing of the updates is left" not ls "$root/etc/apt/apt.conf.d/52tapcorrect" "$root/var/lib/tapcorrect"
in_root dpkg -i --force-depends /tmp/old.deb >/dev/null 2>&1 || true
check "installed again, the source is back" test -e "$source"
in_root dpkg -r --force-depends tapcorrect >/dev/null 2>&1 || true
check "removed with it" not test -e "$source"
check "apt has no complaint afterwards" update
exit $code
