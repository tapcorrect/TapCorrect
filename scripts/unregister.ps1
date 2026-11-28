<#
.SYNOPSIS
    Unregisters the PredictiveInput text service (machine-wide), including
    any leftover registration of the old keyboard-TIP build.
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Debug"
)

$ErrorActionPreference = "Stop"

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "This must run elevated (registration used HKEY_LOCAL_MACHINE). Re-open PowerShell as Administrator."
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$dll = Join-Path $repoRoot "build\bin\PredictiveInputTIP.dll"

if (-not (Test-Path $dll)) {
    throw "Not found: $dll"
}

$regsvr32 = Join-Path $env:WINDIR "System32\regsvr32.exe"
$proc = Start-Process -FilePath $regsvr32 -ArgumentList "/s", "/u", "`"$dll`"" -Wait -PassThru -WindowStyle Hidden
if ($proc.ExitCode -ne 0) {
    throw "regsvr32 /u failed with exit code $($proc.ExitCode). Re-run without /s to see the error dialog: regsvr32 /u `"$dll`""
}

Write-Host "Unregistered PredictiveInputTIP." -ForegroundColor Green
