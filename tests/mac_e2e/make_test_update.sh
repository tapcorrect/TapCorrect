#!/bin/bash
# Puts an update into the test build's folder: the same app with another
# version, signed anew, its .zip and the signed update-mac.txt.
# Usage: tests/mac_e2e/make_test_update.sh <TapCorrect.app> <version> <folder with key.pem>
set -euo pipefail
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
new="$work/TapCorrect.app"
ditto "$1" "$new"
inside="$new/Contents/Library/Input Methods/TapCorrect.app"
for bundle in "$inside" "$new"; do
    plutil -replace CFBundleVersion -string "$2" "$bundle/Contents/Info.plist"
    codesign --force --sign - "$bundle"
done
zip="$3/TapCorrect-Mac-$2.zip"
rm -f "$zip"
ditto -c -k --keepParent "$new" "$zip"
printf '%s\nhttps://example.com/%s\n%s' "$2" "$(basename "$zip")" "$(shasum -a 256 "$zip" | cut -d ' ' -f 1)" > "$work/signed"
openssl dgst -sha256 -sign "$3/key.pem" -out "$work/signature" "$work/signed"
# From ASN.1 to the two numbers one after the other.
python3 - "$work/signature" <<'P' > "$work/hex"
import sys
data = open(sys.argv[1], "rb").read()
at, numbers = 2, []
for _ in range(2):
    size = data[at + 1]
    numbers.append(int.from_bytes(data[at + 2:at + 2 + size], "big"))
    at += 2 + size
print("%064x%064x" % tuple(numbers))
P
{ cat "$work/signed"; echo; cat "$work/hex"; } > "$3/update-mac.txt"
