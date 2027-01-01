<#
.SYNOPSIS
    The bar's own colors and Windows' contrast mode, checked on the real
    windows: the suite "look" of e2e_sandbox.ps1. Only inside a sandbox: it
    switches the contrast theme of the Windows it runs in.

.DESCRIPTION
    Uses the settings window and the color picker by messages to their
    windows, never the pointer. Pictures go next to the log.
#>
param([string]$Results = "C:\results", [Parameter(Mandatory)][string]$Tray)
$ErrorActionPreference = "Stop"
if ($env:USERNAME -ne "WDAGUtilityAccount") { throw "Only in Windows Sandbox: this changes the theme of the Windows it runs in." }
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class Look {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] struct HIGHCONTRAST { public int Size; public int Flags; public string Scheme; }
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc f, IntPtr l);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")] static extern IntPtr SetText(IntPtr h, uint msg, IntPtr w, string s);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")] static extern IntPtr GetText(IntPtr h, uint msg, IntPtr w, StringBuilder s);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern bool SystemParametersInfoW(uint what, uint size, ref HIGHCONTRAST value, uint flags);
    [DllImport("user32.dll")] public static extern int GetSystemMetrics(int what);
    [DllImport("user32.dll")] public static extern int GetSysColor(int what);
    public static IntPtr Settings() { return FindWindowW("TapCorrectSettings", null); }
    public static IntPtr Picker() { return FindWindowW("TapCorrectColorPicker", null); }
    public static void Command(int id) { PostMessageW(FindWindowW("PredictiveInputTrayWindow", null), 0x0111, (IntPtr)id, IntPtr.Zero); }
    public static void Click(IntPtr parent, int id, double x, double y) {
        IntPtr h = GetDlgItem(parent, id); RECT r; GetClientRect(h, out r);
        IntPtr at = (IntPtr)(((int)(r.Bottom * y) << 16) | (int)(r.Right * x));
        PostMessageW(h, 0x0201, (IntPtr)1, at); PostMessageW(h, 0x0202, IntPtr.Zero, at);
    }
    public static void Key(IntPtr parent, int id, int key) { SendMessageW(GetDlgItem(parent, id), 0x0100, (IntPtr)key, IntPtr.Zero); }
    public static void Type(IntPtr parent, int id, string text) { SetText(GetDlgItem(parent, id), 0x000C, IntPtr.Zero, text); }
    public static string Read(IntPtr parent, int id) { var s = new StringBuilder(64); GetText(GetDlgItem(parent, id), 0x000D, (IntPtr)64, s); return s.ToString(); }
    public static bool Page(int index) {
        IntPtr nav = GetDlgItem(Settings(), 100);
        if (index >= (int)SendMessageW(nav, 0x018B, IntPtr.Zero, IntPtr.Zero)) return false;
        SendMessageW(nav, 0x0186, (IntPtr)index, IntPtr.Zero);
        SendMessageW(Settings(), 0x0111, (IntPtr)(100 | (1 << 16)), nav);
        return true;
    }
    public static bool Contrast(bool on) {
        var value = new HIGHCONTRAST();
        value.Size = Marshal.SizeOf(typeof(HIGHCONTRAST));
        value.Flags = on ? 0x7F : 0x7E;
        value.Scheme = "High Contrast Black";
        return SystemParametersInfoW(0x43, (uint)value.Size, ref value, 3);
    }
    // The visible controls, inside this window.
    public static List<IntPtr> Controls(IntPtr window) {
        var all = new List<IntPtr>();
        EnumChildWindows(window, (h, l) => { if (IsWindowVisible(h)) all.Add(h); return true; }, IntPtr.Zero);
        return all;
    }
    [DllImport("user32.dll")] static extern bool IsWindowEnabled(IntPtr h);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern int MapWindowPoints(IntPtr from, IntPtr to, ref RECT r, int points);
    public static bool Writes(IntPtr h) { var s = new StringBuilder(64); GetClassNameW(h, s, 64); return IsWindowEnabled(h) && s.ToString() != "msctls_trackbar32"; }
    // Not cut off by the window's edge.
    public static bool Fits(IntPtr window, IntPtr control) {
        RECT c, r; GetClientRect(window, out c); GetWindowRect(control, out r);
        MapWindowPoints(IntPtr.Zero, window, ref r, 2);
        return r.Top >= 0 && r.Left >= 0 && r.Bottom <= c.Bottom && r.Right <= c.Right;
    }
    public static string Text(IntPtr h) { var s = new StringBuilder(200); GetText(h, 0x000D, (IntPtr)200, s); return s.ToString(); }
}
"@

function Report([string]$name, [bool]$ok, [string]$detail = "") {
    Write-Output ("{0,-62} {1}   {2}" -f $name, $(if ($ok) { "PASS" } else { "FAIL" }), $detail)
}
function Setting([string]$name) { (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).$name }
function WaitFor([scriptblock]$what) {
    for ($i = 0; $i -lt 60; $i++) { if (& $what) { return $true }; Start-Sleep -Milliseconds 200 }
    return $false
}
# A window as it is on the screen.
function Shot([IntPtr]$window, [string]$file) {
    $r = New-Object Look+RECT
    [Look]::GetWindowRect($window, [ref]$r) | Out-Null
    $picture = New-Object System.Drawing.Bitmap(($r.Right - $r.Left), ($r.Bottom - $r.Top))
    $g = [System.Drawing.Graphics]::FromImage($picture)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $picture.Size)
    $picture.Save((Join-Path $Results $file))
    $g.Dispose()
    return $picture
}
function Luminance([System.Drawing.Color]$c) {
    $part = { param($v) $v /= 255; if ($v -le 0.03928) { $v / 12.92 } else { [Math]::Pow(($v + 0.055) / 1.055, 2.4) } }
    0.2126 * (& $part $c.R) + 0.7152 * (& $part $c.G) + 0.0722 * (& $part $c.B)
}
# How far a control's writing stands out: the strongest contrast of any
# pixel in it to its most common color.
function Contrast([System.Drawing.Bitmap]$picture, [IntPtr]$window, [IntPtr]$control) {
    $w = New-Object Look+RECT; $r = New-Object Look+RECT
    [Look]::GetWindowRect($window, [ref]$w) | Out-Null
    [Look]::GetWindowRect($control, [ref]$r) | Out-Null
    $seen = @{}
    for ($y = [Math]::Max(0, $r.Top - $w.Top); $y -lt [Math]::Min($picture.Height, $r.Bottom - $w.Top); $y += 1) {
        for ($x = [Math]::Max(0, $r.Left - $w.Left); $x -lt [Math]::Min($picture.Width, $r.Right - $w.Left); $x += 1) {
            $seen[$picture.GetPixel($x, $y).ToArgb()]++
        }
    }
    if ($seen.Count -lt 2) { return 1 }
    $back = Luminance ([System.Drawing.Color]::FromArgb(($seen.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 1).Key))
    $best = 1.0
    foreach ($argb in $seen.Keys) {
        $l = Luminance ([System.Drawing.Color]::FromArgb($argb))
        $best = [Math]::Max($best, ([Math]::Max($l, $back) + 0.05) / ([Math]::Min($l, $back) + 0.05))
    }
    return $best
}
# Every page: a picture, and every control that says something readable.
function CheckPages([string]$name) {
    $weak = @(); $outside = @()
    for ($page = 0; [Look]::Page($page); $page++) {
        Start-Sleep -Milliseconds 500
        $window = [Look]::Settings()
        $picture = Shot $window "look-$name-$page.png"
        foreach ($control in [Look]::Controls($window)) {
            $text = [Look]::Text($control)
            if (-not [Look]::Fits($window, $control)) { $outside += "page $page '$text'" }
            # A slider's text is only for screen readers; what is switched
            # off may be pale.
            if (-not $text -or -not [Look]::Writes($control)) { continue }
            $contrast = Contrast $picture $window $control
            if ($contrast -lt 4.5) { $weak += "page $page '$text' $([Math]::Round($contrast, 1))" }
        }
        $picture.Dispose()
    }
    Report "${name}: everything on $page pages can be read" ($page -gt 5 -and $weak.Count -eq 0) ($weak -join "; ")
    Report "${name}: every page fits into the window" ($outside.Count -eq 0) ($outside -join "; ")
}

# SM_REMOTESESSION: the sandbox's screen is a Remote Desktop connection.
$remote = [Look]::GetSystemMetrics(0x1000) -ne 0
Report "remote: this Windows is used over Remote Desktop" $remote

# The color picker. Control IDs: settings_window.cpp (the tile of the own
# colors 209, the colors 220 to 223), color_picker.cpp.
$hex = 1000; $done = 1001; $automatic = 1002; $field = 1003; $strip = 1004; $quick = 1100
[Look]::Command(1017)
Report "picker: the settings open" (WaitFor { [Look]::Settings() -ne [IntPtr]::Zero })
Start-Sleep -Seconds 1
[Look]::Page(2) | Out-Null
$open = {
    param($index)
    [Look]::Click([Look]::Settings(), 220 + $index, 0.5, 0.5)
    WaitFor { [Look]::Picker() -ne [IntPtr]::Zero }
}
$closed = { WaitFor { [Look]::Picker() -eq [IntPtr]::Zero } }
[Look]::Click([Look]::Settings(), 209, 0.5, 0.5)
Report "picker: the own colors are picked" (WaitFor { (Setting "BarDesign") -eq 9 })
Report "picker: opens" (& $open 0)
Start-Sleep -Milliseconds 500
(Shot ([Look]::Picker()) "look-picker.png").Dispose()
[Look]::Type([Look]::Picker(), $hex, "#7A2")
$before = Setting "BarOwnBackground"
[Look]::Type([Look]::Picker(), $hex, "#7A2B")
Start-Sleep -Milliseconds 300
Report "picker: a half typed color changes nothing" ((Setting "BarOwnBackground") -eq $before) "$before"
[Look]::Type([Look]::Picker(), $hex, "#1E3A2B")
Report "picker: a typed color is stored at once" (WaitFor { (Setting "BarOwnBackground") -eq 0x1E3A2B }) ("{0:X6}" -f (Setting "BarOwnBackground"))
[Look]::Click([Look]::Picker(), $field, 0.98, 0.03)
Report "picker: a click in the field takes its color" (WaitFor { (Setting "BarOwnBackground") -ne 0x1E3A2B }) ("{0:X6}, shown {1}" -f (Setting "BarOwnBackground"), [Look]::Read([Look]::Picker(), $hex))
$green = Setting "BarOwnBackground"
[Look]::Click([Look]::Picker(), $strip, 0.66, 0.5)
Start-Sleep -Milliseconds 300
$blue = Setting "BarOwnBackground"
Report "picker: the strip changes the hue" ($blue -ne $green -and ($blue -band 0xFF) -gt (($blue -shr 8) -band 0xFF)) ("{0:X6}" -f $blue)
[Look]::Key([Look]::Picker(), $field, 0x28)
Start-Sleep -Milliseconds 300
Report "picker: an arrow key darkens" (((Setting "BarOwnBackground") -band 0xFF) -lt ($blue -band 0xFF)) ("{0:X6}" -f (Setting "BarOwnBackground"))
Report "picker: the number follows" ([Look]::Read([Look]::Picker(), $hex).TrimStart("#") -eq ("{0:X6}" -f (Setting "BarOwnBackground")))
[Look]::Type([Look]::Picker(), $hex, "#103050")
Start-Sleep -Milliseconds 300
[Look]::Click([Look]::Picker(), $done, 0.5, 0.5)
Report "picker: Done keeps it" ((& $closed) -and (Setting "BarOwnBackground") -eq 0x103050)
& $open 0 | Out-Null
[Look]::Type([Look]::Picker(), $hex, "#ABCDEF")
Start-Sleep -Milliseconds 300
[Look]::PostMessageW([Look]::Picker(), 0x0111, [IntPtr]2, [IntPtr]::Zero) | Out-Null
Report "picker: Esc takes it back" ((& $closed) -and (WaitFor { (Setting "BarOwnBackground") -eq 0x103050 })) ("{0:X6}" -f (Setting "BarOwnBackground"))
& $open 2 | Out-Null
[Look]::Type([Look]::Picker(), $hex, "#FF9900")
Start-Sleep -Milliseconds 300
[Look]::Click([Look]::Picker(), $done, 0.5, 0.5)
& $closed | Out-Null
& $open 3 | Out-Null
[Look]::Type([Look]::Picker(), $hex, "#CC2200")
Report "picker: the frame has its own color" (WaitFor { (Setting "BarOwnFrame") -eq 0xCC2201 }) ("{0:X6}" -f (Setting "BarOwnFrame"))
[Look]::Click([Look]::Picker(), $automatic, 0.5, 0.5)
Report "picker: and goes back to automatic" (WaitFor { (Setting "BarOwnFrame") -eq 0 }) ("{0:X6}" -f (Setting "BarOwnFrame"))
[Look]::Type([Look]::Picker(), $hex, "#CC2200")
Start-Sleep -Milliseconds 300
[Look]::Click([Look]::Picker(), $done, 0.5, 0.5)
& $closed | Out-Null
(Shot ([Look]::Settings()) "look-own.png").Dispose()

# The two opacity sliders, by Home and End: each its own value.
$background = 138; $words = 143
[Look]::Key([Look]::Settings(), $words, 0x24)
Report "opacity: the words stop at 20 %" (WaitFor { (Setting "BarWordsOpacityPercent") -eq 20 }) "$(Setting "BarWordsOpacityPercent")"
Report "opacity: the background keeps its own" ((Setting "BarOpacityPercent") -eq 100) "$(Setting "BarOpacityPercent")"
[Look]::Key([Look]::Settings(), $background, 0x24)
Report "opacity: the background goes down to 0 %" (WaitFor { (Setting "BarOpacityPercent") -eq 0 }) "$(Setting "BarOpacityPercent")"
(Shot ([Look]::Settings()) "look-opacity.png").Dispose()
[Look]::Key([Look]::Settings(), $words, 0x23)
[Look]::Key([Look]::Settings(), $background, 0x23)
Report "opacity: and back" (WaitFor { (Setting "BarWordsOpacityPercent") -eq 100 -and (Setting "BarOpacityPercent") -eq 100 })

# After a restart of the tray it's still there, and the bar in an app has it.
Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 1
Start-Process -FilePath $Tray
Start-Sleep -Seconds 4
Report "picker: still there after a restart" ((Setting "BarOwnBackground") -eq 0x103050 -and (Setting "BarDesign") -eq 9)

# The bar in Edge (first word of the typing test), as a picture.
function Bar([string]$name) {
    $file = Join-Path $Results "look-bar-$name.png"
    $ErrorActionPreference = "Continue"
    & powershell -NoProfile -ExecutionPolicy Bypass -File "$PSScriptRoot\e2e_typing.ps1" -App edge -Language de -Field textarea `
        -TipDll (Join-Path (Split-Path $Tray) "PredictiveInputTIP.dll") -WorkDir "C:\e2e" -PopupScreenshot $file *> (Join-Path $Results "look-typing-$name.log")
    $failed = @(Select-String -Path (Join-Path $Results "look-typing-$name.log") -Pattern " FAIL ", "^ABORTED:").Count
    $passed = @(Select-String -Path (Join-Path $Results "look-typing-$name.log") -Pattern " PASS ").Count
    Report "${name}: typing works" ($failed -eq 0 -and $passed -gt 50) "$passed passed, $failed failed"
    $seen = @{}
    if (Test-Path $file) {
        $picture = New-Object System.Drawing.Bitmap($file)
        for ($y = 0; $y -lt $picture.Height; $y++) { for ($x = 0; $x -lt $picture.Width; $x++) { $seen["{0:X6}" -f ($picture.GetPixel($x, $y).ToArgb() -band 0xFFFFFF)]++ } }
        $seen["all"] = $picture.Width * $picture.Height
        $picture.Dispose()
    }
    return $seen
}
$out = @(Bar "own")
$out | Where-Object { $_ -is [string] }
$seen = $out | Where-Object { $_ -is [hashtable] }
Report "picker: the bar in an app has the colors" ($seen["103050"] -gt $seen["all"] / 5 -and $seen["FF9900"] -gt $seen["all"] / 20) "$($seen['103050']) and $($seen['FF9900']) of $($seen['all'])"
Report "picker: and the frame's" ($seen["CC2200"] -gt 300) "$($seen['CC2200'])"

# The contrast mode, switched on while the settings are open.
[Look]::Command(1017)
WaitFor { [Look]::Settings() -ne [IntPtr]::Zero } | Out-Null
Start-Sleep -Seconds 1
CheckPages "normal"
[Look]::Contrast($true) | Out-Null
Start-Sleep -Seconds 8
Report "contrast: Windows is dark now" (([Look]::GetSysColor(5) -band 0xFF) -lt 0x40 -and ([Look]::GetSysColor(8) -band 0xFF) -gt 0xC0) ("window {0:X6}, text {1:X6}" -f [Look]::GetSysColor(5), [Look]::GetSysColor(8))
CheckPages "contrast"
[Look]::Page(2) | Out-Null
& $open 0 | Out-Null
Start-Sleep -Milliseconds 500
$picture = Shot ([Look]::Picker()) "look-contrast-picker.png"
$weak = foreach ($id in $hex, $done) { $c = Contrast $picture ([Look]::Picker()) ([Look]::GetDlgItem([Look]::Picker(), $id)); if ($c -lt 4.5) { "$id $c" } }
Report "contrast: the color picker can be read" (-not $weak) "$weak"
[Look]::Click([Look]::Picker(), $done, 0.5, 0.5)
& $closed | Out-Null
[Look]::Page(0) | Out-Null
[Look]::Click([Look]::Settings(), 142, 0.1, 0.5)
$setup = WaitFor { [Look]::Settings() -ne [IntPtr]::Zero -and [Look]::GetDlgItem([Look]::Settings(), 140) -ne [IntPtr]::Zero }
Start-Sleep -Seconds 1
$window = [Look]::Settings()
$picture = Shot $window "look-contrast-setup.png"
$weak = foreach ($control in [Look]::Controls($window)) { $text = [Look]::Text($control); if ($text -and [Look]::Writes($control)) { $c = Contrast $picture $window $control; if ($c -lt 4.5) { "'$text' $([Math]::Round($c, 1))" } } }
Report "contrast: the setup window can be read" ($setup -and -not $weak) ($weak -join "; ")
[Look]::PostMessageW($window, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
Start-Sleep -Seconds 1
$out = @(Bar "contrast")
$out | Where-Object { $_ -is [string] }
$seen = $out | Where-Object { $_ -is [hashtable] }
Report "contrast: the bar keeps the chosen colors" ($seen["103050"] -gt $seen["all"] / 5) "$($seen['103050']) of $($seen['all'])"

# And off again, the window open.
[Look]::Command(1017)
WaitFor { [Look]::Settings() -ne [IntPtr]::Zero } | Out-Null
[Look]::Contrast($false) | Out-Null
Start-Sleep -Seconds 8
CheckPages "normal again"
