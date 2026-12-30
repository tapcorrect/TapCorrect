<#
.SYNOPSIS
    Packs the Chocolatey package and tests it in Windows Sandbox: install,
    uninstall, and the upgrade from the published version. Chocolatey itself
    is only installed inside the sandbox. The installer has to be on GitHub
    already, the package downloads it from there.

    Result and the .nupkg: build\choco-test\out. The sandbox window never
    takes the keyboard or the mouse (sandbox_focus.ps1).
#>
param([int]$TimeoutMinutes = 20)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot
$names = 'WindowsSandbox', 'WindowsSandboxClient', 'WindowsSandboxRemoteSession'
if (Get-Process $names -ErrorAction SilentlyContinue) { throw 'Another sandbox is running.' }

$dir = Join-Path $repo 'build\choco-test'
$out = Join-Path $dir 'out'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force $out, "$dir\host" | Out-Null
Copy-Item "$PSScriptRoot\choco_test_inside.ps1" "$dir\host\inside.ps1"
@"
<Configuration>
  <MappedFolders>
    <MappedFolder><HostFolder>$repo\docs\packages\chocolatey\tapcorrect</HostFolder><SandboxFolder>C:\pkg</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$dir\host</HostFolder><SandboxFolder>C:\host</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$out</HostFolder><SandboxFolder>C:\out</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <MemoryInMB>4096</MemoryInMB>
  <LogonCommand><Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\host\inside.ps1</Command></LogonCommand>
</Configuration>
"@ | Set-Content "$dir\run.wsb" -Encoding utf8

. (Join-Path $PSScriptRoot 'sandbox_focus.ps1')
[SandboxFocus]::Start('WindowsSandbox')
try {
    Start-Process (Join-Path $env:WINDIR 'System32\WindowsSandbox.exe') "`"$dir\run.wsb`""
    $until = (Get-Date).AddMinutes($TimeoutMinutes)
    while (-not (Test-Path "$out\done.txt") -and (Get-Date) -lt $until) { Start-Sleep 3 }
    $finished = Test-Path "$out\done.txt"
    $until = (Get-Date).AddSeconds(60)
    while ($finished -and (Get-Process $names -ErrorAction SilentlyContinue) -and (Get-Date) -lt $until) { Start-Sleep 1 }
    # Only the sandbox this run started can be left here.
    Get-Process $names -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
} finally {
    [SandboxFocus]::Stop()
}
if (Test-Path "$out\results.txt") { Get-Content "$out\results.txt" }
if (-not $finished) { throw "Not finished after $TimeoutMinutes minutes, see $out." }
if (Select-String "$out\results.txt" -Pattern '^FAIL' -Quiet) { exit 1 }
