<#
.SYNOPSIS
    Closes whatever currently has PredictiveInputTIP.dll (or a copy that
    build.ps1 moved aside to build\bin\stale) loaded.

.DESCRIPTION
    Rarely needed now: build.ps1 moves a loaded DLL aside instead of
    failing with LNK1168. This is for when everything should really run
    the new build at once. As a speech-category text service the DLL is
    loaded into every GUI process, so this force-closes each one
    (explorer.exe gets a clean restart instead, since killing it any other
    way loses your taskbar) - and Explorer loads the new build right away.

    WARNING: this force-closes whatever it finds, which may include apps
    unrelated to testing (browser, chat apps, games). Save anything you
    care about in those first.
#>
param(
    [string]$BinDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "build\bin")
)

$ErrorActionPreference = "Stop"

function Get-Holders {
    Get-Process | ForEach-Object {
        $proc = $_
        try {
            foreach ($m in $proc.Modules) {
                if ($m.FileName -like "$BinDir\*" -and $m.ModuleName -like "PredictiveInput*.dll") { $proc }
            }
        } catch {}
    } | Sort-Object -Property Id -Unique
}

$holders = Get-Holders
if (-not $holders) {
    Write-Host "Nothing has the DLL loaded." -ForegroundColor Green
    exit 0
}

foreach ($p in $holders) {
    if ($p.ProcessName -eq "explorer") {
        Write-Host "Restarting explorer (PID $($p.Id))..." -ForegroundColor Cyan
        Stop-Process -Id $p.Id -Force
        Start-Sleep -Seconds 2
        Start-Process explorer
    }
    else {
        Write-Host "Closing $($p.ProcessName) (PID $($p.Id))..." -ForegroundColor Cyan
        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
    }
}

Start-Sleep -Seconds 2

$stillLoaded = Get-Holders | Where-Object { $_.ProcessName -ne "explorer" }
if ($stillLoaded) {
    Write-Host "Still loaded by: $(($stillLoaded | ForEach-Object { $_.ProcessName }) -join ', ')" -ForegroundColor Yellow
} else {
    Write-Host "Done - restarted apps load the current build." -ForegroundColor Green
}
