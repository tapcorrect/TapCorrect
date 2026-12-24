<#
.SYNOPSIS
    Stops a test before it starts when any test script could move or catch
    the mouse pointer.

.DESCRIPTION
    A pointer moved inside Windows Sandbox or a WSL window moves the real
    one on the desktop with it. So tests press keys and send clicks as
    window messages. Every test script loads this file first; it reads all
    scripts, the Linux tests too, not only the one that starts.

.PARAMETER Root
    The repository to look at (another one only for trying this script).
#>
param([string]$Root = (Split-Path -Parent $PSScriptRoot))

$calls = 'SetCursorPos\s*\(', 'SetPhysicalCursorPos\s*\(', 'mouse_event\s*\(', 'ClipCursor\s*\(', 'MOUSEEVENTF', 'INPUT_MOUSE',
    'Cursor\]::Position\s*=', 'requestPointerLock', 'mousemove', 'POINTER_DEVICE', 'xdotool.*click'
$files = @(Get-ChildItem (Join-Path $Root "scripts\*") -Include *.ps1, *.py, *.sh) +
    @(Get-ChildItem (Join-Path $Root "tests") -Recurse -Include *.py, *.sh, *.js, *.cpp, *.h -ErrorAction SilentlyContinue)
# This file and the check in run.sh name the calls to look for them.
$found = $files | Where-Object { $_.Name -ne "no_mouse.ps1" } | Select-String -Pattern $calls |
    Where-Object { $_.Line -notmatch '^\s*if grep -nE ' }
if ($found) { throw "This would move the mouse pointer: $(@($found | ForEach-Object { "$($_.Filename):$($_.LineNumber)" }) -join ', ')" }
