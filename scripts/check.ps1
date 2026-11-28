<#
.SYNOPSIS
    One command for everything: Release build, unit tests, every typing
    suite in Windows Sandbox. Prints one line per suite, the failed cases,
    and GREEN or RED at the end - nothing else. The full output goes to
    build\sandbox\check.log, the suite logs to build\sandbox\<time>\.

.DESCRIPTION
    A wrapper around e2e_sandbox.ps1 for the daily run, by hand (check.cmd
    in the repository root, a double-click) or from a script: the summary is
    all that's needed while everything is green, the logs only for what's
    red. A suite that failed on its first attempt and passed on the second
    is reported as such and counts as red: it hides a timing problem or a
    bug, not nothing.

.EXAMPLE
    .\scripts\check.ps1
    .\scripts\check.ps1 -Installer
    .\scripts\check.ps1 -SkipBuild -Suites edge:en:slate
    .\scripts\check.ps1 -Diagnostics -Suites edge:en:textarea
#>
param(
    [switch]$Installer,
    [switch]$SkipBuild,
    # The diagnostics build instead of the regular one (e2e_sandbox.ps1).
    [switch]$Diagnostics,
    [string[]]$Suites
)
$repo = Split-Path -Parent $PSScriptRoot
$log = Join-Path $repo "build\sandbox\check.log"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $log) | Out-Null

$arguments = @{}
if ($Installer) { $arguments.Installer = $true }
if ($SkipBuild) { $arguments.SkipBuild = $true }
if ($Diagnostics) { $arguments.Diagnostics = $true }
if ($Suites) { $arguments.Suites = $Suites }

$started = Get-Date
& (Join-Path $PSScriptRoot "e2e_sandbox.ps1") @arguments *> $log
$code = $LASTEXITCODE
if ($null -eq $code) { $code = 1 }

$lines = Get-Content $log -ErrorAction SilentlyContinue
$summary = $lines | Where-Object {
    $_ -match '^\S+: \d+ PASS, \d+ FAIL' -or $_ -match '^\s{4}\S.*(FAIL|ABORTED)' -or
    $_ -match '\d+ passed, \d+ failed' -or $_ -match '^Logs:' -or $_ -match 'second attempt'
}
if ($summary) { $summary | ForEach-Object { Write-Host $_ } }
else {
    # Nothing ran: the build or the sandbox start failed. The end of the log says why.
    $lines | Select-Object -Last 12 | ForEach-Object { Write-Host $_ }
}
$minutes = [int]((Get-Date) - $started).TotalMinutes
if ($code -eq 0) { Write-Host "GREEN ($minutes min)" -ForegroundColor Green }
else { Write-Host "RED: $code suite(s) - full output in $log ($minutes min)" -ForegroundColor Red }
exit $code
