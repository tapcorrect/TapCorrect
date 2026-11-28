<#
.SYNOPSIS
    Registers the PredictiveInput text service (machine-wide).
    Must run elevated: TSF's profile database lives under
    HKEY_LOCAL_MACHINE, so a non-admin process fails registration.

.DESCRIPTION
    Registers it as a speech-category text service for every language, so
    it runs alongside the normal keyboard layout - nothing to select
    via Win+Space. Also removes the old keyboard-TIP registration
    ("Autocorrect (all languages)") if a previous build left one behind.
    Verify afterwards with build\bin\tsf_diag.exe.
#>
param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Debug"
)

$ErrorActionPreference = "Stop"

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw "This must run elevated. TSF's classic profile database lives under HKEY_LOCAL_MACHINE\SOFTWARE\Microsoft\CTF\TIP, which ITfInputProcessorProfileMgr::RegisterProfile writes to internally - a non-admin process gets a bare E_FAIL there. Re-open PowerShell as Administrator and re-run this script."
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$dll = Join-Path $repoRoot "build\bin\PredictiveInputTIP.dll"

if (-not (Test-Path $dll)) {
    throw "Not found: $dll. Build first: .\scripts\build.ps1 -Config $Config"
}

# Must be the native 64-bit regsvr32 (System32, not SysWOW64) since the DLL is x64.
# Start-Process -Wait -PassThru is used instead of the & call operator because
# $LASTEXITCODE is not reliably set for regsvr32 when invoked directly.
$regsvr32 = Join-Path $env:WINDIR "System32\regsvr32.exe"
$proc = Start-Process -FilePath $regsvr32 -ArgumentList "/s", "`"$dll`"" -Wait -PassThru -WindowStyle Hidden
if ($proc.ExitCode -ne 0) {
    throw "regsvr32 failed with exit code $($proc.ExitCode). Re-run without /s to see the error dialog: regsvr32 `"$dll`""
}

Write-Host "Registered PredictiveInputTIP." -ForegroundColor Green
Write-Host "Nothing to select: it runs next to your normal keyboard layout. Start build\bin\PredictiveInputTray.exe to turn it on. Check with build\bin\tsf_diag.exe." -ForegroundColor Yellow
