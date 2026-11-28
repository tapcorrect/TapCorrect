<#
.SYNOPSIS
    Installs PredictiveInput from this folder: copies it to
    "C:\Program Files\PredictiveInput", registers the text service, adds the
    tray app to "Start with Windows" and starts it. Run it again to update.
    Asks for administrator rights itself (registering a text service writes
    to HKEY_LOCAL_MACHINE).
#>
$ErrorActionPreference = "Stop"

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Start-Process powershell.exe -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`""
    exit
}

try {
    $source = $PSScriptRoot
    $target = Join-Path $env:ProgramFiles "PredictiveInput"
    $dll = Join-Path $target "PredictiveInputTIP.dll"
    $tray = Join-Path $target "PredictiveInputTray.exe"

    Write-Host "Installing to $target ..." -ForegroundColor Cyan
    Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 500
    New-Item -ItemType Directory -Force -Path $target | Out-Null

    # An update: the old DLL is loaded into every running app and can't be
    # overwritten - but it can be renamed. Leftovers from earlier updates
    # are removed once nothing has them loaded anymore.
    Get-ChildItem $target -Filter "*.old" -ErrorAction SilentlyContinue | ForEach-Object {
        try { Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop } catch {}
    }
    if (Test-Path $dll) {
        $stamp = Get-Date -Format "yyyyMMdd-HHmmss"
        Rename-Item -LiteralPath $dll -NewName "PredictiveInputTIP.$stamp.dll.old"
    }

    foreach ($item in "PredictiveInputTIP.dll", "PredictiveInputTray.exe", "dictionaries", "THIRD_PARTY_NOTICES.md", "Uninstall.ps1", "LIESMICH.txt") {
        Copy-Item -LiteralPath (Join-Path $source $item) -Destination $target -Recurse -Force
    }
    # Files from a downloaded zip carry "from the internet" marks.
    Get-ChildItem $target -Recurse -File | Unblock-File

    $regsvr32 = Join-Path $env:WINDIR "System32\regsvr32.exe"
    $proc = Start-Process -FilePath $regsvr32 -ArgumentList "/s", "`"$dll`"" -Wait -PassThru -WindowStyle Hidden
    if ($proc.ExitCode -ne 0) {
        throw "Registering the text service failed (regsvr32 exit code $($proc.ExitCode))."
    }

    Set-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -Name "PredictiveInputTray" -Value "`"$tray`""

    # Started through Explorer so the tray runs as a normal (not elevated) app.
    Start-Process explorer.exe -ArgumentList "`"$tray`""

    Write-Host ""
    Write-Host "Done. The tray icon may be hidden behind the ^ next to the clock." -ForegroundColor Green
    Write-Host "Apps that were already open pick it up after you restart them."
}
catch {
    Write-Host ""
    Write-Host "Installation failed: $($_.Exception.Message)" -ForegroundColor Red
}
Read-Host "Press Enter to close"
