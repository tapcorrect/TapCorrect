#!/bin/bash
# Types into real apps on a Mac with TapCorrect as the input method, and
# checks what comes out. Installs the build for this user, changes the input
# source and types with real keys: for a throwaway Mac (a CI machine), not
# for one somebody works on.
# Usage: tests/mac_e2e/run.sh <TapCorrect.app> [folder for pictures and logs] [folder with the updates' test key]
set -u
app="$1"
out="${2:-mac-e2e}"
updates="${3:-}"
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

# One key after the other, as somebody types; "<" is Backspace, "^" Esc,
# "_" Ctrl tapped on its own.
keys() {
    script - "$1" <<'A'
on run argv
    tell application "System Events"
        repeat with c in characters of (item 1 of argv)
            if contents of c is "<" then
                key code 51
            else if contents of c is "^" then
                key code 53
            else if contents of c is "_" then
                key down control
                key up control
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

# Keys by where they are, whatever the layout makes of them.
codes() {
    script - "$@" <<'A'
on run argv
    tell application "System Events"
        repeat with c in argv
            key code (c as integer)
            delay 0.08
        end repeat
    end tell
    delay 0.6
end run
A
}
settings="$HOME/Library/Application Support/TapCorrect/settings.conf"
excluded="$HOME/Library/Application Support/TapCorrect/excluded_apps.txt"
language() { sed -i '' "s/^language=.*/language=$1/" "$settings"; }

echo "== Install and select"
rm -rf "$HOME/Library/Input Methods/TapCorrect.app" "$HOME/Library/Application Support/TapCorrect" /Applications/TapCorrect.app
# Put into Applications as it came from the download: the system opens it from
# a place of its own, and it has to get out of there. Only the signed app
# comes with the mark.
if xattr -p com.apple.quarantine "$app" > /dev/null 2>&1; then
    ditto "$app" /Applications/TapCorrect.app
    xattr -w com.apple.quarantine "$(xattr -p com.apple.quarantine "$app")" /Applications/TapCorrect.app
    perl -e 'alarm 30; exec @ARGV' open /Applications/TapCorrect.app
    sleep 20
    check "Put into Applications with the download's mark, the app runs from there" \
        "$(ps -axo comm= | grep 'TapCorrect.app/Contents/MacOS/TapCorrect$')" "/Applications/TapCorrect.app/Contents/MacOS/TapCorrect"
    check "Put into Applications with the download's mark, the set-up is there" \
        "$(script -e 'tell application "System Events" to count windows of process "TapCorrect"')" "1"
    pkill -x TapCorrect
    sleep 2
    rm -rf /Applications/TapCorrect.app "$HOME/Library/Application Support/TapCorrect"
fi
# As a new user: the disk image, and the app opened right from it.
bash "$here/../../packaging/mac/build_dmg.sh" "$app" "$out/TapCorrect.dmg"
echo "the disk image: $(du -m "$out/TapCorrect.dmg" | cut -f 1) MB"
hdiutil attach -quiet -nobrowse "$out/TapCorrect.dmg"
perl -e 'alarm 30; exec @ARGV' open /Volumes/TapCorrect/TapCorrect.app
sleep 12
check "Opened from the disk image, the app runs from Applications" \
    "$(ps -axo comm= | grep 'TapCorrect.app/Contents/MacOS/TapCorrect$')" "/Applications/TapCorrect.app/Contents/MacOS/TapCorrect"
not_marked() { check "$1 doesn't count as a download" "$(xattr -r "$2" 2>&1 | grep -c 'quarantine\|No such')" "0"; }
not_marked "The app's copy in Applications" /Applications/TapCorrect.app
hdiutil detach -quiet -force /Volumes/TapCorrect
rm "$out/TapCorrect.dmg"
oldest() { xcrun vtool -show-build "$1/Contents/MacOS/TapCorrect" | awk '$1 == "minos" { print $2; exit }'; }
check "The app runs from this macOS on" "$(oldest /Applications/TapCorrect.app)" "13.3"
check "The input method runs from this macOS on" \
    "$(oldest '/Applications/TapCorrect.app/Contents/Library/Input Methods/TapCorrect.app')" "13.3"
# The Mac's own corrections would hide what ours do.
for key in NSAutomaticSpellingCorrectionEnabled NSAutomaticCapitalizationEnabled NSAutomaticPeriodSubstitutionEnabled \
    NSAutomaticQuoteSubstitutionEnabled NSAutomaticDashSubstitutionEnabled NSAutomaticInlinePredictionEnabled; do
    defaults write -g "$key" -bool false
done
xcrun clang++ -std=c++20 -fobjc-arc "$here/bar_window.mm" -framework CoreGraphics -framework Foundation -o "$out/bar_window" || exit 1
xcrun clang++ -std=c++20 -fobjc-arc "$here/select_source.mm" -framework Carbon -framework Foundation -o "$out/select_source" || exit 1
xcrun clang++ -std=c++20 -fobjc-arc "$here/click.mm" -framework ApplicationServices -o "$out/click" || exit 1
press() { script -e "tell application \"System Events\" to key code $1"; }
quit_app() { script -e 'tell application "System Events" to keystroke "q" using command down'; sleep 2; }
# The app opened with its set-up, Return is "Next".
picture setup-1
press 36
# "Allow ... to enable TapCorrect?": the system's question about any new
# input method. Return presses its default button, Allow.
sleep 8
picture question
press 36
sleep 6
picture setup-2
check "Set-up: the input method is allowed" \
    "$(perl -e 'alarm 40; exec @ARGV' "$out/select_source" - "$id" enable | grep -c 'enabled already')" "1"
not_marked "The input method" "$HOME/Library/Input Methods/TapCorrect.app"
check "Set-up: the Mac's languages are ticked" "$(grep '^languages=' "$settings")" "languages=en"
press 36
sleep 2
picture setup-3
quit_app
pkill -x "System Settings" || true
# Sharp pictures of every page, in both languages.
xcrun clang++ -std=c++20 -fobjc-arc "$here/sharp_screen.mm" -framework CoreGraphics -framework Foundation -o "$out/sharp_screen" || exit 1
"$out/sharp_screen" > "$out/sharp_screen.log" 2>&1 &
sharp=$!
sleep 5
cat "$out/sharp_screen.log"
for look in en de; do
    for page in setup general language appearance apps shortcuts words updates; do
        how="--page $page"
        [ "$page" == setup ] && # With a value: AppKit pairs each word with the next, and would open
        # what is left over as a document.
        how="--welcome YES"
        /Applications/TapCorrect.app/Contents/MacOS/TapCorrect $how -AppleLanguages "($look)" > "$out/window.log" 2>&1 &
        window=$!
        started=$SECONDS
        until "$out/bar_window" | grep -q '^[0-9]' || [ $((SECONDS - started)) -ge 20 ]; do sleep 0.2; done
        took=$((SECONDS - started))
        script -e "tell application \"System Events\" to set frontmost of (first process whose unix id is $window) to true"
        sleep "$([ "$page" == apps ] && echo 8 || echo 2)"
        echo "its windows (x y width height): $("$out/bar_window" | tr '\n' ';')"
        screencapture -x "$out/window-$page-$look.png"
        check "Settings window ($look): $page is open soon" "$([ "$took" -lt 4 ] && echo yes || echo "after $took s")" "yes"
        kill "$window"
        wait "$window" 2> /dev/null
    done
done
kill "$sharp"
sleep 3
printf 'enabled=1\nlanguage=en\nlanguages=en,de\n' > "$settings"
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
keys "I saw teh_"
check "TextEdit: Ctrl tapped takes the right word" "$(textedit)" "I saw Tehran "
clear_textedit
keys "I saw teh^ "
check "TextEdit: Esc keeps the word" "$(textedit)" "I saw teh "
clear_textedit
# Not even for a moment gone between two letters.
check_steady() { # app name
    keys "wo"
    "$out/bar_window" watch 6 > "$out/steady.txt" &
    local watching=$!
    sleep 0.5
    keys "nderful"
    wait "$watching"
    check "$1: the bar stays from letter to letter" "$(cat "$out/steady.txt")" "stayed"
}
clear_textedit
check_steady TextEdit
clear_textedit
# The bar's three words side by side: its middle, and a third from the end.
click_bar() { # how far along, in percent
    "$out/bar_window" | head -1 | { read -r x y width height && "$out/click" $((x + width * $1 / 100)) $((y + height / 2)); }
    sleep 1
}
keys "I saw teh"
click_bar 50
check "TextEdit: a click on the bar's middle word takes it" "$(textedit)" "I saw the "
clear_textedit
keys "I saw teh"
click_bar 10
keys " "
check "TextEdit: a click on the typed word keeps it" "$(textedit | sed 's/ *$//')" "I saw teh"
clear_textedit
keys "I saw teh"
script -e 'tell application "System Events" to get position of text area 1 of scroll area 1 of window 1 of process "TextEdit"' |
    { IFS=', ' read -r x y && "$out/click" $((x + 300)) $((y + 150)); }
sleep 1
check "TextEdit: a click elsewhere closes the bar" "$("$out/bar_window" | grep -c '^[0-9]')" "0"
clear_textedit
keys "the house "
check "TextEdit: a sentence start gets its capital" "$(textedit)" "The house "
clear_textedit
echo "sentencestarts=0" >> "$settings"
keys "the house "
check "TextEdit: not with that switched off" "$(textedit)" "the house "
sed -i '' "/^sentencestarts=/d" "$settings"
clear_textedit
keys "I saw u "
check "TextEdit: a single small letter stays" "$(textedit)" "I saw u "
clear_textedit
printf '+com.apple.textedit\tTextEdit\n' > "$excluded"
keys "I saw teh "
check "TextEdit: left alone as an excluded app" "$(textedit)" "I saw teh "
rm "$excluded"
clear_textedit
language de
keys "Ich habe das nciht "
check "TextEdit: German" "$(textedit)" "Ich habe das nicht "
clear_textedit

echo "== TextEdit with a German keyboard"
perl -e 'alarm 40; exec @ARGV' "$out/select_source" - com.apple.keylayout.German
use_tapcorrect
# Chosen by a program, it reaches the field in front only with a new focus.
script -e 'tell application "System Events" to set frontmost of process "Finder" to true'
sleep 1
script -e 'tell application "System Events" to set frontmost of process "TextEdit" to true'
sleep 1
# The input method answers a change of the keyboard once and rests again.
spent() { ps -o time= -p "$(pgrep -f 'Input Methods/TapCorrect.app' | head -1)" | awk -F: '{ print ($1 * 60 + $2) * 100 }'; }
before="$(spent)"
sleep 4
check "German keyboard: the input method rests" "$([ $(($(spent) - before)) -lt 50 ] && echo yes || echo no)" "yes"
codes 16 13 14 34 49
check "German keyboard: Z and Y are where they belong" "$(textedit)" "Zwei "
clear_textedit
codes 1 4 8 41 45 49
check "German keyboard: an umlaut key" "$(textedit)" "$(printf 'Sch\303\266n ')"
clear_textedit
# The acute accent first, then the letter.
codes 8 0 3 24 14 49
check "German keyboard: a dead key" "$(textedit | tr C c)" "$(printf 'caf\303\251 ')"
clear_textedit
language en
perl -e 'alarm 40; exec @ARGV' "$out/select_source" - com.apple.keylayout.US > /dev/null
use_tapcorrect
pkill -x TextEdit || true

logs() {
    perl -e 'alarm 90; exec @ARGV' log show --debug --info --last 15m --style compact --predicate 'process == "TapCorrect"' > "$out/tapcorrect.log" 2>/dev/null || true
    cp "$HOME"/Library/Logs/DiagnosticReports/TapCorrect* "$out/" 2>/dev/null || true
}
logs

# What a browser's text field does. The program is running already.
# A word of its own for each: typed and kept three times, it would be learned.
browser_checks() { # app name, its process, name for the pictures, the word typed, the right one
    sleep 12
    script -e "tell application \"System Events\" to set frontmost of process \"$2\" to true"
    use_tapcorrect
    # "[text] - Google Chrome": the page's title in the window's.
    title() { script -e "tell application \"System Events\" to get name of window 1 of process \"$1\"" | sed 's/\].*/]/'; }
    picture "$3-start"
    keys "I saw $4"
    picture "$3-bar"
    # The field begins somewhat above the middle of the screen.
    check_bar "$1" 150 380
    keys " "
    check "$1: Space corrects" "$(title "$2")" "[I saw $5 ]"
    keys "<"
    check "$1: Backspace brings the word back" "$(title "$2")" "[I saw $4]"
    keys " and $4, yes"
    check "$1: a comma corrects, the word given back stays" "$(title "$2")" "[I saw $4 and $5, yes]"
    picture "$3-end"
    keys " "
    check_steady "$1"
}
# As somebody signs in: a text field, Tab, the password, Tab, a text field,
# back into the password and the window closed from there. Nobody chooses
# TapCorrect again: the system takes it away for the password only.
password_checks() {
    sleep 12
    script -e "tell application \"System Events\" to set frontmost of process \"$2\" to true"
    use_tapcorrect
    keys "I saw $4 "
    check "$1: corrected in the field before the password" "$(title "$2")" "[I saw $5 ]"
    codes 48
    sleep 1
    keys "I saw teh "
    echo "who protects the keyboard: $(ioreg -l -w 0 | grep -o '"kCGSSessionSecureInputPID"=[0-9]*' | head -1), $2 is $(pgrep -x "$2" | head -1)"
    echo "the input source in the password: $("$out/select_source")"
    check "$1: the password field is the one typed in" "$(script -e "tell application \"System Events\" to get name of window 1 of process \"$2\"" |
        grep -c '\] password')" "1"
    check "$1: a password stays as typed" "$(title "$2")" "[I saw teh ]"
    picture "$3-password"
    codes 48
    sleep 1
    echo "the input source after it: $("$out/select_source")"
    keys "I saw $4 "
    check "$1: corrected in the field after the password" "$(title "$2")" "[I saw $5 ]"
    script -e 'tell application "System Events" to key code 48 using shift down'
    sleep 1
    keys "secret"
    script -e 'tell application "System Events" to keystroke "w" using command down'
    sleep 2
    : > "$out/typed.txt"
    open -a TextEdit "$out/typed.txt"
    sleep 5
    echo "the input source in the next app: $("$out/select_source")"
    keys "I saw teh "
    check "$1: corrected in the app after the password" "$(textedit)" "I saw the "
    pkill -x TextEdit || true
    sleep 1
}

for page in "" "?password"; do
    checks=browser_checks
    [ -n "$page" ] && checks=password_checks
    echo "== Google Chrome $page"
    # Started directly: "open" waits as long as the browser asks for the
    # keychain, which a fresh profile doesn't need here.
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" --user-data-dir="$(mktemp -d)" --no-first-run \
        --no-default-browser-check --use-mock-keychain --disable-search-engine-choice-screen "file://$here/field.html$page" \
        > "$out/chrome.log" 2>&1 &
    $checks "Google Chrome" "Google Chrome" chrome teh the
    pkill -x "Google Chrome" || true
    sleep 2

    echo "== Firefox $page"
    profile="$(mktemp -d)"
    cat > "$profile/user.js" <<'U'
user_pref("browser.aboutwelcome.enabled", false);
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("browser.startup.homepage_override.mstone", "ignore");
user_pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);
user_pref("termsofuse.bypassNotification", true);
U
    /Applications/Firefox.app/Contents/MacOS/firefox -no-remote -profile "$profile" "file://$here/field.html$page" > "$out/firefox.log" 2>&1 &
    $checks Firefox firefox firefox becuase because
    pkill -x firefox || true
    sleep 2

    echo "== Safari $page"
    # "open" leaves out what stands after a file's question mark.
    cp "$here/field.html" "$out/field.html"
    [ -n "$page" ] && cp "$here/field.html" "$out/field-password.html"
    perl -e 'alarm 30; exec @ARGV' open -a Safari "$out/field${page/\?/-}.html"
    $checks Safari Safari safari recieve receive
    # Closed, or Safari opens the page again the next time.
    script -e 'tell application "System Events" to keystroke "w" using command down'
    sleep 1
    pkill -x Safari || true
    sleep 2
done
logs

if [ -n "$updates" ]; then
    echo "== Updates"
    place="$HOME/Library/Input Methods/TapCorrect.app"
    version() { plutil -extract CFBundleVersion raw "$1/Contents/Info.plist"; }
    running() { pgrep -f 'Input Methods/TapCorrect.app' | head -1; }
    # A new process of the input method looks after a minute.
    restart() { kill "$(running)"; sleep 2; }
    : > "$out/typed.txt"
    open -a TextEdit "$out/typed.txt"
    sleep 6
    use_tapcorrect
    clear_textedit
    keys "I saw teh "
    check "Before the update: Space corrects" "$(textedit)" "I saw the "

    bash "$here/make_test_update.sh" "$app" 2000.1.2 "$updates"
    # The signature of something else: the version is not the signed one.
    cp "$updates/update-mac.txt" "$out/update-good.txt"
    sed -i '' '1s/.*/2000.1.3/' "$updates/update-mac.txt"
    restart
    clear_textedit
    keys "I saw teh "
    check "The input method ended: the system starts it again, nothing is lost" "$(textedit)" "I saw the "
    sleep 75
    check "An update with a wrong signature is left alone" "$(version "$place") $(version /Applications/TapCorrect.app)" "2000.1.1 2000.1.1"

    cp "$out/update-good.txt" "$updates/update-mac.txt"
    restart
    clear_textedit
    keys "I saw teh "
    old="$(running)"
    started=$SECONDS
    until [ "$(running)" != "$old" ] || [ $((SECONDS - started)) -ge 240 ]; do sleep 1; done
    echo "the old input method ended after $((SECONDS - started)) s"
    check "The input method updated itself" "$(version "$place")" "2000.1.2"
    check "The app was updated with it" "$(version /Applications/TapCorrect.app)" "2000.1.2"
    clear_textedit
    keys "I saw teh "
    check "After the update: Space corrects, in the app that stayed open" "$(textedit)" "I saw the "
    check "The new input method runs" "$([ -n "$(running)" ] && [ "$(running)" != "$old" ] && echo yes)" "yes"
    picture updated
    pkill -x TextEdit || true
    logs
fi

echo "== Into the Trash"
settings_folder="$HOME/Library/Application Support/TapCorrect"
method="$HOME/Library/Input Methods/TapCorrect.app"
: > "$out/typed.txt"
open -a TextEdit "$out/typed.txt"
sleep 6
use_tapcorrect
clear_textedit
keys "I saw teh "
check "Before it is thrown away: Space corrects" "$(textedit)" "I saw the "
# The input method has looked for the app at least once by now.
sleep 35
check "With the app in its place everything stays" "$([ -d "$method" ] && [ -d "$settings_folder" ] && echo yes)" "yes"
mv /Applications/TapCorrect.app "$HOME/.Trash/TapCorrect.app"
started=$SECONDS
until [ ! -d "$method" ] || [ $((SECONDS - started)) -ge 150 ]; do sleep 1; done
echo "gone after $((SECONDS - started)) s"
sleep 2
check "The app in the Trash: the input method is gone" "$([ -d "$method" ] && echo there)" ""
check "Its settings went along" "$([ -d "$settings_folder" ] && echo there)" ""
check "It no longer runs" "$(pgrep -f 'Input Methods/TapCorrect.app' | wc -l | tr -d ' ')" "0"
check "It is off in the system's list" "$(defaults read com.apple.HIToolbox AppleEnabledInputSources | grep -c com.tapcorrect)" "0"
clear_textedit
keys "I saw teh "
check "The plain keyboard is back" "$(textedit)" "I saw teh "
picture removed
pkill -x TextEdit || true
logs

echo "$passed passed, $failed failed"
[ "$failed" -eq 0 ]
