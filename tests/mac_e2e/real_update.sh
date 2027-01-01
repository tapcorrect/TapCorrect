#!/bin/bash
# The update people get: installs the version before the newest public one as
# a download, and waits until it has replaced itself from tapcorrect.com.
# Installs and types with real keys: only for a throwaway Mac (a CI machine).
# Usage: tests/mac_e2e/real_update.sh [folder for what it builds]
set -u
out="${1:-mac-update}"
here="$(cd "$(dirname "$0")" && pwd)"
id="com.tapcorrect.inputmethod.TapCorrect"
place="$HOME/Library/Input Methods/TapCorrect.app"
passed=0
failed=0
mkdir -p "$out"
[ "${CI:-}" == "true" ] || { echo "Only on a throwaway Mac (CI=true)." >&2; exit 2; }

check() { # what, got, wanted
    if [ "$2" == "$3" ]; then passed=$((passed + 1)); echo "PASS  $1"; else failed=$((failed + 1)); echo "FAIL  $1: '$2', wanted '$3'"; fi
}
script() { perl -e 'alarm 30; exec @ARGV' osascript "$@"; }
press() { script -e "tell application \"System Events\" to key code $1"; }
version() { plutil -extract CFBundleVersion raw "$1/Contents/Info.plist"; }
running() { pgrep -f 'Input Methods/TapCorrect.app' | head -1; }

releases="$(gh release list -R tapcorrect/PredictiveInput-Releases -L 100 --json tagName,publishedAt \
    --jq '[.[] | select(.tagName | startswith("mac-v"))] | sort_by(.publishedAt) | reverse | .[].tagName | ltrimstr("mac-v")')"
new="$(echo "$releases" | sed -n 1p)"
old="$(echo "$releases" | sed -n 2p)"
echo "from $old to $new"
check "tapcorrect.com offers the newest version" "$(curl -fsS https://tapcorrect.com/update-mac.txt | head -1 | tr -d '\r')" "$new"
curl -fsSL -o "$out/old.zip" "https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/mac-v$old/TapCorrect-Mac-$old.zip" || exit 1
ditto -x -k "$out/old.zip" /Applications
xattr -r -w com.apple.quarantine "00c1;$(printf '%x' "$(date +%s)");Safari;" /Applications/TapCorrect.app
xcrun clang++ -std=c++20 -fobjc-arc "$here/select_source.mm" -framework Carbon -framework Foundation -o "$out/select_source" || exit 1

open -a /Applications/TapCorrect.app
sleep 10
press 36
sleep 8
press 36
sleep 6
script -e 'tell application "System Events" to keystroke "q" using command down'
pkill -x "System Settings" || true
check "The old version is installed" "$(version "$place") $(version /Applications/TapCorrect.app)" "$old $old"
printf 'enabled=1\nlanguage=en\nlanguages=en,de\n' > "$HOME/Library/Application Support/TapCorrect/settings.conf"

use_tapcorrect() { perl -e 'alarm 40; exec @ARGV' "$out/select_source" "$place" "$id"; }
type_teh() {
    script -e 'tell application "System Events" to keystroke "a" using command down' -e 'tell application "System Events" to key code 51'
    sleep 1
    script - <<'A'
tell application "System Events"
    repeat with c in characters of "I saw teh"
        if contents of c is " " then
            key code 49
        else
            keystroke (contents of c)
        end if
        delay 0.1
    end repeat
    key code 49
end tell
A
    sleep 1
    script -e 'tell application "System Events" to get value of text area 1 of scroll area 1 of window 1 of process "TextEdit"'
}
defaults write com.apple.TextEdit RichText -int 0
defaults write -g NSAutomaticSpellingCorrectionEnabled -bool false
: > "$out/typed.txt"
open -a TextEdit "$out/typed.txt"
sleep 6
use_tapcorrect
check "Before the update: Space corrects" "$(type_teh)" "I saw the "
before="$(running)"
# It looks a minute after its start, then loads the new version and waits
# until nobody types.
started=$SECONDS
until [ "$(version "$place")" == "$new" ] && [ "$(running)" != "$before" ] || [ $((SECONDS - started)) -ge 420 ]; do sleep 2; done
echo "updated after $((SECONDS - started)) s"
check "Input method and app have updated themselves" "$(version "$place") $(version /Applications/TapCorrect.app)" "$new $new"
check "Apple's check accepts what is there now" "$(spctl -a -t exec /Applications/TapCorrect.app 2> /dev/null && echo yes)" "yes"
check "After the update: Space corrects, in the app that stayed open" "$(type_teh)" "I saw the "
echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ]
