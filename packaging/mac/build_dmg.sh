#!/bin/bash
# The disk image people download: the app, and the Applications folder to
# drag it to. (Opened right from the image, the app copies itself there.)
# Usage: packaging/mac/build_dmg.sh <TapCorrect.app> <out.dmg>
set -euo pipefail
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
ditto "$1" "$stage/TapCorrect.app"
ln -s /Applications "$stage/Applications"
hdiutil create -quiet -ov -volname TapCorrect -srcfolder "$stage" -fs HFS+ -format ULFO "$2"
