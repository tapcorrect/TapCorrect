<#
.SYNOPSIS
    Lists which processes currently have PredictiveInputTIP.dll loaded
    (including copies build.ps1 moved aside to build\bin\stale), without
    closing anything. Use scripts\free_dll_lock.ps1 to actually clear them.
#>
param(
    [string]$BinDir = (Join-Path (Split-Path -Parent $PSScriptRoot) "build\bin")
)

$ErrorActionPreference = "Stop"

$holders = Get-Process | ForEach-Object {
    $proc = $_
    try {
        foreach ($m in $proc.Modules) {
            if ($m.FileName -like "$BinDir\*" -and $m.ModuleName -like "PredictiveInput*.dll") {
                [pscustomobject]@{ Name = $proc.ProcessName; Id = $proc.Id; Dll = $m.FileName.Substring($BinDir.Length + 1) }
            }
        }
    } catch {}
} | Sort-Object -Property Id, Dll -Unique

if (-not $holders) {
    Write-Host "Clear - nothing has the DLL loaded." -ForegroundColor Green
} else {
    Write-Host "Loaded by:" -ForegroundColor Yellow
    $holders | ForEach-Object { Write-Host "  $($_.Name) (PID $($_.Id)) - $($_.Dll)" }
}
