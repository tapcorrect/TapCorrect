<p>
  <a href="https://tapcorrect.com/en/#coffee"><img src="docs/coffee-button.png" alt="Buy me a coffee" height="42" align="middle"></a>
  &nbsp; Free and open source. A ⭐ helps too.
</p>

# TapCorrect

**You know it from your phone. Now on your PC.**

A typo, Space, fixed. Nothing to get used to: no add-in, no extra window,
right in the text field of every Windows app, and on the Mac and Ubuntu
too. You just type more relaxed.

TapCorrect fixes typos as you type, the way a phone keyboard does: type
`teh` and press Space, and it becomes `the`; press Backspace right after,
and you get your word back. A small bar above the cursor shows the word as
typed, the correction or completion, and a second suggestion. It works in
English, German and 18 more languages, in browsers, Word, Notepad, chat apps
and web editors.

**[Download](https://tapcorrect.com/download)** · [Website](https://tapcorrect.com)

![TapCorrect fixing typos as they are typed](docs/demo-en.gif)

- **Corrects while you type:** slips, swapped and missing letters, noun
  capitals in German, sentence starts (can be turned off), contractions (`dont` -> `don't`,
  `gehts` -> `geht's`).
- **Learns your words:** a word you keep three times after undoing its
  correction is learned. The settings window lists them; check the ones to
  forget.
- **Writes out shortcuts (optional, off by default):** `brgds` becomes
  `Best regards`, `mfg` `Mit freundlichen Grüßen`; add your own in the
  settings window. Backspace right after brings the shortcut back.
- **Detects the language:** tick the languages you write in (English,
  German, Arabic, Czech, Danish, Dutch, French, Greek, Hebrew, Indonesian,
  Italian, Norwegian, Polish, Portuguese, Romanian, Russian, Spanish,
  Swedish, Turkish, Ukrainian); the tray sets one, and three clearly
  typed words of another switch it for that text. English can be American,
  British or both.
  For Arabic and Hebrew the bar is mirrored.
  Hinglish (Hindi in Latin letters) is left as you type it when ticked, by
  default in India.
  [Which languages are tested](docs/LANGUAGES.md), and which aren't supported.
- **[What's new](https://tapcorrect.com/en/whats-new):** every update in a few plain words.
- **Stays out of the way:** never in password, URL, e-mail or number
  fields; an app can be excluded with one click in the tray menu; Ctrl+Shift+Q turns it
  off, Ctrl+Shift+W switches the language.
- **Native and fast:** written in C++, a text service (TSF) on Windows and an
  input method on the Mac and on Linux (IBus), a few milliseconds per word at most. No account, no cloud.

## Privacy

Nothing you type leaves your PC. There is no telemetry and no account. The
only network requests, on Windows and the Mac, are the update check, which reads one small
signed text file with the newest version number, and for a newer version its
download. Updates install in the background, without
a prompt or notification. On Linux TapCorrect itself makes no network requests;
the system's package manager looks for new versions in the apt source the
package adds. Learned words are stored
in `%LOCALAPPDATA%\PredictiveInput\learned_words.txt`, a plain text file you
can read and delete (on the Mac
`~/Library/Application Support/TapCorrect/learned_words.txt`, on Linux
`~/.local/share/tapcorrect/learned_words.txt`).

## Install on Windows

Download the installer from [tapcorrect.com/download](https://tapcorrect.com/download)
(it comes from the
[releases repository](https://github.com/tapcorrect/PredictiveInput-Releases))
and run it. The installer isn't code-signed yet, so Windows SmartScreen asks once
("More info" -> "Run anyway"); with Smart App Control turned on, Windows
blocks unsigned programs entirely.

After installing, TapCorrect runs in the notification area. Its menu has
on/off, the language and a one-click switch for the app you were just in;
"Settings..." opens a window with the rest: start with Windows, the bar,
language detection, the look of the bar (ten designs or your own colours, the
opacity of the background and of the words, compact, space around the
highlighted word), excluded apps, learned words and updates. A new user first sees a short
setup: languages, then the look. Menu and window are in German on a German Windows, otherwise in
English.

### From the command line

With winget, the package manager that comes with Windows:

```powershell
winget install TapCorrect.TapCorrect
```

It may install a slightly older version, which then updates itself.

Without winget, this downloads the newest installer, compares its checksum and installs it without
questions (Windows asks for administrator rights once), in PowerShell:

```powershell
$m = (Invoke-RestMethod https://tapcorrect.com/update.txt) -split "\r?\n"
$f = "$env:TEMP\TapCorrect-Setup.exe"
Invoke-WebRequest $m[1] -OutFile $f -UseBasicParsing
if ((Get-FileHash $f -Algorithm SHA256).Hash -ne $m[2]) { throw "Checksum differs, not installing." }
(Start-Process $f -ArgumentList "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART" -Verb RunAs -PassThru).WaitForExit()
```

More for scripts and assistants (checking, removing, Mac, Linux):
[tapcorrect.com/llms.txt](https://tapcorrect.com/llms.txt).

## Install on the Mac

For macOS 13.3 and newer, on Apple chips and Intel. Signed and notarized by
Apple. Tested on macOS 26, in TextEdit, Chrome, Firefox and Safari.

1. Download the disk image from [tapcorrect.com/download](https://tapcorrect.com/download#mac),
   open it and drag TapCorrect to "Applications".
2. Start it there. macOS asks once whether TapCorrect may be allowed, and warns
   that its developer could read what you type: it says so for every input
   method that isn't Apple's. Nothing you type leaves your Mac.
3. Pick your languages and the look, and start typing.

On, off and the settings are in the input menu at the top right. The keys are
the same as on Windows. Updates install by themselves. To remove it, drag
TapCorrect from "Applications" to the Trash: after about a minute the plain
keyboard is back, and the settings and learned words are in the Trash too.

## Install on Linux (Ubuntu)

Tested on Ubuntu 24.04 with its standard desktop (GNOME, Wayland and X11), 64-bit PC.
Other desktops and distributions may work, but aren't tested yet.

1. Download the `.deb` from [tapcorrect.com/download](https://tapcorrect.com/download#linux).
2. Install it from the folder it is in:

   ```bash
   sudo apt install ./tapcorrect_*_amd64.deb
   ```

3. Log out and in once. TapCorrect is then on, next to your keyboard layout.

On, off, language and settings are in the input menu at the top right
("TC"). The keys are the same as on Windows: Space, Backspace, Esc and Ctrl
tapped. To remove it: `sudo apt remove tapcorrect`.

New versions install by themselves through Ubuntu's automatic updates, from a
signed apt source, and apply from the next login. (Versions up to
2026.12.27.2023 don't have it yet: install a newer `.deb` once by hand.) To
stop them, add the line `Enabled: no` to
`/etc/apt/sources.list.d/tapcorrect.sources`.

## Licence

TapCorrect is **free and open source** under the
[GNU General Public License v3.0](LICENSE).

- **Free for everyone**, at home and at work.
- You may read, build, change and share the code. A changed version you
  pass on stays under the GPL-3.0, with its source code.

The word lists in `resources/dictionaries/` are under CC BY-SA 4.0; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

"TapCorrect" and its icon are the project's own; a changed version must not
use them.

Copyright (C) 2026 Arthur Engelmann (https://tapcorrect.com)

## Building from source

Requirements: Windows 10 or 11 (x64), Visual Studio 2022 or newer with
"Desktop development with C++" (the bundled CMake and Ninja are used).

```powershell
.\scripts\build.ps1 -Config Release   # build + unit tests
.\scripts\installer.ps1               # an installer in dist\ (needs Inno Setup 6)
```

Install your build with that installer: it puts the files under Program
Files, where only administrators can change them. The text service is
loaded into every app, elevated ones included, so registering it straight
from the build folder (`scripts\register.ps1`) lets any program that can
write there run code in those apps. Do that only on a test machine or in
Windows Sandbox (`scripts\e2e_sandbox.ps1` does).

On Linux (Ubuntu 24.04):

```bash
sudo apt install build-essential cmake ninja-build pkg-config dpkg-dev \
  libibus-1.0-dev libxkbcommon-dev libgtk-4-dev libadwaita-1-dev \
  libx11-dev libxext-dev libxrandr-dev libcairo2-dev libpango1.0-dev
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux
build-linux/bin/prediction_tests
bash packaging/linux/build_deb.sh build-linux dist
```

On a Mac (Xcode with Swift, CMake and Ninja):

```bash
bash packaging/mac/build_app.sh 1 build   # one app for both kinds of processor
build/arm64/bin/prediction_tests
```

Tests:

- `build.ps1` runs `prediction_tests.exe`, the unit tests of the suggestion
  engine. `tests\suggestion_cases.txt` holds one "type this, press Space,
  get that" case per line.
- `scripts\e2e_sandbox.ps1` runs the typing tests in Windows Sandbox: real
  keystrokes into Edge with a textarea and the common web editors
  (ProseMirror, Slate, Lexical, Quill), so your own keyboard and mouse stay
  free.
- `tests/linux_e2e/run.sh` types into a GTK field through IBus on a virtual
  screen; `installed.sh` checks the package in a headless GNOME Shell;
  `updates.sh` lets an older package update itself. The
  head of each script says what it needs.
- `tests/mac_e2e/run.sh` types into TextEdit and the browsers. It installs the
  build and changes the input source: only for a throwaway Mac.
- `scripts\measure_rules.ps1` measures how many typos of each kind get fixed
  and how many correct words get changed by mistake.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how it works.

## Support

TapCorrect is open source and free for everyone: no ads, no data
collection, and no company behind it; I pay the costs myself. For Windows
to trust TapCorrect and stop warning about the installer, it needs a
code-signing certificate that costs money every year. If TapCorrect saves
you some typing, you can
**[buy me a coffee ☕](https://tapcorrect.com/en/#coffee)**
(any amount you like). It goes towards that certificate and
towards new features.

## Contributing

Bug reports with the word you typed and what you got are the most useful
thing. Code contributions need a short contributor agreement; see
[CONTRIBUTING.md](CONTRIBUTING.md). Security problems go privately to
hello@tapcorrect.com, not into an issue; see [SECURITY.md](SECURITY.md).
Please keep to the [code of conduct](CODE_OF_CONDUCT.md).

### Thanks

- [@SickleSako](https://github.com/SickleSako) for the ideas behind the
  bar's designs, opacity and compact size
- [@DavidOfMA](https://github.com/DavidOfMA) for finding two bugs in Firefox

---

## Deutsch

**Kennst du vom Handy. Jetzt am PC.** Vertippt, Leertaste, passt. Kein
Umgewöhnen, kein Add-in, kein extra Fenster: Du schreibst einfach
entspannter, in jeder Windows-App und auch auf dem Mac und unter Ubuntu.

TapCorrect korrigiert Tippfehler in jeder Windows-App so, wie es eine
Handy-Tastatur tut: `haus` und Leertaste wird `Haus`, `nciht` wird `nicht`,
Backspace direkt danach holt dein Wort zurück. Eine kleine Leiste über dem
Cursor zeigt das getippte Wort, die Korrektur und einen zweiten Vorschlag.
Deutsch und Englisch, auf Wunsch auch 18 weitere Sprachen
([welche getestet sind](docs/LANGUAGES.md)), mit Großschreibung von Nomen
im Deutschen und automatischer Spracherkennung. Auf Wunsch schreibt es auch Kürzel aus: `mfg` wird
`Mit freundlichen Grüßen`, eigene Kürzel trägst du in den Einstellungen ein.

![TapCorrect korrigiert beim Tippen](docs/demo-de.gif)

**[Was ist neu?](https://tapcorrect.com/neu)** Jedes Update kurz in normaler Sprache.

**Mac:** ab macOS 13.3, für Apple-Chips und Intel, von Apple geprüft und mit
macOS 26 getestet. Von [tapcorrect.com/download](https://tapcorrect.com/download#mac)
laden, TapCorrect auf „Programme“ ziehen und dort starten. macOS fragt einmal, ob
TapCorrect erlaubt ist. Updates kommen von selbst. Zum Entfernen in den Papierkorb ziehen.

**Linux:** getestet mit Ubuntu 24.04 (64 Bit, normaler Desktop). Paket von
[tapcorrect.com/download](https://tapcorrect.com/download#linux) laden, mit
`sudo apt install ./tapcorrect_*_amd64.deb` installieren, einmal ab- und
wieder anmelden. Updates kommen
danach von selbst, über die automatischen Updates von Ubuntu.

Nichts, was du tippst, verlässt deinen PC. Kein Konto, keine Telemetrie.

**Lizenz:** Kostenlos und Open Source unter der
[GPL-3.0](LICENSE), privat und beruflich. Wer eine veränderte Fassung
weitergibt, gibt sie ebenfalls unter der GPL-3.0 und mit Quellcode weiter.

**Unterstützen:** TapCorrect ist Open Source und für alle kostenlos,
ohne Firma dahinter; die Kosten trage ich selbst. Damit Windows nicht mehr
warnt, braucht es ein Zertifikat, das jedes Jahr Geld kostet. Wenn dir
TapCorrect Tipparbeit spart,
[spendier mir einen Kaffee ☕](https://tapcorrect.com/#kaffee)
(so viel du magst). Das hilft beim Zertifikat, damit
Windows nicht mehr warnt, und bei neuen Funktionen.
