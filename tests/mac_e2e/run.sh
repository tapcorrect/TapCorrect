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
picture() { screencapture -x "$out/$1.png" || true; }

# One key after the other, as somebody types; "<" is Backspace.
keys() {
    osascript - "$1" <<'A'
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
xcrun clang++ -std=c++20 -fobjc-arc "$here/select_source.mm" -framework Carbon -framework Foundation -o "$out/select_source" || exit 1
"$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id"
selected=$?
check "TapCorrect is the input source" "$selected" "0"
picture selected

echo "== TextEdit"
defaults write com.apple.TextEdit RichText -int 0
defaults write com.apple.TextEdit NSShowAppCentricOpenPanelInsteadOfUntitledFile -bool false
osascript -e 'tell application "TextEdit" to activate' -e 'delay 3' -e 'tell application "TextEdit" to make new document' -e 'delay 2'
"$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id" > /dev/null
pgrep -fl "Input Methods/TapCorrect.app" || echo "(the input method isn't running yet)"
textedit() { osascript -e 'tell application "TextEdit" to get text of document 1'; }
clear_textedit() { osascript -e 'tell application "TextEdit" to set text of document 1 to ""' -e 'delay 0.5' > /dev/null; }
keys "I saw teh"
picture textedit-bar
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
osascript -e 'tell application "TextEdit" to quit saving no' || true

browser() { # app name, process arguments
    echo "== $1"
    open -na "$1" --args --user-data-dir="$(mktemp -d)" --no-first-run --no-default-browser-check \
        --disable-search-engine-choice-screen "file://$here/field.html"
    sleep 12
    osascript -e "tell application \"$1\" to activate" -e 'delay 2'
    "$out/select_source" "$HOME/Library/Input Methods/TapCorrect.app" "$id" > /dev/null
    title() { osascript -e "tell application \"$1\" to get title of active tab of front window"; }
    picture "$2-start"
    keys "I saw teh"
    picture "$2-bar"
    keys " "
    check "$1: Space corrects" "$(title "$1")" "[I saw the ]"
    keys "<"
    check "$1: Backspace brings the word back" "$(title "$1")" "[I saw teh]"
    picture "$2-end"
    osascript -e "tell application \"$1\" to quit" || true
}
browser "Google Chrome" chrome

log show --last 5m --style compact --predicate 'process == "TapCorrect"' > "$out/tapcorrect.log" 2>/dev/null || true
cp "$HOME"/Library/Logs/DiagnosticReports/TapCorrect* "$out/" 2>/dev/null || true
echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ]
