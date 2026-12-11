# TapCorrect

**You know it from your phone. Now on your PC.**

A typo, Space, fixed. Nothing to get used to: no add-in, no extra window,
right in the text field of every Windows app. You just type more relaxed.

TapCorrect fixes typos as you type, the way a phone keyboard does: type
`teh` and press Space, and it becomes `the`; press Backspace right after,
and you get your word back. A small bar above the cursor shows the word as
typed, the correction or completion, and a second suggestion. It works in
English and German, in browsers, Word, Notepad, chat apps and web editors.

**[Download](https://tapcorrect.com/download)** · [Website](https://tapcorrect.com) · **[☕ Buy me a coffee](https://tapcorrect.com/en/#coffee)**

![TapCorrect fixing typos as they are typed](docs/demo-en.gif)

- **Corrects while you type:** slips, swapped and missing letters, noun
  capitals in German, sentence starts, contractions (`dont` -> `don't`,
  `gehts` -> `geht's`).
- **Learns your words:** a word you keep three times after undoing its
  correction is learned. The settings window lists them; check the ones to
  forget.
- **Writes out shortcuts (optional, off by default):** `brgds` becomes
  `Best regards`, `mfg` `Mit freundlichen Grüßen`; add your own in the
  settings window. Backspace right after brings the shortcut back.
- **Detects the language:** the tray sets English or German; three clearly
  typed words of the other language switch it for that text.
- **Stays out of the way:** never in password, URL, e-mail or number
  fields; an app can be excluded with one click in the tray menu; Ctrl+Shift+Q turns it
  off, Ctrl+Shift+W switches the language.
- **Native and fast:** a Windows text service (TSF) written in C++, under a
  millisecond per word. No account, no cloud.

## Privacy

Nothing you type leaves your PC. There is no telemetry and no account. The
only network request is the tray's update check: it reads one small,
signed text file with the newest version number. Learned words are stored
in `%LOCALAPPDATA%\PredictiveInput\learned_words.txt`, a plain text file you
can read and delete.

## Install

Download the installer from [tapcorrect.com/download](https://tapcorrect.com/download)
(it comes from the
[releases repository](https://github.com/tapcorrect/PredictiveInput-Releases))
and run it. The installer isn't code-signed yet, so Windows SmartScreen asks once
("More info" -> "Run anyway"); with Smart App Control turned on, Windows
blocks unsigned programs entirely.

After installing, TapCorrect runs in the notification area. Its menu has
on/off, the language and a one-click switch for the app you were just in;
"Settings..." opens a window with the rest: start with Windows, the bar,
language detection, the highlight colour, excluded apps, learned words and
updates. Menu and window are in German on a German Windows, otherwise in
English.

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

Tests:

- `build.ps1` runs `prediction_tests.exe`, the unit tests of the suggestion
  engine. `tests\suggestion_cases.txt` holds one "type this, press Space,
  get that" case per line.
- `scripts\e2e_sandbox.ps1` runs the typing tests in Windows Sandbox: real
  keystrokes into Edge with a textarea and the common web editors
  (ProseMirror, Slate, Lexical, Quill), so your own keyboard and mouse stay
  free.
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

---

## Deutsch

**Kennst du vom Handy. Jetzt am PC.** Vertippt, Leertaste, passt. Kein
Umgewöhnen, kein Add-in, kein extra Fenster: Du schreibst einfach
entspannter, in jeder Windows-App.

TapCorrect korrigiert Tippfehler in jeder Windows-App so, wie es eine
Handy-Tastatur tut: `haus` und Leertaste wird `Haus`, `nciht` wird `nicht`,
Backspace direkt danach holt dein Wort zurück. Eine kleine Leiste über dem
Cursor zeigt das getippte Wort, die Korrektur und einen zweiten Vorschlag.
Deutsch und Englisch, mit Großschreibung von Nomen und automatischer
Spracherkennung. Auf Wunsch schreibt es auch Kürzel aus: `mfg` wird
`Mit freundlichen Grüßen`, eigene Kürzel trägst du in den Einstellungen ein.

![TapCorrect korrigiert beim Tippen](docs/demo-de.gif)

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
