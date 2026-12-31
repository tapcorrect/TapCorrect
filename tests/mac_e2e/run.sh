#!/bin/bash
# Types into real apps on a Mac with TapCorrect as the input method, and
# checks what comes out. Installs the build for this user, changes the input
# source and types with real keys: for a throwaway Mac (a CI machine), not
# for one somebody works on. The keyboard only, no pointer.
# Usage: tests/mac_e2e/run.sh <TapCorrect.app> [folder for pictures and logs]
set -u
app="$1"
out="${2:-mac-e2e}"
here="$(cd "$(dirname "$0")" && pwd)"
id="com.tapcorrect.inputmethod.TapCorrect"
passed=0
failed=0
mkdir -p "$out"

if [ "${CI:-}" != "true" ]; then
    echo "This types into the apps in front: only on a throwaway Mac (CI=true)." >&2
    exit 2
fi

check() { # what, got, wanted
    if [ "$2" == "$3" ]; then
        passed=$((passed + 1)); echo "PASS  $1: '$2'"
    else
        failed=$((failed + 1)); echo "FAIL  $1: '$2', wanted '$3'"
    fi
}
# A script that waits for an answer nobody gives ends after half a minute.
script() { perl -e 'alarm 30; exec @ARGV' osascript "$@"; }
use_tapcorrect() { perl -e 'alarm 40; exec @ARGV' "$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id" 2> /dev/null; }
picture() { screencapture -x "$out/$1.png" || true; }

# The bar is on the screen, one window, its top between these two heights:
# next to the line that is typed.
check_bar() {
    local bar
    bar="$("$out/bar_window")"
    echo "the bar (x y width height): $bar"
    check "$1: the bar is shown while typing" "$(echo "$bar" | grep -c '^[0-9]')" "1"
    check "$1: the bar is next to the text" \
        "$(echo "$bar" | awk -v from="$2" -v to="$3" 'NR == 1 { print ($2 >= from && $2 <= to) ? "yes" : "no" }')" "yes"
}

# One key after the other, as somebody types; "<" is Backspace.
keys() {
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
            delay 0.08
        end repeat
    end tell
    delay 0.6
end run
A
}

echo "== Install and select"
mkdir -p "$HOME/Library/Input Methods" "$HOME/Library/Application Support/TapCorrect"
rm -rf "$HOME/Library/Input Methods/TapCorrect.app"
ditto "$app" "$HOME/Library/Input Methods/TapCorrect.app"
printf 'enabled=1\nlanguage=en\nlanguages=en,de\n' > "$HOME/Library/Application Support/TapCorrect/settings.conf"
# The Mac's own corrections would hide what ours do.
for key in NSAutomaticSpellingCorrectionEnabled NSAutomaticCapitalizationEnabled NSAutomaticPeriodSubstitutionEnabled \
    NSAutomaticQuoteSubstitutionEnabled NSAutomaticDashSubstitutionEnabled NSAutomaticInlinePredictionEnabled; do
    defaults write -g "$key" -bool false
done
xcrun clang++ -std=c++20 -fobjc-arc "$here/bar_window.mm" -framework CoreGraphics -framework Foundation -o "$out/bar_window" || exit 1
xcrun clang++ -std=c++20 -fobjc-arc "$here/select_source.mm" -framework Carbon -framework Foundation -o "$out/select_source" || exit 1
"$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id" enable &
enabling=$!
# "Allow ... to enable TapCorrect?": the system's question about any new
# input method. Return presses its default button, Allow.
sleep 6
picture question
script -e 'tell application "System Events" to key code 36'
sleep 2
kill "$enabling" 2> /dev/null
pkill -x "System Settings" || true
sleep 1
use_tapcorrect
selected=$?
check "TapCorrect is the input source" "$selected" "0"
picture selected

echo "== TextEdit"
defaults write com.apple.TextEdit RichText -int 0
defaults write com.apple.TextEdit NSShowAppCentricOpenPanelInsteadOfUntitledFile -bool false
# No Apple events to the apps themselves: each would need the user's consent.
# The text is read through the accessibility interface instead.
: > "$out/typed.txt"
open -a TextEdit "$out/typed.txt"
sleep 6
use_tapcorrect
pgrep -fl "Input Methods/TapCorrect.app" || echo "(the input method isn't running yet)"
textedit() { script -e 'tell application "System Events" to get value of text area 1 of scroll area 1 of window 1 of process "TextEdit"'; }
clear_textedit() { script -e 'tell application "System Events"' -e 'keystroke "a" using command down' -e 'delay 0.3' -e 'key code 51' -e 'end tell' -e 'delay 0.5'; }
keys "I saw teh"
picture textedit-bar
check_bar TextEdit 40 160
keys " "
check "TextEdit: Space corrects" "$(textedit)" "I saw the "
keys "<"
check "TextEdit: Backspace brings the word back" "$(textedit)" "I saw teh"
clear_textedit
keys "I saw teh, yes"
check "TextEdit: a comma corrects" "$(textedit)" "I saw the, yes"
clear_textedit
keys "This is a plain sentence "
check "TextEdit: right words stay" "$(textedit)" "This is a plain sentence "
clear_textedit
sed -i '' 's/^language=en$/language=de/' "$HOME/Library/Application Support/TapCorrect/settings.conf"
keys "Ich habe das nciht "
check "TextEdit: German" "$(textedit)" "Ich habe das nicht "
clear_textedit
sed -i '' 's/^language=de$/language=en/' "$HOME/Library/Application Support/TapCorrect/settings.conf"
pkill -x TextEdit || true

logs() {
    perl -e 'alarm 90; exec @ARGV' log show --debug --info --last 5m --style compact --predicate 'process == "TapCorrect"' > "$out/tapcorrect.log" 2>/dev/null || true
    cp "$HOME"/Library/Logs/DiagnosticReports/TapCorrect* "$out/" 2>/dev/null || true
}
logs

browser() { # app name, process arguments
    echo "== $1"
    # Started directly: "open" waits as long as the browser asks for the
    # keychain, which a fresh profile doesn't need here.
    "/Applications/$1.app/Contents/MacOS/$1" --user-data-dir="$(mktemp -d)" --no-first-run --no-default-browser-check \
        --use-mock-keychain --disable-search-engine-choice-screen "file://$here/field.html" > "$out/$2.log" 2>&1 &
    sleep 12
    picture "$2-opened"
    script -e "tell application \"System Events\" to set frontmost of process \"$1\" to true"
    use_tapcorrect
    # "[text] - Google Chrome": the page's title in the window's.
    title() { script -e "tell application \"System Events\" to get name of window 1 of process \"$1\"" | sed 's/\].*/]/'; }
    picture "$2-start"
    keys "I saw teh"
    picture "$2-bar"
    # The field begins about 270 points down.
    check_bar "$1" 190 340
    keys " "
    check "$1: Space corrects" "$(title "$1")" "[I saw the ]"
    keys "<"
    check "$1: Backspace brings the word back" "$(title "$1")" "[I saw teh]"
    picture "$2-end"
    pkill -x "$1" || true
}
browser "Google Chrome" chrome
logs

echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ]
