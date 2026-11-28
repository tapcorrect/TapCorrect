<#
.SYNOPSIS
    Removes PredictiveInput: stops the tray app, unregisters the text
    service, removes it from "Start with Windows" and deletes its settings,
    learned words and files. Files still loaded by running apps are deleted at the next
    restart. Asks for administrator rights itself.
#>
param(
    # Set by the first, unelevated run: it has deleted the user's data.
    [switch]$DataRemoved
)
$ErrorActionPreference = "Stop"

# The learned words (learned_words.txt): personal data, removed with it.
# Deleted without administrator rights where possible: the folder belongs to
# the user, and anything there (a link to somewhere else, too) can only lead
# to what the user could delete anyway. Remove-Item removes a link it finds,
# it doesn't follow it; with administrator rights the folder is only removed
# when it isn't a link itself.
$dataFolder = Join-Path $env:LOCALAPPDATA "PredictiveInput"
function Remove-UserData([bool]$elevated) {
    $item = Get-Item -LiteralPath $dataFolder -Force -ErrorAction SilentlyContinue
    if (-not $item) { return }
    if ($elevated -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Write-Host "Not deleted (it is a link): $dataFolder"
        return
    }
    Remove-Item -LiteralPath $dataFolder -Recurse -Force -ErrorAction SilentlyContinue
}

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
    Remove-UserData $false
    Start-Process powershell.exe -Verb RunAs -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$PSCommandPath`" -DataRemoved"
    exit
}

Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class PiUninstall {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool MoveFileExW(string existing, string replacement, int flags);
    // MOVEFILE_DELAY_UNTIL_REBOOT with no new name: delete at the next start.
    public static bool DeleteAtReboot(string path) { return MoveFileExW(path, null, 4); }
}
'@

try {
    $target = Join-Path $env:ProgramFiles "PredictiveInput"
    $dll = Join-Path $target "PredictiveInputTIP.dll"

    Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
    if (Test-Path $dll) {
        $regsvr32 = Join-Path $env:WINDIR "System32\regsvr32.exe"
        Start-Process -FilePath $regsvr32 -ArgumentList "/s", "/u", "`"$dll`"" -Wait -WindowStyle Hidden | Out-Null
    }
    Remove-ItemProperty -Path "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run" -Name "PredictiveInputTray" -ErrorAction SilentlyContinue
    Remove-Item -Path "HKCU:\Software\PredictiveInput" -Recurse -ErrorAction SilentlyContinue
    if (-not $DataRemoved) { Remove-UserData $true }

    $later = 0
    if (Test-Path $target) {
        Get-ChildItem $target -Recurse -File | ForEach-Object {
            try { Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop }
            catch { if ([PiUninstall]::DeleteAtReboot($_.FullName)) { $later++ } }
        }
        Get-ChildItem $target -Recurse -Directory | Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
            try { Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop } catch { [void][PiUninstall]::DeleteAtReboot($_.FullName) }
        }
        try { Remove-Item -LiteralPath $target -Force -ErrorAction Stop } catch { [void][PiUninstall]::DeleteAtReboot($target) }
    }

    Write-Host ""
    Write-Host "PredictiveInput was removed." -ForegroundColor Green
    if ($later -gt 0) { Write-Host "$later file(s) still in use are deleted at the next restart." }
}
catch {
    Write-Host ""
    Write-Host "Uninstall failed: $($_.Exception.Message)" -ForegroundColor Red
}
Read-Host "Press Enter to close"
