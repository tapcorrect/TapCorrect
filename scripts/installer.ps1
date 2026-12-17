<#
.SYNOPSIS
    Builds the installer, dist\TapCorrect-Setup-<version>.exe, with
    Inno Setup 6 from packaging\PredictiveInput.iss.

.DESCRIPTION
    Builds and tests the Release package first (package.ps1: static C++
    runtime, unit tests, import check), unless -SkipBuild. The version is
    the date and time (e.g. 2026.10.29.1830): every new build gets a higher one,
    which is all Windows' app list and an update need.

    Needs Inno Setup 6's compiler, ISCC.exe - installed for all users or
    just this one, or wherever the INNO_SETUP environment variable points.

.EXAMPLE
    .\scripts\installer.ps1
    .\scripts\installer.ps1 -SkipBuild
#>
param(
    [switch]$SkipBuild,
    [string]$Version = (Get-Date -Format "yyyy.M.d.Hmm"),
    # The diagnostics build (package.ps1 -Diagnostics):
    # dist\TapCorrect-Setup-<version>-diagnostics.exe.
    [switch]$Diagnostics
)
$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$suffix = if ($Diagnostics) { "-diagnostics" } else { "" }

$candidates = @(
    $env:INNO_SETUP,
    "${env:ProgramFiles(x86)}\Inno Setup 6",
    "$env:ProgramFiles\Inno Setup 6",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6"
) | Where-Object { $_ }
$iscc = $candidates | ForEach-Object { Join-Path $_ "ISCC.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { throw "Inno Setup 6 (ISCC.exe) wasn't found - install it, or set INNO_SETUP to its folder." }

if (-not $SkipBuild) {
    $packageArgs = @("-Version", $Version)
    if ($Diagnostics) { $packageArgs += "-Diagnostics" }
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "package.ps1") @packageArgs | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "package.ps1 failed." }
}
$bin = Join-Path $repoRoot "build-release$suffix\bin"
if (-not (Test-Path (Join-Path $bin "PredictiveInputTIP.dll"))) { throw "No Release build in build-release$suffix\bin - run without -SkipBuild." }

# The "I write in" page lists the app's own language table (main.cpp,
# --installer-languages), so the installer keeps no list of its own.
$languagesFile = Join-Path $repoRoot "build-release$suffix\installer_languages.iss"
Remove-Item $languagesFile -ErrorAction SilentlyContinue
$tray = Start-Process -FilePath (Join-Path $bin "PredictiveInputTray.exe") -ArgumentList "--installer-languages", "`"$languagesFile`"" -Wait -PassThru
if ($tray.ExitCode -ne 0 -or -not (Test-Path $languagesFile)) { throw "The tray app didn't write the language list for the installer." }

Write-Host "Building the installer ($Version$suffix)..." -ForegroundColor Cyan
& $iscc /Q "/DAppVersion=$Version" "/DSourceDir=$bin" "/DSuffix=$suffix" "/DLanguagesFile=$languagesFile" (Join-Path $repoRoot "packaging\PredictiveInput.iss") | Out-Host
if ($LASTEXITCODE -ne 0) { throw "ISCC failed (exit code $LASTEXITCODE)." }

$setup = Join-Path $repoRoot "dist\TapCorrect-Setup-$Version$suffix.exe"
$size = [Math]::Round((Get-Item $setup).Length / 1MB, 1)
Write-Host "Installer: $setup ($size MB)" -ForegroundColor Green
