# Code signing with SignPath

Releases are built by the [Build workflow](../.github/workflows/build.yml) on
GitHub-hosted runners, straight from this repository, and signed by
[SignPath](https://signpath.io) in two steps:

1. `PredictiveInputTIP.dll` and `PredictiveInputTray.exe`
   ([binaries.xml](artifact-configurations/binaries.xml)),
2. the installer built from those signed files
   ([installer.xml](artifact-configurations/installer.xml)).

Each signing request is approved by hand. Signing runs only for a manual
run of the workflow ("Run workflow"); pushes and pull requests build and
test without signing.

The workflow reads these repository settings (Settings, Secrets and
variables, Actions):

| Kind | Name | Value |
|---|---|---|
| Secret | `SIGNPATH_API_TOKEN` | API token of a SignPath user with the submitter role |
| Variable | `SIGNPATH_ORGANIZATION_ID` | the SignPath organization ID |
| Variable | `SIGNPATH_PROJECT_SLUG` | the project slug, e.g. `TapCorrect` |
| Variable | `SIGNPATH_SIGNING_POLICY_SLUG` | e.g. `release-signing` |

In SignPath, the project gets the two artifact configurations above with
the slugs `binaries` and `installer`, and "GitHub.com" as its trusted build
system.

See [CODE_SIGNING_POLICY.md](../CODE_SIGNING_POLICY.md) for the policy.
