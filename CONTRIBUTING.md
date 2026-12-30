# Contributing

## Reporting a wrong correction

The most useful report says:

- the language ([all of them](docs/LANGUAGES.md)),
- exactly what you typed (`wrden` + Space),
- what you got (`Erden`) and what you wanted (`werden`),
- the app, if the problem is about the bar or the text (not the word),
- the version (Settings, "Updates").

Use a made-up example, never real private text. For most languages there is
no native speaker among us yet, so such reports help the most there.

## Before you write code

Small fixes: just open a pull request. For anything bigger, above all a
change to how something looks or behaves, please open an issue first and
wait for an answer. The current look and behaviour are chosen on purpose, and
it would be a pity if you put work into something that can't be merged. A new
option next to the current behaviour has better chances than a change for
everybody.

## Code

1. Build with `.\scripts\build.ps1`; the unit tests run after every build.
2. A change to what gets suggested goes into `src/prediction/` and gets a
   line in `tests/suggestion_cases.txt`. Run `.\scripts\measure_rules.ps1`
   before and after a change to costs, thresholds or ranking.
3. A change to the text service (`src/tip/`) needs the typing tests:
   `.\scripts\e2e_sandbox.ps1`.
4. `.ps1` files stay plain ASCII; string and character literals in C++ too
   (write other characters as code points, e.g. `0x00A0`).
5. If your change makes a sentence in the README or in `docs/` wrong, correct
   it in the same pull request.

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains how it works. Coding
assistants find the short version in [AGENTS.md](AGENTS.md); you are
responsible for what you submit, however you wrote it.

## Contributor licence agreement

TapCorrect is open source under the GPL-3.0. So that the project can also
offer it under other licences later, it needs your permission. By opening a
pull request you agree that:

1. You wrote the contribution, or have the right to submit it.
2. You give the project's owner a perpetual, worldwide, non-exclusive,
   royalty-free, irrevocable licence to use, copy, change, publish and
   sublicense your contribution, also under licences other than the
   GPL-3.0, including commercial ones.
3. You keep the copyright in your contribution.
4. The contribution is offered as it is, without warranty.

Please write "I agree to the contributor licence agreement in
CONTRIBUTING.md" in your first pull request.
