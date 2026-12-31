#!/bin/bash
# Builds the app for both kinds of Mac (Apple's processors and Intel's) and
# joins the two into one, signed for this machine only.
# Usage: packaging/mac/build_app.sh <version> <folder> [more options for CMake]
# The app ends up in <folder>/TapCorrect.app.
set -euo pipefail
version="$1"
out="$2"
shift 2
root="$(cd "$(dirname "$0")/../.." && pwd)"
for arch in arm64 x86_64; do
    cmake -S "$root" -B "$out/$arch" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=$arch" "-DPI_VERSION=$version" "$@"
    cmake --build "$out/$arch"
done
app="$out/TapCorrect.app"
rm -rf "$app"
ditto "$out/arm64/bin/app/TapCorrect.app" "$app"
# The input method inside first: the app's signature covers it.
for bundle in "Contents/Library/Input Methods/TapCorrect.app" "."; do
    program="$bundle/Contents/MacOS/TapCorrect"
    lipo -create "$out/arm64/bin/app/TapCorrect.app/$program" "$out/x86_64/bin/app/TapCorrect.app/$program" -output "$app/$program"
    codesign --force --sign - "$app/$bundle"
done
codesign --verify --deep --strict "$app"
lipo -archs "$app/Contents/MacOS/TapCorrect"
