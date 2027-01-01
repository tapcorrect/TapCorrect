#!/bin/bash
# Checks a signed app, or the disk image with it, as macOS does: every program in it, for both kinds of
# processor, signed by Apple's rules for apps outside the App Store.
# Usage: packaging/mac/check_signature.sh <TapCorrect.app or .dmg> [team id]
set -uo pipefail
app="$1"
team="${2:-7H7SM8ULK9}"
failed=0
check() { # what, result of the command before
    if [ "$2" == 0 ]; then echo "PASS  $1"; else echo "FAIL  $1"; failed=1; fi
}
# 1.2.840.113635.100.6.1.13 marks a "Developer ID Application" certificate.
wanted="=anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and certificate leaf[subject.OU] = \"$team\""
if [ "${app##*.}" == dmg ]; then
    codesign --verify --strict -R "$wanted" "$app" 2> /dev/null
    check "the disk image: signed with our Developer ID" $?
    xcrun stapler validate -q "$app" > /dev/null 2>&1
    check "the disk image: Apple's ticket is attached" $?
    spctl --assess --type open --context context:primary-signature "$app" 2> /dev/null
    check "the disk image: Gatekeeper lets it open" $?
    place="$(mktemp -d)"
    hdiutil attach -quiet -nobrowse -mountpoint "$place" "$app"
    spctl --assess --type execute "$place/TapCorrect.app" 2> /dev/null
    check "the app in it: Gatekeeper lets it open" $?
    hdiutil detach -quiet -force "$place"
    exit $failed
fi
for bundle in "$app" "$app/Contents/Library/Input Methods/TapCorrect.app"; do
    name="${bundle#"$app"}"
    name="${name:-the app}"
    for arch in arm64 x86_64; do
        # Not printed: what codesign says names the person who signed.
        said="$(codesign --verify --strict --verbose=2 --arch "$arch" "$bundle" 2>&1)"
        result=$?
        check "$name, $arch: the signature is valid" $result
        [ $result == 0 ] || echo "$said" | sed "s|.*/||" | head -5
        codesign --verify --strict --arch "$arch" -R "$wanted" "$bundle" 2> /dev/null
        check "$name, $arch: signed with our Developer ID" $?
        about="$(codesign --display --verbose=4 --arch "$arch" "$bundle" 2>&1)"
        echo "$about" | grep -q 'flags=.*runtime'
        check "$name, $arch: hardened runtime" $?
        echo "$about" | grep -q '^Timestamp='
        check "$name, $arch: with Apple's time stamp" $?
    done
done
codesign --verify --deep --strict "$app" 2> /dev/null
check "everything inside is covered" $?
# Apple's own check ("notarizing"), its answer inside the app: works offline.
xcrun stapler validate -q "$app" > /dev/null 2>&1
check "Apple's ticket is attached" $?
spctl --assess --type execute "$app" 2> /dev/null
check "Gatekeeper lets it open" $?
echo "Gatekeeper: $(spctl --assess --type execute --verbose=2 "$app" 2>&1 | grep '^source=\|: accepted\|: rejected' | sed 's|.*/||' | tr '\n' ' ')"
exit $failed
