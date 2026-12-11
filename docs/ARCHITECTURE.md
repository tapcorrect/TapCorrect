# How TapCorrect works

## The parts

| Folder | What it is |
|---|---|
| `src/tip/` | `PredictiveInputTIP.dll`, the text service: a COM in-process server that Windows loads into every GUI app. It reads the text before the caret, shows the bar, and replaces the word. |
| `src/ui/` | The bar (`CandidateWindow`): three segments, GDI, per-monitor DPI aware. |
| `src/prediction/` | The suggestion engine, a static library with no Windows UI or COM in it: word lists, autocorrect, completions, casing, contractions, language detection, learned words, text shortcuts. The unit tests and tools link it directly. |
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
   Finishing that word unchanged counts as "kept"; kept twice, it's learned.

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
point; three clearly typed words of the other language switch it. Only
typed words count, never pasted text.

**Learned words** (`learned_words.cpp`): one line per keep in a plain text
file; a `-word` line takes one back.

## Word lists

`de_DE.txt` (100,000 words) and `en_US.txt` (60,000) hold word, frequency
and casing, built by `tools/dictionaries/build_*.pl` from FrequencyWords
(subtitles), Tatoeba (casing) and, for German, german-nouns. Likely
misspellings are filtered out by comparing against their correction. Each
process keeps one compact sorted index per language (about 5 to 10 MB).
Sources and licences: `THIRD_PARTY_NOTICES.md`.

## Updates

The tray reads a signed manifest (`update.txt`: version, installer URL,
SHA-256, and an ECDSA P-256 signature over all three) every three hours, when its menu
opens, and on "Update now". A newer version is downloaded, its hash checked
and the installer run silently; the installer asks for elevation itself.
Builds without a version (developer builds) never update.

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
  `-Installer -Upgrade` tests installing over an older version.
