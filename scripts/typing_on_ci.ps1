<#
.SYNOPSIS
    Runs typing test suites on a throwaway Windows of a build service
    (.github/workflows/typing-tests.yml), without Windows Sandbox.

.DESCRIPTION
    The machine itself is the throwaway Windows here: sandbox_inside.ps1
    registers the build, starts the tray and types into real apps, as in the
    sandbox. It changes system settings and installs the text service, so
    this refuses to start anywhere else.

    The repository has to be built (build-release\, or with -Installer an
    installer in dist\). Logs and pictures: C:\results.
#>
param([string[]]$Suites = @("edge:en:textarea"), [switch]$Installer)
$ErrorActionPreference = "Stop"
if ($env:GITHUB_ACTIONS -ne "true" -or $env:RUNNER_ENVIRONMENT -ne "github-hosted") {
    throw "Only for a throwaway machine of the build service. Here, use e2e_sandbox.ps1."
}
& (Join-Path $PSScriptRoot "no_mouse.ps1")
$repo = Split-Path -Parent $PSScriptRoot
$Suites = @($Suites | ForEach-Object { $_ -split "[, ]+" } | Where-Object { $_ })

# The places sandbox_inside.ps1 knows.
if (-not (Test-Path "C:\pi")) { New-Item -ItemType Junction -Path "C:\pi" -Target $repo | Out-Null }
New-Item -ItemType Directory -Force -Path "C:\results" | Out-Null
if ($Suites | Where-Object { $_ -like "firefox:*" }) {
    New-Item -ItemType Directory -Force -Path (Join-Path $repo "build") | Out-Null
    Copy-Item "$env:ProgramFiles\Mozilla Firefox" (Join-Path $repo "build\firefox") -Recurse -Force
}

$arguments = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "C:\pi\scripts\sandbox_inside.ps1",
    "-Suites", ($Suites -join ","), "-NoShutdown")
if ($Installer) {
    $setup = Get-ChildItem (Join-Path $repo "dist") -Filter "TapCorrect-Setup-*.exe" | Select-Object -First 1
    if (-not $setup) { throw "No installer in dist\." }
    $arguments += "-Setup", "C:\pi\dist\$($setup.Name)"
}
& powershell.exe @arguments | Out-Host

$failures = 0
$reports = @($Suites)
if ($Installer) { $reports += "installer" }
foreach ($suite in $reports) {
    $log = Join-Path "C:\results" ($suite.Replace(":", "_") + ".log")
    if (-not (Test-Path $log)) { Write-Host "$suite - no log"; $failures++; continue }
    $pass = @(Select-String -Path $log -Pattern " PASS ").Count
    $fail = @(Select-String -Path $log -Pattern " FAIL ") + @(Select-String -Path $log -Pattern "^ABORTED:")
    # Passing only on the second attempt hides a timing problem or a bug.
    $retried = Test-Path ($log -replace "\.log$", ".attempt1.log")
    Write-Host ("{0}: {1} PASS, {2} FAIL{3}" -f $suite, $pass, $fail.Count, $(if ($retried) { " (second attempt)" } else { "" }))
    $fail | ForEach-Object { Write-Host ("    " + $_.Line.Trim()) }
    if ($fail.Count -gt 0 -or $pass -eq 0 -or $retried) {
        $failures++
        if ($pass -eq 0) { Get-Content $log -Tail 40 | Out-Host }
    }
}
exit $failures
