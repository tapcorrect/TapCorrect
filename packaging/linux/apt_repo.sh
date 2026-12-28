#!/usr/bin/env bash
# Makes the signed apt source that installed packages update from:
#
#   packaging/linux/apt_repo.sh <package.deb> <source folder> <secret key file>
#
# Writes <source folder>/dists/stable. The package itself is not copied: it
# is named as pool/<file name>, which the server maps to wherever the
# packages lie. Needs apt-ftparchive (apt-utils) and gpg.
#
# The indices are also there under their hashes (Acquire-By-Hash), the last
# source's too: a cache on the way may serve an old InRelease for minutes,
# and apt must still get the index that belongs to it.
set -euo pipefail
deb=$(realpath "$1")
mkdir -p "$2"; repo=$(realpath "$2")
key=$(realpath "$3")
suite=$repo/dists/stable
binary=$suite/main/binary-amd64
[ "$(dpkg-deb -f "$deb" Package)" = tapcorrect ] || { echo "not our package: $deb"; exit 1; }
[ "$(dpkg-deb -f "$deb" Architecture)" = amd64 ] || { echo "not an amd64 package: $deb"; exit 1; }

work=$(mktemp -d)
export GNUPGHOME=$work/gnupg
mkdir -m 0700 "$GNUPGHOME"
trap 'gpgconf --kill all; rm -rf "$work"' EXIT

mkdir -p "$work/pool" "$binary/by-hash/SHA256"
cp "$deb" "$work/pool/"
kept=$(sed -n 's/^ \([0-9a-f]\{64\}\) .*/\1/p' "$suite/InRelease" 2>/dev/null || true)
(cd "$work" && apt-ftparchive packages pool) >"$binary/Packages"
gzip -9nc "$binary/Packages" >"$binary/Packages.gz"

{
    echo "Origin: TapCorrect"
    echo "Label: TapCorrect"
    echo "Suite: stable"
    echo "Codename: stable"
    echo "Version: $(dpkg-deb -f "$deb" Version)"
    echo "Date: $(date -Ru | sed 's/+0000/UTC/')"
    echo "Architectures: amd64"
    echo "Components: main"
    echo "Acquire-By-Hash: yes"
    echo "Description: Autocorrect and word suggestions, like on a phone"
    echo "SHA256:"
    for file in Packages Packages.gz; do
        hash=$(sha256sum "$binary/$file" | cut -d' ' -f1)
        cp "$binary/$file" "$binary/by-hash/SHA256/$hash"
        kept="$kept $hash"
        echo " $hash $(stat -c %s "$binary/$file") main/binary-amd64/$file"
    done
    :
} >"$work/Release"
for file in "$binary/by-hash/SHA256/"*; do
    case " $(echo $kept) " in *" $(basename "$file") "*) ;; *) rm "$file" ;; esac
done

gpg --batch --quiet --import "$key"
gpg --batch --yes --digest-algo SHA256 --clearsign -o "$work/InRelease" "$work/Release"
gpg --batch --yes --digest-algo SHA256 --armor --detach-sign -o "$work/Release.gpg" "$work/Release"
cp "$work/Release" "$work/Release.gpg" "$work/InRelease" "$suite/"
echo "$repo: tapcorrect $(dpkg-deb -f "$deb" Version)"
