# Contributing

## Reporting a wrong correction

The most useful report says:

- the language (English or German),
- exactly what you typed (`wrden` + Space),
- what you got (`Erden`) and what you wanted (`werden`),
- the app, if the problem is about the bar or the text (not the word).

## Code

1. Build with `.\scripts\build.ps1`; the unit tests run after every build.
2. A change to what gets suggested goes into `src/prediction/` and gets a
   line in `tests/suggestion_cases.txt`. Run `.\scripts\measure_rules.ps1`
   before and after a change to costs, thresholds or ranking.
3. A change to the text service (`src/tip/`) needs the typing tests:
   `.\scripts\e2e_sandbox.ps1`.
4. `.ps1` files stay plain ASCII; string and character literals in C++ too
   (write other characters as code points, e.g. `0x00A0`).

## Contributor licence agreement

TapCorrect is offered free for noncommercial use and under a paid licence
for commercial use. For the project to offer your contribution under both,
it needs your permission. By opening a pull request you agree that:

1. You wrote the contribution, or have the right to submit it.
2. You give the project's owner a perpetual, worldwide, non-exclusive,
   royalty-free, irrevocable licence to use, copy, change, publish and
   sublicense your contribution, also under licences other than the
   PolyForm Noncommercial License, including commercial ones.
3. You keep the copyright in your contribution.
4. The contribution is offered as it is, without warranty.

Please write "I agree to the contributor licence agreement in
CONTRIBUTING.md" in your first pull request.
