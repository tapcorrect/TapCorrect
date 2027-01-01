#!/bin/bash
# What blind people get from TapCorrect on a Mac: the names of everything in
# its windows, and what VoiceOver says in the settings and while typing.
# Installs the build, types with real keys and switches VoiceOver on: only for
# a throwaway Mac (a CI machine).
# Usage: tests/mac_e2e/voice.sh <TapCorrect.app> [folder for what was said]
set -u
app="$1"
out="${2:-mac-voice}"
here="$(cd "$(dirname "$0")" && pwd)"
id="com.tapcorrect.inputmethod.TapCorrect"
program=/Applications/TapCorrect.app/Contents/MacOS/TapCorrect
passed=0
failed=0
mkdir -p "$out"
[ "${CI:-}" == "true" ] || { echo "Only on a throwaway Mac (CI=true)." >&2; exit 2; }

check() { # what, got, wanted
    if [ "$2" == "$3" ]; then passed=$((passed + 1)); echo "PASS  $1"; else failed=$((failed + 1)); echo "FAIL  $1: '$2', wanted '$3'"; fi
}
script() { perl -e 'alarm 30; exec @ARGV' osascript "$@"; }
press() { script -e "tell application \"System Events\" to key code $1 ${2:-}"; }
front() { script -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $1) to true"; }
for tool in ax_names:ApplicationServices select_source:Carbon; do
    xcrun clang++ -std=c++20 -fobjc-arc "$here/${tool%:*}.mm" -framework "${tool#*:}" -framework Foundation -o "$out/${tool%:*}" || exit 1
done
names() { # what, process id
    "$out/ax_names" "$2" > "$out/names-$1.txt"
    # What keeps it busy, if it doesn't answer.
    grep -q "no window" "$out/names-$1.txt" && sample "$2" 3 -file "$out/busy-$1.txt" > /dev/null 2>&1
    check "$1: every control has a name of its own" "$(grep '^PROBLEM' "$out/names-$1.txt" | sort | uniq -c | tr '\n' ';')" ""
}

echo "== Names"
pkill -f 'TapCorrect.app/Contents/MacOS/TapCorrect' || true
rm -rf "$HOME/Library/Input Methods/TapCorrect.app" "$HOME/Library/Application Support/TapCorrect" /Applications/TapCorrect.app
ditto "$app" /Applications/TapCorrect.app
"$program" --welcome YES > /dev/null 2>&1 &
window=$!
sleep 8
front "$window"
names setup-1 "$window"
press 36
sleep 8
press 36
sleep 6
front "$window"
names setup-2 "$window"
press 36
sleep 2
names setup-3 "$window"
kill "$window"
support="$HOME/Library/Application Support/TapCorrect"
printf 'enabled=1\nlanguage=en\nlanguages=en,de\n' > "$support/settings.conf"
for _ in 1 2 3; do printf 'Fjordblick\nKowalski\n'; done > "$support/learned_words.txt"
open_page() { # page, language
    "$program" --page "$1" -AppleLanguages "($2)" > /dev/null 2>&1 &
    window=$!
    sleep "$([ "$1" == apps ] && echo 9 || echo 4)"
    front "$window"
}
close_page() { kill "$window"; wait "$window" 2> /dev/null; }
for look in en de; do
    for page in general language appearance apps shortcuts words updates; do
        open_page "$page" "$look"
        names "$page-$look" "$window"
        close_page
    done
done

echo "== VoiceOver"
csrutil status
defaults write com.apple.VoiceOver4/default SCREnableAppleScript -bool true
# Ctrl twice would offer dictation.
defaults write com.apple.HIToolbox AppleDictationAutoEnable -int 0
defaults write com.apple.VoiceOverTraining doNotShowSplashScreen -bool true
plist="$HOME/Library/Group Containers/group.com.apple.VoiceOver/Library/Preferences/com.apple.VoiceOver4/default"
defaults write "$plist" SCREnableAppleScript -bool true || true
sudo touch /private/var/db/Accessibility/.VoiceOverAppleScriptEnabled || true
voiceover=/System/Library/CoreServices/VoiceOver.app/Contents/MacOS
"$voiceover/VoiceOverStarter" > /dev/null 2>&1 &
sleep 12
pgrep -fl VoiceOver
screencapture -x "$out/voiceover.png" || true
# The system asks whether this script may talk to VoiceOver.
# The question comes when it likes, and until it is answered hardly anything
# is written down.
script -e 'tell application "VoiceOver" to get content of last phrase' > /dev/null 2>&1 &
asked=
for _ in $(seq 1 40); do
    if script -e 'tell application "System Events" to click button "Allow" of window 1 of process "UserNotificationCenter"' 2> /dev/null; then
        asked=yes
        break
    fi
    sleep 1
done
wait $!
check "VoiceOver may be asked what it said" "$asked" "yes"
said() { script -e 'tell application "VoiceOver" to get content of last phrase'; }
check "VoiceOver answers" "$(said > "$out/first.txt" 2>&1 && echo yes || cat "$out/first.txt")" "yes"

# Writes down each new phrase until the file "listening" is gone.
listen() { # name
    touch "$out/listening"
    {
        last=
        while [ -f "$out/listening" ]; do
            now="$(said 2> /dev/null)"
            [ "$now" != "$last" ] && echo "$now"
            last="$now"
        done
    } > "$out/said-$1.txt" &
    ear=$!
}
stop_listening() { sleep 2; rm -f "$out/listening"; wait "$ear"; echo "-- $1"; cat "$out/said-$1.txt"; }
for page in general shortcuts appearance updates; do
    open_page "$page" en
    listen "$page"
    for _ in $(seq 1 30); do press 124 "using {control down, option down}"; sleep 0.4; done
    stop_listening "$page"
    close_page
done

defaults write com.apple.TextEdit RichText -int 0
: > "$out/typed.txt"
open -a TextEdit "$out/typed.txt"
sleep 6
perl -e 'alarm 40; exec @ARGV' "$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id"
type_slowly() {
    script - "$1" <<'A'
on run argv
    tell application "System Events"
        repeat with c in characters of (item 1 of argv)
            if contents of c is "<" then
                key code 51
            else if contents of c is " " then
                key code 49
            else
                keystroke (contents of c)
            end if
            delay 0.5
        end repeat
    end tell
end run
A
}
listen typing
type_slowly "I saw teh "
stop_listening typing
check "While typing: the bar is no dialog to VoiceOver" "$(grep -c dialog "$out/said-typing.txt")" "0"
check "While typing: the text isn't read again" "$(grep -c 'edit text Insertion' "$out/said-typing.txt")" "0"
check "While typing: the corrected word is read out" "$(grep -c '^the$' "$out/said-typing.txt")" "1"
listen back
type_slowly "<"
sleep 1
stop_listening back
listen next
type_slowly " wonderful "
stop_listening next
screencapture -x "$out/typing.png" || true
"$voiceover/VoiceOver" quit > /dev/null 2>&1 || pkill -x VoiceOver || true

echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ]
