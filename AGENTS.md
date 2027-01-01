# For coding assistants

TapCorrect is a system-wide autocorrect for Windows (a TSF text service),
the Mac (an InputMethodKit input method) and Linux (an IBus input method), in C++. People find the details in
[README.md](README.md), [CONTRIBUTING.md](CONTRIBUTING.md) and
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md); this is the short version.

Only want to install it for someone?
[tapcorrect.com/llms.txt](https://tapcorrect.com/llms.txt) has the commands.

## Where things are

- `src/prediction/`: what gets suggested, for every system. No Windows, TSF
  or UI code in here. `languages.h` is the only list of languages; what one
  language does differently sits in `languages/`, never as a check for a
  language in the engine.
- `src/typing/`: what a key does, shared by all three systems.
- `src/tip/`: the Windows text service; `src/loader/`: the small registered DLL that
  loads it and exchanges it after an update. `src/linux/`: the Linux text service.
- `src/mac/`: the Mac input method; `src/mac/app/`: its settings window (SwiftUI).
- `src/ui/`: the bar. `src/tray/`: the Windows tray app and its settings.
- `resources/dictionaries/`: the word lists, built by `tools/dictionaries/`.
- `tests/`: unit tests, `suggestion_cases.txt` ("type this, press Space, get
  that") and the typing tests for Linux and the Mac.

## Build and test

```powershell
.\scripts\build.ps1 -Config Release   # Windows: build and unit tests
.\scripts\e2e_sandbox.ps1             # typing tests in Windows Sandbox
```

```bash
cmake -S . -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux && build-linux/bin/prediction_tests
```

```bash
bash packaging/mac/build_app.sh 1 build && build/arm64/bin/prediction_tests   # Mac
```

To see what the bar offers for a word, and why:
`prediction_tests --suggest de/qwertz "1 wrden"`.

The typing tests press real keys. Run them in the sandbox or on a virtual
screen, never on the desktop someone is working on. Don't register a build
from the build folder on someone's PC; use the installer or the sandbox.

## Rules

- Every fix gets a test in the same change: a wrong word gets a line in
  `tests/suggestion_cases.txt`. Fix the kind of mistake, not the one word.
- After a change to costs, thresholds or ranking, compare
  `scripts\measure_rules.ps1` before and after: a correct word that gets
  changed is worse than a typo that stays.
- The text service runs inside every app. Nothing on the key path may wait
  (no file, network or lock), and nothing may crash the app.
- Typed text never leaves the PC: no telemetry, no new network requests, and
  no typed text in logs, test cases or issues.
- Language numbers and registry or shared-memory values are only ever added,
  never renumbered.
- `.ps1` files and C++ string literals are plain ASCII.
- When a change makes a sentence in the README or in `docs/` wrong, correct
  it in the same change.

## Pull requests

- Changes to how something looks or behaves need an issue and an answer
  first.
- One topic per pull request, with what was tested and what wasn't.
- The contributor licence agreement in CONTRIBUTING.md is for the person to
  read and agree to. Don't agree to it in their name.
- Security problems go to hello@tapcorrect.com, never into an issue
  ([SECURITY.md](SECURITY.md)).
