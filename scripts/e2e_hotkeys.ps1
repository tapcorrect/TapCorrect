<#
.SYNOPSIS
    Tests the tray app's global shortcuts: Ctrl+Shift+W (switch language)
    and Ctrl+Shift+Q (toggle autocorrect on/off). Presses each one twice,
    so both settings end up exactly as they started.

.DESCRIPTION
    Checks after each press: the setting changed in shared memory (what
    every text service instance reads) and in the registry (what the tray
    restores on its next start), and the on-screen confirmation shows the
    right text and hides itself again.

    Safety: a shortcut that nobody has registered goes to the foreground
    app instead - and Ctrl+Shift+W closes the window in Chrome, Edge or VS
    Code. So before pressing anything, the script tries to register each
    combination itself. If that SUCCEEDS, nobody owns it (the tray app
    didn't get it); the script releases it again and stops without
    pressing anything.
#>
$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "no_mouse.ps1")

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Threading;
using System.Runtime.InteropServices;

public static class PiHotkeys
{
    [StructLayout(LayoutKind.Sequential)]
    struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)]
    struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)]
    struct INPUTUNION { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)]
    struct INPUT { public uint type; public INPUTUNION u; }

    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] static extern uint MapVirtualKeyW(uint code, uint mapType);
    [DllImport("user32.dll", SetLastError = true)] static extern bool RegisterHotKey(IntPtr hwnd, int id, uint mods, uint vk);
    [DllImport("user32.dll")] static extern bool UnregisterHotKey(IntPtr hwnd, int id);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr hwnd, StringBuilder text, int max);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr OpenFileMappingW(uint access, bool inherit, string name);
    [DllImport("kernel32.dll")] static extern IntPtr MapViewOfFile(IntPtr mapping, uint access, uint high, uint low, UIntPtr bytes);
    [DllImport("kernel32.dll")] static extern bool UnmapViewOfFile(IntPtr view);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    const uint MOD_SHIFT = 0x4, MOD_CONTROL = 0x2;
    const int ERROR_HOTKEY_ALREADY_REGISTERED = 1409;

    // True if some process has registered Ctrl+Shift+<vk> (expected: the
    // tray app). Registers it ourselves as a probe and releases it at once.
    public static bool IsOwnedByAnotherProcess(uint vk)
    {
        if (RegisterHotKey(IntPtr.Zero, 0x7F00, MOD_CONTROL | MOD_SHIFT, vk))
        {
            UnregisterHotKey(IntPtr.Zero, 0x7F00);
            return false;
        }
        return Marshal.GetLastWin32Error() == ERROR_HOTKEY_ALREADY_REGISTERED;
    }

    static INPUT Key(ushort vk, bool up)
    {
        INPUT input = new INPUT();
        input.type = 1;
        input.u.ki.wVk = vk;
        input.u.ki.wScan = (ushort)MapVirtualKeyW(vk, 0);
        input.u.ki.dwFlags = up ? 2u : 0u;
        return input;
    }

    public static void PressCtrlShift(ushort vk)
    {
        INPUT[] keys = { Key(0x11, false), Key(0x10, false), Key(vk, false), Key(vk, true), Key(0x10, true), Key(0x11, true) };
        foreach (INPUT k in keys)
        {
            INPUT[] one = { k };
            SendInput(1, one, Marshal.SizeOf(typeof(INPUT)));
            Thread.Sleep(30);
        }
    }

    // The shortcut confirmation window: null if it isn't visible.
    public static string VisibleOsdText()
    {
        IntPtr hwnd = FindWindowW("PredictiveInputOsd", null);
        if (hwnd == IntPtr.Zero || !IsWindowVisible(hwnd)) return null;
        StringBuilder text = new StringBuilder(256);
        GetWindowTextW(hwnd, text, text.Capacity);
        return text.ToString();
    }

    // SharedState in src/common/language_state.cpp: language at offset 0,
    // enabled at offset 4. -1 if the tray app isn't running.
    public static int ReadShared(int offset)
    {
        IntPtr mapping = OpenFileMappingW(0x0004, false, "Local\\PredictiveInputLanguageState");
        if (mapping == IntPtr.Zero) return -1;
        IntPtr view = MapViewOfFile(mapping, 0x0004, 0, 0, new UIntPtr(12));
        int value = -1;
        if (view != IntPtr.Zero) { value = Marshal.ReadInt32(view, offset); UnmapViewOfFile(view); }
        CloseHandle(mapping);
        return value;
    }
}
'@

$results = New-Object System.Collections.Generic.List[object]
function Check([string]$name, $expected, $actual) {
    $ok = ($actual -ceq $expected)
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($ok) { "PASS" } else { "FAIL" }); Expected = "$expected"; Actual = "$actual" })
}
function Registry([string]$name) {
    (Get-ItemProperty -Path "HKCU:\Software\PredictiveInput" -Name $name -ErrorAction SilentlyContinue).$name
}

if ([PiHotkeys]::ReadShared(0) -lt 0) { throw "PredictiveInputTray.exe isn't running - start it first." }
foreach ($key in @(@{ Vk = [uint32][char]'W'; Name = "Ctrl+Shift+W" }, @{ Vk = [uint32][char]'Q'; Name = "Ctrl+Shift+Q" })) {
    if (-not [PiHotkeys]::IsOwnedByAnotherProcess($key.Vk)) {
        throw "$($key.Name) isn't registered by anyone - the tray app didn't get it. Nothing was pressed (it would have gone to the foreground app)."
    }
}

$startLanguage = [PiHotkeys]::ReadShared(0)
$startEnabled = [PiHotkeys]::ReadShared(4)
# The tray speaks German on a German Windows (src/tray/tray_text.h).
$german = (Get-UICulture).TwoLetterISOLanguageName -eq "de"
$languageName = if ($german) { @{ 0 = "Englisch"; 1 = "Deutsch" } } else { @{ 0 = "English"; 1 = "German" } }
$offNote = if ($german) { " (Autokorrektur ist aus)" } else { " (autocorrect is off)" }
$onText = if ($german) { "Autokorrektur an" } else { "Autocorrect on" }
$offText = if ($german) { "Autokorrektur aus" } else { "Autocorrect off" }

# Ctrl+Shift+W twice: switch language, then back.
foreach ($round in 1, 2) {
    $expectedLanguage = if ($round -eq 1) { 1 - $startLanguage } else { $startLanguage }
    $expectedText = $languageName[$expectedLanguage] + $(if ($startEnabled -eq 0) { $offNote } else { "" })
    [PiHotkeys]::PressCtrlShift([uint16][char]'W')
    Start-Sleep -Milliseconds 300
    Check "Ctrl+Shift+W #$round -> language (shared memory)" $expectedLanguage ([PiHotkeys]::ReadShared(0))
    Check "Ctrl+Shift+W #$round -> language (registry)" $expectedLanguage ([int](Registry "Language"))
    Check "Ctrl+Shift+W #$round -> on-screen text" $expectedText ([PiHotkeys]::VisibleOsdText())
    Start-Sleep -Milliseconds 1700
    Check "Ctrl+Shift+W #$round -> confirmation hides again" $null ([PiHotkeys]::VisibleOsdText())
}

# Ctrl+Shift+Q twice: toggle on/off, then back.
foreach ($round in 1, 2) {
    $expectedEnabled = if ($round -eq 1) { 1 - $startEnabled } else { $startEnabled }
    $expectedText = if ($expectedEnabled -eq 1) { $onText } else { $offText }
    [PiHotkeys]::PressCtrlShift([uint16][char]'Q')
    Start-Sleep -Milliseconds 300
    Check "Ctrl+Shift+Q #$round -> enabled (shared memory)" $expectedEnabled ([PiHotkeys]::ReadShared(4))
    Check "Ctrl+Shift+Q #$round -> enabled (registry)" $expectedEnabled ([int](Registry "Enabled"))
    Check "Ctrl+Shift+Q #$round -> on-screen text" $expectedText ([PiHotkeys]::VisibleOsdText())
    Start-Sleep -Milliseconds 1700
}

Check "settings back to how they started (language)" $startLanguage ([PiHotkeys]::ReadShared(0))
Check "settings back to how they started (enabled)" $startEnabled ([PiHotkeys]::ReadShared(4))
$results | Format-Table -AutoSize | Out-String | Write-Host
