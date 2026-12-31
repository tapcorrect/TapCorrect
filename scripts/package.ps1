<#
.SYNOPSIS
    Builds a zip to try PredictiveInput on another PC:
    dist\PredictiveInput.zip with the Release build, the word lists and
    Install.ps1 / Uninstall.ps1 / README.txt (from packaging\).

.DESCRIPTION
    Release, with the C++ runtime linked in statically (/MT), so the other
    PC needs no Visual C++ redistributable - the normal Debug build depends
    on Visual Studio's debug runtime DLLs, which only exist on a dev machine.
    Builds in build-release\ so the Debug build in build\ is untouched, runs
    the unit tests, and checks the binaries' DLL imports.
#>
# The version the tray reports for updates; empty: it never looks for any.
# -Diagnostics: the diagnostics build (src/common/diagnostics.h) with a local
# record of corrections - built in build-release-diagnostics\, packaged as
# dist\PredictiveInput-diagnostics.zip; the regular build has none of it.
param([string]$Version = "", [switch]$Diagnostics)
$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$suffix = if ($Diagnostics) { "-diagnostics" } else { "" }
$buildDir = Join-Path $repoRoot "build-release$suffix"
$distDir = Join-Path $repoRoot "dist"
$stageDir = Join-Path $distDir "PredictiveInput$suffix"
$zip = Join-Path $distDir "PredictiveInput$suffix.zip"

# The Visual Studio build environment, as in build.ps1.
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "No Visual Studio installation with the C++ desktop workload was found." }
$env:PATH = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer;$env:PATH"
$envDump = cmd.exe /c "`"$vs\VC\Auxiliary\Build\vcvarsall.bat`" x64 && set" 2>$null
foreach ($line in $envDump) {
    if ($line -match '^([^=]+)=(.*)$') { [System.Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process") }
}
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

Write-Host "Configuring (Release, static runtime)..." -ForegroundColor Cyan
& $cmake -S $repoRoot -B $buildDir -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_MAKE_PROGRAM=$ninja" `
    -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded "-DPI_VERSION=$Version" "-DPI_DIAGNOSTICS=$(if ($Diagnostics) { 'ON' } else { 'OFF' })" | Out-Null
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

Write-Host "Building..." -ForegroundColor Cyan
& $cmake --build $buildDir --target PredictiveInputTIP PredictiveInputText PredictiveInputTray prediction_tests
if ($LASTEXITCODE -ne 0) { throw "Build failed." }

$bin = Join-Path $buildDir "bin"
Write-Host "Running unit tests..." -ForegroundColor Cyan
& (Join-Path $bin "prediction_tests.exe") | Write-Host
if ($LASTEXITCODE -ne 0) { throw "Unit tests failed - not packaging." }

# Nothing but Windows' own DLLs: no vcruntime140/msvcp140 (or their debug
# versions) that a PC without Visual Studio might lack.
foreach ($binary in "PredictiveInputTIP.dll", "PredictiveInputText.dll", "PredictiveInputTray.exe") {
    $imports = & dumpbin.exe /nologo /dependents (Join-Path $bin $binary) | Where-Object { $_ -match '\.dll\s*$' -and $_ -notmatch 'Dump of file' } | ForEach-Object { $_.Trim() }
    $runtime = $imports | Where-Object { $_ -match "^(vcruntime|msvcp|concrt|api-ms-win-crt)" }
    if ($runtime) { throw "$binary still needs the C++ runtime: $($runtime -join ', ')" }
    Write-Host "$binary imports: $($imports -join ', ')"
}

if (Test-Path $stageDir) { Remove-Item -LiteralPath $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null
Copy-Item (Join-Path $bin "PredictiveInputTIP.dll"), (Join-Path $bin "PredictiveInputText.dll"), (Join-Path $bin "PredictiveInputTray.exe") $stageDir
Copy-Item (Join-Path $bin "dictionaries") $stageDir -Recurse
Copy-Item (Join-Path $repoRoot "THIRD_PARTY_NOTICES.md") $stageDir
Copy-Item (Join-Path $repoRoot "LICENSE") (Join-Path $stageDir "LICENSE.txt")
foreach ($file in "Install.ps1", "Uninstall.ps1", "README.txt") {
    Copy-Item (Join-Path $repoRoot "packaging\$file") $stageDir
}

if (Test-Path $zip) { Remove-Item -LiteralPath $zip -Force }
Compress-Archive -Path $stageDir -DestinationPath $zip
$size = [Math]::Round((Get-Item $zip).Length / 1MB, 1)
Write-Host "Package: $zip ($size MB)" -ForegroundColor Green
