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
# The way people do it: the disk image as a download, dragged to the
# Applications folder with the Finder.
curl -fsSL -o "$out/old.dmg" "https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/mac-v$old/TapCorrect-Mac-$old.dmg" || exit 1
xattr -w com.apple.quarantine "00c1;$(printf '%x' "$(date +%s)");Safari;" "$out/old.dmg"
hdiutil attach -quiet -nobrowse "$out/old.dmg"
echo "seen  in the disk image, marked: $(xattr -p com.apple.quarantine /Volumes/TapCorrect/TapCorrect.app 2>&1 | cut -c 1-4)"
script -e 'tell application "Finder" to duplicate (POSIX file "/Volumes/TapCorrect/TapCorrect.app" as alias) to (POSIX file "/Applications" as alias)' > /dev/null 2>&1
echo "seen  copied by the Finder: $([ -d /Applications/TapCorrect.app ] && echo yes || echo no), marked: $(xattr -p com.apple.quarantine /Applications/TapCorrect.app 2>&1 | cut -c 1-4)"
xcrun clang++ -std=c++20 -fobjc-arc "$here/select_source.mm" -framework Carbon -framework Foundation -o "$out/select_source" || exit 1

# What is in front, in words, without the name of who signed the app.
signer="$(codesign -dvv /Applications/TapCorrect.app 2>&1 | sed -n 's/^Authority=Developer ID Application: \(.*\) (.*/\1/p')"
seen() {
    echo "seen  $1: $(script - 2>&1 <<'A' | tr '\n' ' ' | sed "s/${signer:-nobody}/<signer>/g" | cut -c 1-900
set told to ""
tell application "System Events"
    try
        set told to "front " & (name of first process whose frontmost is true)
    end try
    repeat with one in (every process whose name is in {"TapCorrect", "CoreServicesUIAgent", "System Settings", "UserNotificationCenter", "universalAccessAuthWarn", "TextInputMenuAgent"})
        set told to told & " | " & (name of one) & ", windows " & (count of windows of one)
        repeat with w in windows of one
            try
                set told to told & " [" & (name of w) & "]"
            end try
            try
                set told to told & " texts " & ((value of static texts of w) as text)
            end try
            try
                set told to told & " buttons " & ((name of buttons of w) as text)
            end try
        end repeat
    end repeat
end tell
return told
A
    )"
    echo "seen  $1: runs from $(ps -axo comm= | grep 'TapCorrect.app/Contents/MacOS/TapCorrect$' | sed 's|/private/var/folders/.*/AppTranslocation/.*|a place of its own (translocated)|' | tr '\n' ' ')"
}
until_true() { # seconds, command
    local end=$((SECONDS + $1)); shift
    until "$@"; do [ $SECONDS -lt $end ] || return 1; sleep 1; done
}
set_up_in_front() {
    [ "$(script -e 'tell application "System Events" to get (name of first process whose frontmost is true) & (count of windows of process "TapCorrect")' 2> /dev/null)" == "TapCorrect1" ]
}
there() { [ -n "$(version "$place" 2> /dev/null)" ]; }
allowed() { perl -e 'alarm 20; exec @ARGV' "$out/select_source" - "$id" enable | grep -q 'enabled already'; }

open -a /Applications/TapCorrect.app
until_true 60 set_up_in_front
check "Dragged to Applications, the set-up comes up" "$(set_up_in_front && echo yes)" "yes"
if ! set_up_in_front; then
    seen "nothing came up"
    # The other way: opened right from the disk image.
    pkill -x TapCorrect
    rm -rf /Applications/TapCorrect.app
    open /Volumes/TapCorrect/TapCorrect.app
    until_true 60 set_up_in_front
    check "Opened from the disk image, the set-up comes up" "$(set_up_in_front && echo yes)" "yes"
fi
sleep 2
seen "before the first Return"
press 36
until_true 20 there || echo "seen  no input method after the first Return"
sleep 6
seen "before the second Return"
press 36
sleep 6
seen "after the second Return"
check "The input method is allowed" "$(allowed && echo yes)" "yes"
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
