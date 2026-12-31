<#
.SYNOPSIS
    Configures and builds PredictiveInput using the MSVC toolchain bundled
    with Visual Studio, without requiring a "Developer PowerShell" shell.
.PARAMETER Config
    Debug (default) or Release.
.PARAMETER LogText
    Debug builds log typed text, not just its length (PI_LOG_TEXT). Only
    for diagnosing on a test machine or in the sandbox: the log goes to
    OutputDebugString in every app. Left off again by the next build
    without it.
.PARAMETER Target
    Optional CMake target name(s) to build instead of everything, e.g.
    -Target PredictiveInputText,tsf_diag.
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Debug",

    [string[]]$Target = @(),

    [switch]$LogText
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot "build"

# Locate Visual Studio via vswhere and import its dev environment variables
# into this process so cl.exe / cmake resolve correctly.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "vswhere.exe not found. Is Visual Studio installed?"
}
$vsInstallPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsInstallPath) {
    throw "No Visual Studio installation with the C++ desktop workload was found."
}

$vcvarsall = Join-Path $vsInstallPath "VC\Auxiliary\Build\vcvarsall.bat"
$cmakeExe = Join-Path $vsInstallPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninjaExe = Join-Path $vsInstallPath "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
if (-not (Test-Path $cmakeExe)) {
    throw "CMake not found under the Visual Studio installation at $vsInstallPath."
}

# vcvarsall.bat shells out to vswhere.exe by bare name; make sure it's on PATH.
$installerDir = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$env:PATH = "$installerDir;$env:PATH"

# Dump the vcvarsall x64 environment as a block we can apply to this process.
$envDump = cmd.exe /c "`"$vcvarsall`" x64 && set" 2>$null
foreach ($line in $envDump) {
    if ($line -match '^([^=]+)=(.*)$') {
        [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
    }
}

New-Item -ItemType Directory -Force -Path $buildDir | Out-Null

$generatorArgs = @("-S", $repoRoot, "-B", $buildDir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=$Config",
    "-DPI_LOG_TEXT=$(if ($LogText) { 'ON' } else { 'OFF' })")
if (Test-Path $ninjaExe) {
    $generatorArgs += "-DCMAKE_MAKE_PROGRAM=$ninjaExe"
}

Write-Host "Configuring ($Config)..." -ForegroundColor Cyan
& $cmakeExe @generatorArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

# A DLL that's loaded somewhere can't be overwritten (LNK1168), but it CAN
# be renamed: Windows maps loaded images with delete/rename sharing. So
# instead of closing every app that loaded the TIP DLL (as a speech-category
# text service that's every GUI process, including Explorer, which reloads
# it immediately after a restart), move the locked file aside and let the
# linker write a fresh one at the registered path. Already-running apps
# keep using the old copy until they restart; newly started apps get the
# new build. Old copies are deleted on the next build once nothing has them
# loaded anymore.
$binDir = Join-Path $buildDir "bin"
$staleDir = Join-Path $binDir "stale"
# Remembered so a failed build can put a working copy back (see below).
$movedAside = @{}
function Move-Aside([string]$binaryFile) {
    New-Item -ItemType Directory -Force -Path $staleDir | Out-Null
    $stamp = Get-Date -Format "yyyyMMdd-HHmmss-fff"
    $name = [System.IO.Path]::GetFileNameWithoutExtension($binaryFile)
    $ext = [System.IO.Path]::GetExtension($binaryFile)
    $staleFile = Join-Path $staleDir "$name.$stamp$ext"
    Move-Item -LiteralPath $binaryFile -Destination $staleFile
    $movedAside[$binaryFile] = $staleFile
}
# The running tray app locks its .exe the same way, and gets the same
# treatment (restart it to run the new build). Only binaries this build
# actually produces are moved: with -Target, a locked file whose target
# isn't being built would otherwise just go missing from its path.
$lockableBinaries = @{ "PredictiveInputTIP.dll" = "PredictiveInputTIP"; "PredictiveInputText.dll" = "PredictiveInputText"; "PredictiveInputTray.exe" = "PredictiveInputTray" }
foreach ($binaryName in $lockableBinaries.Keys) {
    $binaryFile = Join-Path $binDir $binaryName
    if (-not (Test-Path $binaryFile)) { continue }
    # The loader's target builds the text service too.
    if ($Target.Count -gt 0 -and $Target -notcontains $lockableBinaries[$binaryName] -and
        -not ($binaryName -eq "PredictiveInputText.dll" -and $Target -contains "PredictiveInputTIP")) { continue }
    try {
        $stream = [System.IO.File]::Open($binaryFile, "Open", "ReadWrite", "None")
        $stream.Close()
    } catch {
        Move-Aside $binaryFile
        Write-Host "$binaryName is in use - moved it aside to bin\stale\ (restart what uses it to pick up the new build)." -ForegroundColor Yellow
    }
}
# Leftover from an earlier companion DLL that is no longer built: retire it
# the same way so it disappears once unloaded - but only once the text
# service registration no longer points at it (register.ps1 moves it over
# to PredictiveInputTIP.dll), so newly started apps never find a registered
# DLL missing.
$obsolete = Join-Path $binDir "PredictiveInputCompanion.dll"
$inproc = "HKLM:\SOFTWARE\Classes\CLSID\{E5007226-A15A-4617-8A76-10D3A5C06A99}\InprocServer32"
$registeredPath = (Get-ItemProperty -Path $inproc -ErrorAction SilentlyContinue).'(default)'
if ((Test-Path $obsolete) -and ($registeredPath -ne $obsolete)) { Move-Aside $obsolete }
if (Test-Path $staleDir) {
    Get-ChildItem -Path $staleDir -File | ForEach-Object {
        try { Remove-Item -LiteralPath $_.FullName -ErrorAction Stop } catch {}
    }
}

$buildArgs = @("--build", $buildDir, "--config", $Config)
if ($Target.Count -gt 0) {
    $buildArgs += "--target"
    $buildArgs += $Target
}

Write-Host "Building..." -ForegroundColor Cyan
& $cmakeExe @buildArgs
if ($LASTEXITCODE -ne 0) {
    # A failed compile/link leaves nothing at the registered path, so newly
    # started apps would find no text service at all until the next good
    # build. Put a *copy* of the previous binary back (a copy is a new,
    # unlocked file; the moved original stays mapped where it is).
    foreach ($binaryFile in $movedAside.Keys) {
        if (-not (Test-Path $binaryFile)) {
            Copy-Item -LiteralPath $movedAside[$binaryFile] -Destination $binaryFile
            Write-Host "Restored the previous $(Split-Path -Leaf $binaryFile) so apps keep working." -ForegroundColor Yellow
        }
    }
    throw "Build failed."
}

if ($Target.Count -gt 0) {
    Write-Host "Build succeeded: $($Target -join ', ')" -ForegroundColor Green
} else {
    Write-Host "Build succeeded: $buildDir\bin\PredictiveInputTIP.dll" -ForegroundColor Green
}

# Unit tests (tests\prediction_tests.cpp, cases in tests\suggestion_cases.txt)
# after every build that includes them: about a second, no keystrokes. A
# failure fails this script, though the new binaries are already in place.
if ($Target.Count -eq 0 -or $Target -contains "prediction_tests") {
    Write-Host "Running unit tests..." -ForegroundColor Cyan
    # Through Write-Host so the results show even when the caller pipes this
    # script's output and the failure below ends the pipeline early.
    & (Join-Path $binDir "prediction_tests.exe") | Write-Host
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed: $LASTEXITCODE failure(s)." }
}
