# Security policy

TapCorrect's text service runs inside every app you type in and sees every
key. A security problem in it matters more than in most tools, so please
report one privately first.

## Supported versions

Only the newest release gets security fixes. On Windows and the Mac, TapCorrect checks for updates on
its own and installs a new version in the background; the version you have
is shown in the settings under "Updates".

## Reporting a vulnerability

Please don't open a public issue. Write to **hello@tapcorrect.com** with
"Security" in the subject, in English or German, and include:

- the TapCorrect version (Settings, "Updates") and the version of Windows, macOS or Linux,
- what an attacker can do, and what they need for it (another program on
  the PC, another user account, a crafted file, a network position),
- the steps to reproduce it.

Never send real typed text, passwords or other private data. A made-up
example is enough.

## What happens next

- You get an answer within three days.
- The problem is checked, and you hear whether it is accepted.
- A fix is released as an update. Its release notes say what was fixed and
  name you, if you want that.
- Please keep the details private until the fix is out, or for 90 days at
  most if no fix is released by then.

## What counts

Most important:

- anything that lets typed text leave the PC, reach another user or
  program, or end up in a file where it doesn't belong;
- getting the updater to install anything other than a signed TapCorrect
  release;
- using the installer, the text service or the link between tray and text
  service to gain rights or control TapCorrect from another program or
  user account;
- a crash or hang in other apps that someone else can trigger.

Not security problems:

- the Windows SmartScreen or Smart App Control warning: the
  Windows releases aren't code-signed yet;
- wrong corrections or suggestions: see [CONTRIBUTING.md](CONTRIBUTING.md);
- versions built or changed by someone else.
