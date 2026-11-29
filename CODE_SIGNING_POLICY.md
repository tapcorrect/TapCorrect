# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io),
certificate by [SignPath Foundation](https://signpath.org).

## What is signed

Only files built from this repository by its
[Build workflow](.github/workflows/build.yml) on GitHub-hosted runners:
the text service (`PredictiveInputTIP.dll`), the tray app
(`PredictiveInputTray.exe`) and the installer (`TapCorrect-Setup-*.exe`).
Nothing built elsewhere and no third-party program is signed.

## Team

| Role | Who |
|---|---|
| Committers and reviewers | [Arthur Engelmann](https://github.com/ArthurEngelmann) |
| Approvers (every signing request) | [Arthur Engelmann](https://github.com/ArthurEngelmann) |

Changes from anyone else are reviewed by a committer before they are
merged. Every account involved uses multi-factor authentication.

## Privacy

TapCorrect does not send anything you type anywhere. The only connection
it makes is the update check: it downloads a small signed text file with
the newest version number from tapcorrect.com (served from GitHub), and the
installer when you choose to update. It can be turned off in the tray menu
("Check for updates"). Details: [README.md](README.md#privacy) and
https://tapcorrect.com/datenschutz.

## What the installer changes

The installer puts the program under Program Files, registers the text
service with Windows and starts the tray app with Windows. The uninstaller
(Windows Settings, Apps) removes all of it.

## Reporting a problem

Security problems: see [SECURITY.md](SECURITY.md). A signed file that
seems wrong can also be reported to SignPath at support@signpath.io.
