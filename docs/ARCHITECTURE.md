# How TapCorrect works

## The parts

| Folder | What it is |
|---|---|
| `src/loader/` | `PredictiveInputTIP.dll`, the registered DLL: a small COM in-process server that Windows loads into every GUI app. It loads the installed version of the text service and, after an update, exchanges it between two words, so open apps need no restart. |
| `src/tip/` | `PredictiveInputText-<version>.dll`, the text service itself. It reads the text before the caret, shows the bar, and replaces the word. |
| `src/ui/` | The bar (`CandidateWindow`): three segments, GDI, per-monitor DPI aware. |
| `src/prediction/` | The suggestion engine, a static library with no Windows UI or COM in it: word lists, autocorrect, completions, casing, contractions, language detection, learned words, text shortcuts. The unit tests and tools link it directly. |
| `src/typing/` | What a key does, on every system: `TypingSession` (state and decisions), `TypingHost` (what it needs from the system), `KeyHandler` (the key flow for input methods). |
| `src/linux/` | The Linux front end: `ibus-engine-tapcorrect` (an IBus input method) and `tapcorrect-settings` (GTK 4). |
| `src/mac/` | The Mac front end: an InputMethodKit input method, and in `app/` the app with the settings window and the set-up (SwiftUI). |
| `packaging/mac/` | One app for both kinds of processor, the disk image, and the check of their signature. |
| `packaging/linux/` | The Debian package and the GNOME Shell extension that draws the bar. |
| `src/tray/` | `PredictiveInputTray.exe`: the notification-area app with the settings, global shortcuts, learned words, updates. |
| `src/common/` | Code both sides share: the shared-memory state, excluded apps, the learned-words, shortcuts and diagnostics files. |
| `src/test_app/` | Small diagnostic tools (`tsf_diag`, `dbgmon`, `predictor_bench`, `symresolve`). |
| `resources/dictionaries/` | Word lists with frequencies and casing, abbreviations, contractions, shipped text shortcuts, and the word-count files. |
| `tools/dictionaries/` | The scripts that build the word lists from their sources. |
| `tests/` | `prediction_tests.exe` and its cases. |
| `scripts/` | Build, register, package, installer, and the typing tests. |

## A text service that isn't a keyboard

The DLL is registered as a TSF text input processor in the *speech*
category for every language (LANGID `0xFFFF`), not as a keyboard layout.
Windows loads it into every app next to whatever keyboard the user has,
nothing appears in the Win+Space list, and it still receives the keys as the
foreground key event sink. A keyboard-category service would have to be
picked as an input method; a global keyboard hook can't read the text or
place the caret reliably.

Registration writes to `HKLM\SOFTWARE\Microsoft\CTF\TIP` and needs an
elevated process (`scripts\register.ps1`, or the installer).

Because the DLL is loaded into every running app, it can't be overwritten
while they run. `build.ps1` and the installer rename a locked file instead;
apps keep the version they loaded until they restart. The tray compares the
PE header of the DLL each open app has loaded with the registered file and
names apps that still run an older one (`src/tray/stale_apps.cpp`).

## The tray decides whether anything happens

The text service does nothing unless the tray is running with "Enabled"
on. Settings reach every app through a named shared-memory section the tray
owns (`LanguageState`, `src/common/language_state.cpp`), not through the
registry: packaged (MSIX) apps can see a private, stale copy of
`HKCU`. For the same reason the text service never creates files under
`%LOCALAPPDATA%`: the tray creates the learned-words file, the text
service only appends to it and learns of changes from a version counter in
shared memory.

## From a key to a correction

1. **Typing.** `OnEndEdit` sees the text change, reads the text before the
   caret and asks the engine for the bar (`RefreshSuggestions`). The bar
   only opens for typed letters, not for caret moves, clicks or pasted text.
2. **Space or a mark.** `OnKeyDown` decides nothing from the last refresh.
   It requests an edit session and decides inside it, from the text as it
   is at that moment (`ApplyKeyAtCaret`), because apps report keys and text
   with a delay.
3. **Replacing.** The word is replaced one character per edit session, then
   the new text in one (`StepwiseReplace`). Chromium turns a replaced range
   into "delete N" + "insert", and some editors (Slate) delete only one
   character whatever N is. Space and marks stay the app's own keys: the
   service replaces the word, the app types the key.
4. **Undo.** Backspace right after a correction restores the typed word.
   Finishing that word unchanged counts as "kept"; kept three times, it's learned.

Safety checks on that path:

- **The app's text behind the keys.** Some apps (MarkText, remote-control
  tools under load) report their text several keys late. A replacement
  planned on that text lands at the wrong offset once the app catches up.
  The service counts the letters typed in a row (`_lettersInARow`, also for
  characters sent as text, `VK_PACKET`) and leaves the word alone when the
  word at the caret is shorter.
- **Nothing on the key path waits.** Writing a learned word or a
  diagnostics line goes to a thread-pool queue (`BackgroundWriter`), never
  the app's thread.
- **The emergency brake.** Every call from the app is timed
  (`src/tip/brake.cpp`). Three calls of 150 ms or more within a minute, or
  one of a second, and the service steps aside in that app until it
  restarts: no bar, no key taken.
- **Fields it stays out of.** Passwords, PINs, URLs, e-mail and number
  fields (by their TSF input scope), excluded apps, and digits in a word.

## On the Mac

Again only the front end differs: an input method, one process for all apps.
The app in "Applications" carries it inside and puts a copy into
`~/Library/Input Methods`, where the system starts it.

- **The caret.** Apps answer the question for its place in different ways, and
  some wrongly. Each answer is checked against the screens and a line's
  height, then the next question is asked (`input_controller.mm`).
- **The keyboard layout.** An input method takes the layout's place in the
  menu, so the one chosen last is remembered and asked for in every field
  (`mac_keyboard`).
- **Updates.** Every three hours the input method reads a small text file,
  signed like the one for Windows. A newer version is taken only with the
  right hash and Apple's signature for the same developer; it replaces app and
  input method, and the old process ends while nobody types (`mac_updater`).
- **Removing.** The input method looks for its app every half minute. Once the
  app is in the Trash, it gives the plain keyboard back, puts the settings and
  learned words into the Trash and deletes itself (`mac_removal`).

## On Linux

The engine and the typing logic are the same code; only the front end
differs. It is an IBus input method, one process for all apps, and sits next
to the keyboard layout as an input source. The package adds it at the first
login (`src/linux/desktop_setup.cpp`).

- **The bar.** On GNOME a Shell extension draws it, centered above the
  cursor, because on Wayland only the Shell knows where the cursor is. On
  other X11 desktops the engine draws its own window (`x11_bar.cpp`) with
  the sizes of the Windows bar (`src/ui/bar_geometry`). The designs, own
  colors, opacity and compact size are one table for both systems
  (`src/ui/bar_look.h`).
- **Text that arrives late.** Apps report the text around the cursor after
  the key, on Wayland sometimes a key late. `PendingText` knows which keys
  are still missing from the last report. A key that decides something
  (Space, a mark, Backspace after a correction) waits for the report, 150 ms
  at most. If the text still doesn't end in the letters typed, the word is
  left alone.
- **Overwrite mode.** There the inserted correction would take characters
  after the cursor along, so inside a line nothing is corrected.
- **Settings** are a text file under `~/.config/tapcorrect/`, learned words
  one under `~/.local/share/tapcorrect/`.

## The suggestion engine

`SuggestionEngine::Suggest` (`src/prediction/suggestion_engine.cpp`) makes
every decision about a typed word, in this order of priority:

1. contractions (`dont` -> `don't`, `gehts` -> `geht's`) and the spoken 's;
2. casing: German nouns, names, a Shift or Caps Lock slip (`HAus`,
   `vLT`), sentence starts;
3. a correction or a completion, weighed on one score.

**Autocorrect** (`autocorrect.cpp`) is a weighted Damerau-Levenshtein
distance with costs for neighbouring keys on the real layout (QWERTY or
QWERTZ), swapped letters, doubled letters, a single missing letter, and
higher costs for slips in the first letter. Candidates come from buckets by
first letter (or first two) and length, with a cheap letter-mask bound
before the banded distance table. Ranking adds a small term for the
word's frequency and a cost for each edit beyond the first.

**Real words aren't typos.** A word the list lacks may still be a real word
(a name, a compound, an inflected form, an English word in German text).
`WordCounts` (`*_counts.bin`, hashed counts from Wikipedia) compares the
typed word with the would-be correction; German compounds and regular
forms are recognized by rule; English stems with German endings
(`switchen`, `gemerged`) are left alone.

**Completions** come from the word list by prefix and frequency. A short
start completes only to a common word; of two about equally common
completions the shorter one comes first.

**Language** (`language_detector.cpp`): the tray's language is the starting
point; three clearly typed words of another language switch it, among the
languages the user ticked (registry `Languages`, published in shared
memory). A word is clear for a language only against every other one
taking part. Only typed words count, never pasted text. The alphabet decides
first: a Cyrillic word only goes to a language written in Cyrillic, and a
letter only Russian or only Ukrainian has settles which of the two.

**Learned words** (`learned_words.cpp`): one line per keep in a plain text
file; a `-word` line takes one back.

## Word lists

`de_DE.txt` (100,000 words), `en_US.txt` (60,000) and one list per further
language (75,000 to 150,000) hold word, frequency and casing, built by `tools/dictionaries/build_*.pl`
from FrequencyWords (subtitles), Tatoeba (casing) and, for German,
german-nouns; for Spanish, Tatoeba and Spanish Wikipedia also decide the
accents (a plain form Tatoeba hardly uses next to its accented twin, or an
accent on the wrong vowel, is left out). In autocorrect an accent typed or
left out is the cheapest change (`kAccentCost`). Likely
misspellings are filtered out by comparing against their correction. Each
process keeps one compact sorted index per language (about 5 to 10 MB).
Sources and licences: `THIRD_PARTY_NOTICES.md`.

## Updates

The tray reads a signed manifest (`update.txt`: version, installer URL,
SHA-256, and an ECDSA P-256 signature over all three) every three hours, when its menu
opens, and on "Update now". For a newer version it starts the scheduled task
"TapCorrect Update" (`src/tray/update_task.cpp`), which the installer
registers: it runs the installed tray as the system account with
`--install-update`, and users may start it but not change it. The task reads
the manifest again, checks the signature, the channel and that the version is
newer, downloads the installer into `updates\` in the install folder (only
administrators can write there), keeps it locked, checks the hash right before
the start and runs it with `/VERYSILENT /SYSTEMUPDATE=1`. No prompt, no
notification; apps stay open. Each user's tray notices the newer version in
the registry and restarts itself on it. Builds without a version (developer
builds) never update.

## Diagnostics build

With the CMake option `PI_DIAGNOSTICS` the tray gets a "Diagnostics" menu
that, when switched on, records one line per correction, undo, Esc and
learned word to a local file (`%LOCALAPPDATA%\PredictiveInput\
diagnostics.log`): single plain words only, never anything from a password
field, never sent anywhere. `scripts\diagnostics_report.ps1` sums it up.
The normal build has none of this code.

## Tests

- `prediction_tests.exe`: unit tests of the engine and the shared code,
  plus `tests/suggestion_cases.txt` ("type this, press Space, get that").
  `--suggest de/qwertz "1 wrden"` shows what the bar would offer and why.
- `scripts\measure_rules.ps1`: typos of each kind at each position fixed,
  correct words wrongly changed, completions, time per word.
- `scripts\e2e_sandbox.ps1`: starts Windows Sandbox, registers the build
  there and types real keystrokes into Edge (textarea, ProseMirror, Slate, Lexical,
  Quill, password field), checking the text after each case.
  `-Installer -Upgrade` tests installing over an older version; the suite
  `look` works the color picker and checks every settings page under a
  Windows contrast theme.
