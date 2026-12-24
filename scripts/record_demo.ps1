<#
.SYNOPSIS
    Records the README demo: types a short sentence with typos into a plain
    Edge window and saves screen frames of it, for scripts\make_demo_gif.py.
.DESCRIPTION
    Meant for Windows Sandbox (e2e_sandbox.ps1 -Suites demo:en, demo:de):
    the text service and tray must be running. Types real keystrokes at a
    readable pace, pausing before each Space so the bar can be seen, and
    captures the window (and the bar above the text) about ten times a
    second.
.PARAMETER Language
    en or de: the sentence and the predictor language.
.PARAMETER Out
    Folder for the frames (frame-0000.png ...).
.PARAMETER Clip
    The longer video clip: three lines instead of one, in a taller field.
#>
param(
    [ValidateSet("en", "de")]
    [string]$Language = "en",
    [string]$Out = (Join-Path $env:TEMP "tapcorrect-demo"),
    [string]$WorkDir = (Join-Path $env:TEMP "tapcorrect-demo-page"),
    [switch]$Clip
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "no_mouse.ps1")
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Threading;

public static class Demo
{
    [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] struct MOUSEINPUT { public int dx; public int dy; public uint data; public uint flags; public uint time; public IntPtr extra; }
    [StructLayout(LayoutKind.Explicit)] struct UNION { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public UNION u; }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll")] static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] static extern uint MapVirtualKeyW(uint code, uint type);
    [DllImport("user32.dll")] static extern short VkKeyScanW(char c);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr hwnd, System.Text.StringBuilder text, int max);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr OpenFileMappingW(uint access, bool inherit, string name);
    [DllImport("kernel32.dll")] static extern IntPtr MapViewOfFile(IntPtr mapping, uint access, uint high, uint low, UIntPtr bytes);
    [DllImport("kernel32.dll")] static extern bool UnmapViewOfFile(IntPtr view);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    public static IntPtr Target = IntPtr.Zero;

    static void Key(ushort vk, bool up)
    {
        IntPtr foreground = GetForegroundWindow();
        if (foreground != Target)
        {
            var title = new System.Text.StringBuilder(256);
            GetWindowTextW(foreground, title, 256);
            uint pid;
            GetWindowThreadProcessId(foreground, out pid);
            string name = "?";
            try { name = System.Diagnostics.Process.GetProcessById((int)pid).ProcessName; } catch { }
            throw new InvalidOperationException("The demo window lost the focus to " + name + " '" + title + "'.");
        }
        INPUT input = new INPUT();
        input.type = 1;
        input.u.ki.wVk = vk;
        input.u.ki.wScan = (ushort)MapVirtualKeyW(vk, 0);
        input.u.ki.dwFlags = up ? 2u : 0u;
        SendInput(1, new[] { input }, Marshal.SizeOf(typeof(INPUT)));
    }

    // One character the way a person types it: Shift held for capitals and
    // the marks that need it.
    public static void Type(char c, int holdMs, int gapMs)
    {
        short scan = VkKeyScanW(c);
        if (scan == -1) throw new ArgumentException("No key for '" + c + "'");
        ushort vk = (ushort)(scan & 0xFF);
        bool shift = (scan & 0x100) != 0;
        if (shift) { Key(0x10, false); Thread.Sleep(15); }
        Key(vk, false); Thread.Sleep(holdMs); Key(vk, true);
        if (shift) { Thread.Sleep(10); Key(0x10, true); }
        Thread.Sleep(gapMs);
    }

    public static int SetSharedField(int offset, int value)
    {
        IntPtr mapping = OpenFileMappingW(0x0006, false, "Local\\PredictiveInputLanguageState");
        if (mapping == IntPtr.Zero) return -1;
        IntPtr view = MapViewOfFile(mapping, 0x0006, 0, 0, new UIntPtr(32));
        if (view == IntPtr.Zero) { CloseHandle(mapping); return -1; }
        int previous = Marshal.ReadInt32(view, offset);
        Marshal.WriteInt32(view, offset, value);
        UnmapViewOfFile(view);
        CloseHandle(mapping);
        return previous;
    }

    // Screen frames of one rectangle, on a thread of their own so the typing
    // keeps its pace; kept in memory and written out at the end.
    static readonly List<Bitmap> frames = new List<Bitmap>();
    static volatile bool recording;
    static Thread recorder;

    public static void StartRecording(int left, int top, int width, int height, int intervalMs)
    {
        recording = true;
        recorder = new Thread(() =>
        {
            while (recording)
            {
                var bitmap = new Bitmap(width, height, PixelFormat.Format24bppRgb);
                using (var g = Graphics.FromImage(bitmap))
                    g.CopyFromScreen(left, top, 0, 0, new Size(width, height));
                lock (frames) frames.Add(bitmap);
                Thread.Sleep(intervalMs);
            }
        });
        recorder.Start();
    }

    public static int StopRecording(string folder)
    {
        recording = false;
        recorder.Join();
        System.IO.Directory.CreateDirectory(folder);
        for (int i = 0; i < frames.Count; i++)
            frames[i].Save(System.IO.Path.Combine(folder, string.Format("frame-{0:D4}.png", i)), ImageFormat.Png);
        return frames.Count;
    }
}
'@

$lines = @{
    en = @("i cant beleive teh weather is so nic")
    de = @("ich hab das nciht gewsust")
}[$Language]
if ($Clip) {
    $lines = @{
        en = @("i cant beleive teh weather is so nic", "my mesage will arrive tomorow befroe lunch", "it works in evrey app on my computer")
        de = @("ich hab das nciht gewsust", "morgn shcreibe ich dri eine nachricth", "es fuktioniert ienfach in jedre app")
    }[$Language]
}
$fieldHeight = if ($Clip) { 260 } else { 150 }
$windowHeight = if ($Clip) { 440 } else { 330 }
$title = "Notes"

if ([Demo]::SetSharedField(4, 1) -lt 0) { throw "The tray isn't running." }
[void][Demo]::SetSharedField(0, $(if ($Language -eq "de") { 1 } else { 0 }))

# A plain page: one large text field, nothing else.
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$page = Join-Path $WorkDir "demo.html"
Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$title</title>" +
    "<style>html,body{margin:0;height:100%;overflow:hidden;background:#f3f4f6;font-family:'Segoe UI',sans-serif}" +
    "textarea{box-sizing:border-box;display:block;margin:70px auto 0;width:820px;height:${fieldHeight}px;padding:22px 26px;" +
    "font:30px 'Segoe UI',sans-serif;color:#111;border:1px solid #d1d5db;border-radius:14px;background:#fff;outline:none;resize:none;" +
    "box-shadow:0 6px 24px rgba(0,0,0,.06)}</style><textarea autofocus spellcheck=false></textarea>")

$edge = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\msedge.exe" -ErrorAction SilentlyContinue).'(default)'
if (-not $edge) { $edge = Join-Path ${env:ProgramFiles(x86)} "Microsoft\Edge\Application\msedge.exe" }
# A profile per run: one ended by force would offer to restore its pages.
$profileDir = Join-Path $WorkDir "profile-$Language-$(Get-Date -Format HHmmss)"
Start-Process -FilePath $edge -ArgumentList @("--user-data-dir=`"$profileDir`"", "--no-first-run", "--no-default-browser-check",
    "--disable-features=msEdgeWelcomePage,msEdgeFRE", "--hide-crash-restore-bubble",
    "--window-size=920,$windowHeight", "--window-position=60,60", "--app=`"file:///$($page -replace '\\', '/')`"")

$hwnd = [IntPtr]::Zero
for ($i = 0; $i -lt 100 -and $hwnd -eq [IntPtr]::Zero; $i++) {
    Start-Sleep -Milliseconds 200
    $hwnd = (Get-Process msedge -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowTitle -eq $title } | Select-Object -First 1).MainWindowHandle
    if ($null -eq $hwnd) { $hwnd = [IntPtr]::Zero }
}
if ($hwnd -eq [IntPtr]::Zero) { throw "The demo window didn't appear." }
[Demo]::Target = $hwnd
for ($i = 0; $i -lt 10 -and [Demo]::GetForegroundWindow() -ne $hwnd; $i++) { [void][Demo]::SetForegroundWindow($hwnd); Start-Sleep -Milliseconds 300 }
Start-Sleep -Milliseconds 1500

# The window's client part, a little more at the top for the bar when it
# opens above the line.
$rect = New-Object Demo+RECT
[void][Demo]::GetWindowRect($hwnd, [ref]$rect)
$left = $rect.Left + 8; $top = $rect.Top + 32
$width = ($rect.Right - $rect.Left) - 34; $height = ($rect.Bottom - $rect.Top) - 40
[Demo]::StartRecording($left, $top, $width, $height, 100)
Start-Sleep -Milliseconds 800

for ($line = 0; $line -lt $lines.Count; $line++) {
    if ($line -gt 0) { [Demo]::Type("`r", 30, 600) }
    foreach ($word in $lines[$line].Split(" ")) {
        foreach ($c in $word.ToCharArray()) { [Demo]::Type($c, 30, 75) }
        Start-Sleep -Milliseconds 550      # the bar, with the correction in the middle
        [Demo]::Type(' ', 30, 350)
    }
}
Start-Sleep -Milliseconds 1800         # the finished sentence

$count = [Demo]::StopRecording($Out)
Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Write-Host "Demo ($Language): $count frames in $Out"
