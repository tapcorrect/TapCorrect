<#
.SYNOPSIS
    Checks sandbox_focus.ps1: does a sandbox window stay behind?

.DESCRIPTION
    Runs inside Windows Sandbox, because it brings windows to the front:
    never on this PC's desktop. A stand-in program whose name begins
    like the real one shows a window there, next to two ordinary windows,
    and each case tries to get it to the front, first without the guard and
    then with it. Results: build\sandbox\focus-<time>\result.txt.

.EXAMPLE
    .\scripts\sandbox_focus_test.ps1
#>
param([switch]$Inside)
$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "no_mouse.ps1")

if (-not $Inside) {
    $repo = Split-Path -Parent $PSScriptRoot
    if (Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue) { throw "A Windows Sandbox is already running." }
    $results = Join-Path $repo "build\sandbox\focus-$(Get-Date -Format yyyyMMdd-HHmmss)"
    New-Item -ItemType Directory -Force -Path $results | Out-Null
    $wsb = Join-Path $results "run.wsb"
    Set-Content -Path $wsb -Encoding UTF8 -Value @"
<Configuration>
  <MappedFolders>
    <MappedFolder><HostFolder>$PSScriptRoot</HostFolder><SandboxFolder>C:\scripts</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$results</HostFolder><SandboxFolder>C:\results</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <Networking>Disable</Networking>
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <LogonCommand><Command>powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\scripts\sandbox_focus_test.ps1 -Inside</Command></LogonCommand>
</Configuration>
"@
    . (Join-Path $PSScriptRoot "sandbox_focus.ps1")
    [SandboxFocus]::Start("WindowsSandbox")
    $locked = [SandboxFocus]::Lock()
    try {
        Start-Process (Join-Path $env:WINDIR "System32\WindowsSandbox.exe") -ArgumentList "`"$wsb`""
        $until = (Get-Date).AddSeconds(90)
        while (-not [SandboxFocus]::HasWindow() -and (Get-Date) -lt $until) { Start-Sleep -Milliseconds 100 }
        Start-Sleep -Seconds 10
    }
    finally { if ($locked) { [SandboxFocus]::Unlock() } }
    $until = (Get-Date).AddMinutes(8)
    while (-not (Test-Path (Join-Path $results "done")) -and (Get-Date) -lt $until) { Start-Sleep -Milliseconds 500 }
    Get-Content (Join-Path $results "result.txt")
    Write-Host "The real sandbox window: stepped in $([SandboxFocus]::Times) time(s), in front for at most $([SandboxFocus]::LongestMs) ms."
    # The session window can hang after the sandbox is gone, and then the
    # next run can't start: closed here after a minute.
    for ($i = 0; $i -lt 120 -and [SandboxFocus]::HasWindow(); $i++) { Start-Sleep -Milliseconds 500 }
    if ([SandboxFocus]::HasWindow()) {
        Write-Host "The sandbox didn't shut down within 60 s - stopped from outside."
        Stop-Process -Name WindowsSandboxClient, WindowsSandboxRemoteSession -Force -ErrorAction SilentlyContinue
    }
    [SandboxFocus]::Stop()
    exit $(if (Select-String -Path (Join-Path $results "result.txt") -Pattern "FAIL|ABORTED" -Quiet) { 1 } else { 0 })
}

# It takes the focus and switches off a protection: only in the throwaway Windows.
if ($env:USERNAME -ne "WDAGUtilityAccount") { throw "-Inside is for the sandbox only." }
$out = "C:\results\result.txt"
function Say([string]$text) { Add-Content -Path $out -Value $text -Encoding UTF8 }
Set-Content -Path $out -Value "sandbox_focus_test" -Encoding UTF8
try {
    # Smart App Control blocks the unsigned stand-in (see sandbox_inside.ps1).
    Set-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy" -Name VerifiedAndReputablePolicyState -Value 0 -Type DWord
    cmd /c "echo.| CiTool.exe -r 2>&1" | Out-Null
    New-Item -ItemType Directory -Force -Path C:\stand-in | Out-Null
    # A window with a text box; its place and title come as arguments.
    Add-Type -OutputType WindowsApplication -OutputAssembly C:\stand-in\Ordinary.exe -ReferencedAssemblies System.Windows.Forms, System.Drawing -TypeDefinition @"
using System; using System.Drawing; using System.Windows.Forms;
public static class P { [STAThread] public static void Main(string[] a) {
    var f = new Form { Text = a[0], StartPosition = FormStartPosition.Manual, Bounds = new Rectangle(int.Parse(a[1]), int.Parse(a[2]), 400, 300) };
    f.Controls.Add(new TextBox { Dock = DockStyle.Fill, Multiline = true }); Application.Run(f); } }
"@
    Copy-Item C:\stand-in\Ordinary.exe C:\stand-in\StandInSandbox.exe
    . C:\scripts\sandbox_focus.ps1
    Add-Type @"
using System; using System.Diagnostics; using System.Runtime.InteropServices; using System.Threading;
public static class T {
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int t, uint f);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, IntPtr p);
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool on);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] public static extern IntPtr GetLong(IntPtr h, int i);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] public static extern IntPtr SetLong(IntPtr h, int i, IntPtr v);
    public static void Force(IntPtr h) {
        uint me = GetCurrentThreadId(), front = GetWindowThreadProcessId(GetForegroundWindow(), IntPtr.Zero);
        AttachThreadInput(me, front, true); SetForegroundWindow(h); AttachThreadInput(me, front, false);
    }
    // h right behind the window "after".
    public static void Behind(IntPtr h, IntPtr after) { SetWindowPos(h, after, 0, 0, 0, 0, 0x13); }
    static volatile bool on; static Thread t; public static double Ms;
    public static void Watch(IntPtr h) { Ms = 0; on = true; t = new Thread(delegate() {
        var c = Stopwatch.StartNew(); double last = 0;
        while (on) { double now = c.Elapsed.TotalMilliseconds; if (GetForegroundWindow() == h) Ms += now - last; last = now; Thread.SpinWait(2000); } }); t.Start(); }
    public static void EndWatch() { on = false; t.Join(); }
}
"@
    # Windows' own first-minute windows out of the way.
    Start-Sleep -Seconds 30
    function Open([string]$exe, [string]$title, [int]$x) {
        $p = Start-Process "C:\stand-in\$exe.exe" -ArgumentList $title, $x, 200 -PassThru
        for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; $i++) { Start-Sleep -Milliseconds 100; $p.Refresh() }
        $p.MainWindowHandle
    }
    $front = Open "Ordinary" "Front" 50
    $other = Open "Ordinary" "Other" 850
    $box = Open "StandInSandbox" "Box" 450
    $plain = [T]::GetLong($box, -20)
    function Ready {
        [T]::ShowWindow($front, 9) | Out-Null
        [T]::Force($front)
        # The stand-in is the next one, as the real one may be.
        [T]::Behind($box, $front)
        [T]::Behind($other, $box)
        Start-Sleep -Milliseconds 700
        if ([T]::GetForegroundWindow() -ne $front) { throw "couldn't put the ordinary window in front" }
    }
    function Attempt([string]$name, [scriptblock]$do, [int]$limit) {
        Ready
        [T]::Watch($box)
        & $do
        Start-Sleep -Milliseconds 800
        [T]::EndWatch()
        $now = [T]::GetForegroundWindow()
        $who = if ($now -eq $box) { "the sandbox" } elseif ($now -eq $front) { "front" } elseif ($now -eq $other) { "other" } else { "something else" }
        $text = "{0}: in front for {1:N1} ms, then {2}" -f $name, [T]::Ms, $who
        if ($limit -lt 0) { Say "      without guard, $text" }
        else { Say ("{0} with guard, {1}" -f $(if ([T]::Ms -le $limit -and $now -ne $box) { "PASS " } else { "FAIL " }), $text) }
    }
    $cases = @(
        @("front window minimized", { [T]::ShowWindow($front, 6) | Out-Null }, 5),
        @("put in front by a program", { [T]::Force($box) }, 50)
    )
    foreach ($case in $cases) { Attempt $case[0] $case[1] -1 }
    [SandboxFocus]::Start("StandIn")
    Start-Sleep -Seconds 1
    foreach ($round in 1..5) { foreach ($case in $cases) { Attempt "$($case[0]) ($round)" $case[1] $case[2] } }
    # Minimized by someone: shown again, and the window in front keeps the focus.
    foreach ($round in 1..3) {
        Ready
        [T]::Watch($box)
        [T]::ShowWindow($box, 6) | Out-Null
        Start-Sleep -Milliseconds 800
        [T]::EndWatch()
        $shown = -not [T]::IsIconic($box)
        $kept = [T]::GetForegroundWindow() -eq $front
        Say ("{0} with guard, sandbox minimized ({1}): shown again {2}, in front for {3:N1} ms, front kept {4}" -f $(if ($shown -and $kept -and [T]::Ms -le 5) { "PASS " } else { "FAIL " }), $round, $shown, [T]::Ms, $kept)
    }
    Say "minimized and shown again $([SandboxFocus]::Restored) time(s)"
    [SandboxFocus]::Stop()
    # The mark alone, as between the runs of a kept sandbox.
    Attempt "front window minimized, guard gone" $cases[0][1] 5
    Say "stepped in $([SandboxFocus]::Times) time(s), longest $([SandboxFocus]::LongestMs) ms"
}
catch { Say "ABORTED: $_ $($_.ScriptStackTrace)" }
finally {
    Set-Content -Path C:\results\done -Value "done"
    Start-Sleep -Seconds 3
    # A time above 0 also closes programs that would hold it up.
    shutdown.exe /s /t 3
}
