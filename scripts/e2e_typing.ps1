<#
.SYNOPSIS
    End-to-end typing test for the text service. Sends real keystrokes into
    a freshly started app and reads the resulting text back via UI
    Automation, so a correction can be verified without a human typing.

.DESCRIPTION
    Keystrokes go through SendInput with virtual-key codes - the same path a
    physical keyboard takes, so TSF and our text service see them exactly
    like real typing (unicode/VK_PACKET injection would bypass that).

    Safety: SendInput types into whatever window has focus, so the script
    checks right before every single keystroke that the test window is
    still in the foreground, and aborts otherwise. Don't touch keyboard or
    mouse while it runs (about 15 seconds).

    The tray app must be running. The script turns the feature on and picks
    the predictor language (-Language) in shared memory for the duration of
    the test only, and restores both afterwards. The one registry change:
    for the exclusion cases, the test app is briefly added to the
    "Excluded apps" list and removed again (skipped if the user excluded
    it themselves).

    Chrome runs as a separate instance with its own throwaway profile, so
    the user's own Chrome windows and tabs are untouched and the test
    instance always loads the current build of the DLL.

.PARAMETER App
    chrome (default), notepad or word. (Not the Win+R Run dialog: a
    classic EDIT control, where the text service doesn't engage at all.)
    - notepad: Windows 11 opens files as a tab in an already-running
      Notepad, which keeps whatever DLL build it loaded at its own start.
    - word: a new Word instance via COM with a blank document, closed
      without saving afterwards. Types "1 " first and uses a name
      capitalization in English ("lucas" -> "Lucas"), because Word's own
      AutoCorrect would otherwise also fix "teh" and capitalize a sentence
      start, masking whether *we* did it.
    The script reports which build the target process actually has loaded
    (following renames into bin\stale\, see build.ps1).
#>
param(
    # edge: Microsoft Edge (Chromium, like Chrome) - what Windows Sandbox
    # has (scripts\e2e_sandbox.ps1).
    [ValidateSet("chrome", "edge", "firefox", "notepad", "word", "marktext")]
    [string]$App = "chrome",

    # Predictor language for the test (en: "teh" -> "the", de: "haus" ->
    # "Haus", es: "tambien" -> "tambien" with its accent, a short suite of
    # its own). Set in shared memory for the test only, restored afterwards.
    [ValidateSet("en", "de", "es")]
    [string]$Language = "en",

    [string]$WorkDir = (Join-Path $env:TEMP "pi_e2e"),

    # Optional: "color,strong" (e.g. "1,1" = blue, strong - indexes in
    # src/common/highlight_colors.h) set in shared memory for the test only.
    [string]$Highlight = "",

    # Optional: a .png path - a screenshot of the suggestion popup while
    # the first test word is typed, to check how it looks.
    [string]$PopupScreenshot = "",

    # Chrome only: test a password, e-mail or URL input instead of the
    # usual text area - fields the text service must stay out of entirely
    # (no popup, nothing corrected; see IsProseField in text_service.cpp).
    # "rich": a plain contenteditable editor with paragraphs. "prosemirror":
    # a TipTap/ProseMirror editor (loaded from jsDelivr), where a stale
    # range once kept the first letter of a correction ("ggewechselt").
    # "atlaskit": Atlassian's comment editor (Jira, Confluence), a ProseMirror
    # editor with many plugins of its own, built by tools\e2e\atlaskit\build.ps1.
    # "input": a one-line text field; "react": the same, its text written back
    # by React after every change (a title field on GitHub). Both a short
    # suite of their own, with a file dialog opened from the page. "brake": a
    # text area where our calls are made slow until the emergency
    # brake (src/tip/brake.h) steps in, and what happens after its pause.
    [ValidateSet("textarea", "rich", "prosemirror", "atlaskit", "slate", "lexical", "quill", "input", "react", "brake", "password", "email", "url", "speech")]
    [string]$Field = "textarea",

    # The text service DLL that counts as the current build (default: this
    # repo's build\bin). The sandbox run installs it elsewhere.
    [string]$TipDll = "",

    # -App marktext: the MarkText executable (an Electron app with the Muya
    # editor, opened on a .md file). The sandbox copies the repo's
    # build\marktext to C:\marktext (sandbox_inside.ps1).
    [string]$MarkTextExe = "C:\marktext\marktext.exe",

    # -App firefox: the Firefox executable. The sandbox copies the repo's
    # build\firefox (the host's installation folder) to C:\firefox; on a
    # real desktop the installed one.
    [string]$FirefoxExe = ""
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "no_mouse.ps1")
$repoRoot = Split-Path -Parent $PSScriptRoot
$tipDll = if ($TipDll) { $TipDll } else { Join-Path $repoRoot "build\bin\PredictiveInputTIP.dll" }
$isBrowser = $App -eq "chrome" -or $App -eq "edge" -or $App -eq "firefox"

Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Threading;
using System.Runtime.InteropServices;

public static class PiE2E
{
    [StructLayout(LayoutKind.Sequential)]
    struct MOUSEINPUT { public int dx; public int dy; public uint mouseData; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Sequential)]
    struct KEYBDINPUT { public ushort wVk; public ushort wScan; public uint dwFlags; public uint time; public IntPtr dwExtraInfo; }
    [StructLayout(LayoutKind.Explicit)]
    struct INPUTUNION { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }
    [StructLayout(LayoutKind.Sequential)]
    struct INPUT { public uint type; public INPUTUNION u; }

    const uint INPUT_KEYBOARD = 1, KEYEVENTF_KEYUP = 2;

    [DllImport("user32.dll", SetLastError = true)] static extern uint SendInput(uint n, INPUT[] inputs, int size);
    [DllImport("user32.dll")] static extern uint MapVirtualKeyW(uint code, uint mapType);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] static extern IntPtr SendMessageW(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    delegate bool EnumProc(IntPtr hwnd, IntPtr lParam);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc proc, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr hwnd, StringBuilder text, int max);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr hwnd, StringBuilder name, int max);

    [DllImport("kernel32.dll")] static extern IntPtr OpenProcess(uint access, bool inherit, int pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string title);

    // The tray's on-screen sentence, null while none shows.
    public static string OsdText()
    {
        IntPtr hwnd = FindWindowW("PredictiveInputOsd", null);
        return hwnd != IntPtr.Zero && IsWindowVisible(hwnd) ? WindowTitle(hwnd) : null;
    }

    public static RECT OsdRect()
    {
        RECT r = new RECT();
        GetWindowRect(FindWindowW("PredictiveInputOsd", null), out r);
        return r;
    }
    [DllImport("psapi.dll", CharSet = CharSet.Unicode)] static extern uint GetMappedFileNameW(IntPtr process, IntPtr address, StringBuilder name, uint size);

    // The file a loaded module is *currently* mapped from. Unlike the
    // loader's recorded path (Process.Modules), this follows renames - so
    // a DLL that build.ps1 moved into bin\stale\ shows up as stale here.
    public static string GetMappedPath(int pid, IntPtr moduleBase)
    {
        IntPtr process = OpenProcess(0x0410, false, pid); // QUERY_INFORMATION | VM_READ
        if (process == IntPtr.Zero) return null;
        StringBuilder name = new StringBuilder(1024);
        uint len = GetMappedFileNameW(process, moduleBase, name, (uint)name.Capacity);
        CloseHandle(process);
        return len > 0 ? name.ToString() : null;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)] static extern IntPtr OpenFileMappingW(uint access, bool inherit, string name);
    [DllImport("kernel32.dll")] static extern IntPtr MapViewOfFile(IntPtr mapping, uint access, uint high, uint low, UIntPtr bytes);
    [DllImport("kernel32.dll")] static extern bool UnmapViewOfFile(IntPtr view);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);

    public static IntPtr Target = IntPtr.Zero;

    // Who took the foreground, for the abort message.
    static string Describe(IntPtr hwnd)
    {
        if (hwnd == IntPtr.Zero) return "no window";
        StringBuilder title = new StringBuilder(256), cls = new StringBuilder(256);
        GetWindowTextW(hwnd, title, title.Capacity);
        GetClassNameW(hwnd, cls, cls.Capacity);
        uint pid;
        GetWindowThreadProcessId(hwnd, out pid);
        string process = "?";
        try { process = System.Diagnostics.Process.GetProcessById((int)pid).ProcessName; } catch { }
        return "'" + title + "' (class " + cls + ", process " + process + ")";
    }

    static void Send(INPUT input)
    {
        IntPtr foreground = GetForegroundWindow();
        if (Target == IntPtr.Zero || foreground != Target)
            throw new InvalidOperationException("Test window lost focus to " + Describe(foreground) + " - aborted before typing anywhere else.");
        INPUT[] batch = { input };
        if (SendInput(1, batch, Marshal.SizeOf(typeof(INPUT))) != 1)
            throw new InvalidOperationException("SendInput failed: " + Marshal.GetLastWin32Error());
    }

    static INPUT Key(ushort vk, bool up)
    {
        INPUT input = new INPUT();
        input.type = INPUT_KEYBOARD;
        input.u.ki.wVk = vk;
        input.u.ki.wScan = (ushort)MapVirtualKeyW(vk, 0);
        input.u.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (Extended ? 1u : 0u);
        return input;
    }

    // The arrow keys' own block, not the ones on the number pad: a screen
    // reader tells them apart.
    public static bool Extended = false;

    // How long a key is held and the pause after it: a fast typist's pace
    // inside a word, 60 ms a key.
    // The "fast typing" cases go to 20 ms, where keys arrive before slower
    // apps have reported the text typed just before them.
    public static int HoldMs = 20;
    public static int GapMs = 40;

    public static void Tap(ushort vk)
    {
        Send(Key(vk, false));
        Thread.Sleep(HoldMs);
        Send(Key(vk, true));
        Thread.Sleep(GapMs);
    }

    public static void Hold(ushort vk, int ms)
    {
        Send(Key(vk, false));
        Thread.Sleep(ms);
        Send(Key(vk, true));
        Thread.Sleep(GapMs);
    }

    public static void Chord(ushort modifier, ushort vk)
    {
        Send(Key(modifier, false));
        Thread.Sleep(25);
        Tap(vk);
        Send(Key(modifier, true));
        Thread.Sleep(80);
    }

    // Characters sent as text, not as keys (VK_PACKET, KEYEVENTF_UNICODE):
    // how remote-control apps (RustDesk from a phone) and on-screen
    // keyboards type.
    public static void TypePackets(string text)
    {
        foreach (char c in text)
        {
            foreach (bool up in new[] { false, true })
            {
                INPUT input = new INPUT();
                input.type = INPUT_KEYBOARD;
                input.u.ki.wVk = 0;
                input.u.ki.wScan = c;
                input.u.ki.dwFlags = 0x0004 | (up ? KEYEVENTF_KEYUP : 0u); // KEYEVENTF_UNICODE
                Send(input);
                Thread.Sleep(up ? GapMs : HoldMs);
            }
        }
    }

    public static void TypeWord(string word)
    {
        foreach (char c in word.ToUpperInvariant())
            Tap((ushort)c);
    }

    // Rollover, as fast typists do it: each key goes down before the one
    // before it comes up - two keys held at once, a new one every stepMs.
    // (A doubled letter can't be rolled: that key comes up first.) Letters,
    // digits and spaces only.
    public static void TypeRolled(string text, int stepMs)
    {
        ushort held = 0;
        foreach (char c in text.ToUpperInvariant())
        {
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' '))
                throw new ArgumentException("TypeRolled can't type '" + c + "'");
            ushort vk = (ushort)c;
            if (held == vk) { Send(Key(held, true)); held = 0; }
            Send(Key(vk, false));
            if (held != 0) Send(Key(held, true));
            held = vk;
            Thread.Sleep(stepMs);
        }
        if (held != 0) { Send(Key(held, true)); Thread.Sleep(stepMs); }
    }

    [DllImport("user32.dll")] static extern short VkKeyScanExW(char ch, IntPtr layout);
    [DllImport("user32.dll")] static extern IntPtr GetKeyboardLayout(uint threadId);

    // The test window's UI thread, for its keyboard layout.
    public static uint TargetThread = 0;

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr LoadKeyboardLayoutW(string id, uint flags);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr hwnd, uint message, IntPtr w, IntPtr l);

    // Puts a window on another keyboard layout ("00000419": Russian), as the
    // taskbar's menu does; null goes back to the one it had. Whether it's
    // there. In Windows Sandbox only: it adds the layout to the session.
    static IntPtr LayoutBefore = IntPtr.Zero;
    public static bool SwitchLayout(IntPtr hwnd, string id)
    {
        if (Environment.UserName != "WDAGUtilityAccount") throw new InvalidOperationException("SwitchLayout is for the sandbox");
        if (LayoutBefore == IntPtr.Zero) LayoutBefore = GetKeyboardLayout(TargetThread);
        IntPtr layout = id == null ? LayoutBefore : LoadKeyboardLayoutW(id, 0x80); // KLF_NOTELLSHELL
        PostMessageW(hwnd, 0x0050, IntPtr.Zero, layout); // WM_INPUTLANGCHANGEREQUEST
        for (int i = 0; i < 50 && GetKeyboardLayout(TargetThread) != layout; i++) Thread.Sleep(100);
        return layout != IntPtr.Zero && GetKeyboardLayout(TargetThread) == layout;
    }

    // Whether the test window types on a German keyboard layout (de-DE).
    public static bool IsGermanLayout()
    {
        return ((long)GetKeyboardLayout(TargetThread) & 0xFFFF) == 0x0407;
    }

    // Letters, digits, '.' and ' ' map to one unshifted key on both US and
    // German layouts. The apostrophe, ", ! ? ; :", double quotes and ")"
    // don't (US: "'" is its own key; German: Shift+#), so they're looked up
    // in the test window's own layout.
    public static void TypeText(string text)
    {
        foreach (char c in text.ToUpperInvariant())
        {
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ') Tap((ushort)c);
            else if (c == '.') Tap(0xBE); // VK_OEM_PERIOD
            else if ("',!?;:\")".IndexOf(c) >= 0)
            {
                short key = VkKeyScanExW(c, GetKeyboardLayout(TargetThread));
                if (key == -1) throw new ArgumentException("The keyboard layout has no '" + c + "' key");
                ushort vk = (ushort)(key & 0xFF);
                int shiftState = (key >> 8) & 0xFF;
                if (shiftState == 0) Tap(vk);
                else if (shiftState == 1) Chord(0x10, vk); // VK_SHIFT
                else throw new ArgumentException("'" + c + "' needs more than Shift on this layout");
            }
            else throw new ArgumentException("TypeText can't type '" + c + "'");
        }
    }

    // A left click as messages to the window itself, at this point in it.
    // Never the real way (SetCursorPos, SendInput): Windows Sandbox moves
    // the pointer of the PC it runs on along with its own.
    [DllImport("user32.dll", EntryPoint = "PostMessageW")] static extern bool PostClickMessage(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);
    static void ClickAt(IntPtr hwnd, int x, int y)
    {
        IntPtr at = (IntPtr)((y << 16) | (x & 0xFFFF));
        PostClickMessage(hwnd, 0x0201, (IntPtr)1, at); // WM_LBUTTONDOWN
        PostClickMessage(hwnd, 0x0202, IntPtr.Zero, at); // WM_LBUTTONUP
    }

    // Windows only lets a process take the foreground if it produced the
    // most recent input event; letting go of a key code no key has
    // (0xE8, unassigned) satisfies that without typing anything.
    public static bool Focus(IntPtr hwnd)
    {
        INPUT nudge = new INPUT();
        nudge.type = INPUT_KEYBOARD;
        nudge.u.ki.wVk = 0xE8;
        nudge.u.ki.dwFlags = KEYEVENTF_KEYUP;
        INPUT[] batch = { nudge };
        SendInput(1, batch, Marshal.SizeOf(typeof(INPUT)));
        SetForegroundWindow(hwnd);
        Thread.Sleep(300);
        return GetForegroundWindow() == hwnd;
    }

    public static string WindowTitle(IntPtr hwnd)
    {
        StringBuilder title = new StringBuilder(1024);
        GetWindowTextW(hwnd, title, title.Capacity);
        return title.ToString();
    }


    // Presses a dialog's Cancel button (WM_COMMAND, IDCANCEL).
    public static void Cancel(IntPtr dialog) { SendMessageW(dialog, 0x0111, (IntPtr)2, IntPtr.Zero); }

    public static string ClassOf(IntPtr hwnd)
    {
        StringBuilder cls = new StringBuilder(256);
        GetClassNameW(hwnd, cls, cls.Capacity);
        return cls.ToString();
    }

    [StructLayout(LayoutKind.Sequential)]
    struct GUITHREADINFO { public int cbSize; public int flags; public IntPtr hwndActive, hwndFocus, hwndCapture, hwndMenuOwner, hwndMoveSize, hwndCaret; public RECT rcCaret; }
    [DllImport("user32.dll")] static extern bool GetGUIThreadInfo(uint thread, ref GUITHREADINFO info);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")] static extern IntPtr SendMessageText(IntPtr hwnd, uint msg, IntPtr w, StringBuilder text);

    // The control with the focus in the target window, or zero.
    public static IntPtr FocusedControl()
    {
        GUITHREADINFO info = new GUITHREADINFO();
        info.cbSize = Marshal.SizeOf(typeof(GUITHREADINFO));
        return GetGUIThreadInfo(TargetThread, ref info) ? info.hwndFocus : IntPtr.Zero;
    }

    public static string FocusedControlText()
    {
        IntPtr focus = FocusedControl();
        if (focus == IntPtr.Zero) return "";
        StringBuilder text = new StringBuilder(512);
        SendMessageText(focus, 0x000D, (IntPtr)text.Capacity, text); // WM_GETTEXT
        return text.ToString();
    }

    public static IntPtr FindWindowByTitle(string fragment)
    {
        IntPtr found = IntPtr.Zero;
        EnumWindows((hwnd, l) =>
        {
            StringBuilder title = new StringBuilder(512);
            GetWindowTextW(hwnd, title, title.Capacity);
            if (IsWindowVisible(hwnd) && title.ToString().Contains(fragment)) { found = hwnd; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr hwnd, out RECT rect);

    // Screen rectangle of the target's visible suggestion popup, or an
    // empty one.
    public static RECT PopupRect(uint pid)
    {
        RECT result = new RECT();
        EnumWindows((hwnd, l) =>
        {
            StringBuilder cls = new StringBuilder(256);
            GetClassNameW(hwnd, cls, cls.Capacity);
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == pid && cls.ToString() == "PredictiveInputCandidateWindow" && IsWindowVisible(hwnd))
            {
                GetWindowRect(hwnd, out result);
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return result;
    }

    // The target's visible suggestion popup, or zero.
    public static IntPtr PopupWindow(uint pid)
    {
        IntPtr found = IntPtr.Zero;
        EnumWindows((hwnd, l) =>
        {
            StringBuilder cls = new StringBuilder(256);
            GetClassNameW(hwnd, cls, cls.Capacity);
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == pid && cls.ToString() == "PredictiveInputCandidateWindow" && IsWindowVisible(hwnd)) { found = hwnd; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    // Clicks segment index (0 left, 1 middle, 2 right) of the popup. Where
    // the segment is comes from the window itself (CandidateWindow's
    // kSegmentQuery, WM_APP + 0x51: its left and right client x, packed),
    // so the click lands at any DPI and text width. False without a popup
    // or such a segment.
    public static bool ClickPopup(uint pid, int index)
    {
        IntPtr hwnd = PopupWindow(pid);
        if (hwnd == IntPtr.Zero) return false;
        long packed = SendMessageW(hwnd, 0x8000 + 0x51, (IntPtr)index, IntPtr.Zero).ToInt64();
        int left = (short)(packed & 0xFFFF), right = (short)((packed >> 16) & 0xFFFF);
        if (right <= left) return false;
        RECT r;
        GetWindowRect(hwnd, out r);
        ClickAt(hwnd, (left + right) / 2, (r.Bottom - r.Top) / 2);
        return true;
    }

    public static bool IsPopupVisible(uint pid)
    {
        bool visible = false;
        EnumWindows((hwnd, l) =>
        {
            StringBuilder cls = new StringBuilder(256);
            GetClassNameW(hwnd, cls, cls.Capacity);
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == pid && cls.ToString() == "PredictiveInputCandidateWindow" && IsWindowVisible(hwnd)) { visible = true; return false; }
            return true;
        }, IntPtr.Zero);
        return visible;
    }

    // Watches the bar while somebody types on: how often it was gone in
    // between, and for how long at most. A thread of its own, since a gap
    // can be over within a few milliseconds.
    static volatile bool watchPopup;
    static System.Threading.Thread popupWatcher;
    static int popupGaps;
    static double longestPopupGap;
    public static bool WatchPopup(uint pid)
    {
        IntPtr hwnd = PopupWindow(pid);
        if (hwnd == IntPtr.Zero) return false;
        popupGaps = 0; longestPopupGap = 0; watchPopup = true;
        popupWatcher = new System.Threading.Thread(() =>
        {
            var clock = new System.Diagnostics.Stopwatch();
            while (watchPopup)
            {
                bool visible = IsWindowVisible(hwnd);
                if (!visible && !clock.IsRunning) { popupGaps++; clock.Restart(); }
                if (clock.IsRunning) longestPopupGap = Math.Max(longestPopupGap, clock.Elapsed.TotalMilliseconds);
                if (visible && clock.IsRunning) clock.Reset();
                System.Threading.Thread.Yield();
            }
        });
        popupWatcher.Start();
        return true;
    }
    public static string PopupGaps()
    {
        watchPopup = false;
        if (popupWatcher != null) popupWatcher.Join();
        popupWatcher = null;
        return popupGaps == 0 ? "stayed" : popupGaps + " times gone, " + Math.Round(longestPopupGap) + " ms at most";
    }

    // SharedState in src/common/language_state.cpp: LONG language (offset
    // 0), LONG enabled (offset 4), LONG showPopup (offset 8), LONG
    // exclusionsVersion (offset 12), LONG highlightColor (16), LONG
    // highlightStrong (20), LONG learnedWordsVersion (24), LONG diagnostics
    // (28), ... LONG expandShortcuts (48). Writes one field and returns its
    // previous value, or -1 if the tray app isn't running (no mapping to
    // write to) or is an older build without the field.
    public static int SetSharedField(int offset, int value)
    {
        IntPtr mapping = OpenFileMappingW(0x0006, false, "Local\\PredictiveInputLanguageState");
        if (mapping == IntPtr.Zero) return -1;
        // An older tray's section is smaller: a view past its end fails.
        IntPtr view = MapViewOfFile(mapping, 0x0006, 0, 0, new UIntPtr(104));
        if (view == IntPtr.Zero && offset + 4 <= 32) view = MapViewOfFile(mapping, 0x0006, 0, 0, new UIntPtr(32));
        int previous = -1;
        if (view != IntPtr.Zero)
        {
            previous = Marshal.ReadInt32(view, offset);
            Marshal.WriteInt32(view, offset, value);
            UnmapViewOfFile(view);
        }
        CloseHandle(mapping);
        return previous;
    }

    // Whether the tray publishes the exclusion list (src/common/
    // app_exclusions.cpp); an older tray doesn't.
    public static bool TrayPublishesExclusions()
    {
        IntPtr mapping = OpenFileMappingW(0x0004, false, "Local\\PredictiveInputExcludedApps");
        if (mapping == IntPtr.Zero) return false;
        CloseHandle(mapping);
        return true;
    }
}
'@

function Get-FocusedText {
    $element = [System.Windows.Automation.AutomationElement]::FocusedElement
    if ($null -eq $element) { return $null }
    $pattern = $null
    if ($element.TryGetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern, [ref]$pattern)) {
        return $pattern.Current.Value
    }
    if ($element.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern, [ref]$pattern)) {
        return $pattern.DocumentRange.GetText(-1)
    }
    return $null
}

function Show([string]$text) {
    if ($null -eq $text) { return "<unreadable>" }
    return "'" + ($text -replace "`r", "\r" -replace "`n", "\n") + "'"
}


$results = New-Object System.Collections.Generic.List[object]
# Reads the test field: UI Automation for most apps, Word's own object
# model for Word (exact, and immune to accessibility-tree lag).
$script:ReadText = { Get-FocusedText }

# How long a check waits for its text, in steps of 50 ms. In Firefox a word
# typed while the page was behind is corrected once it has caught up, up to
# 5 s after its key: a check there has to wait that long before it says no.
$script:CheckPolls = if ($App -eq "firefox") { 130 } else { 40 }

# Polls the field for up to ~2 s (longer in Firefox, see above) instead of
# reading once: Chrome's accessibility tree can lag a moment behind the
# actual edit (seen as an empty read right after a correction that
# demonstrably happened). Reports the last value read on failure.
function Check([string]$name, [string]$expected) {
    $actual = $null
    for ($i = 0; $i -lt $script:CheckPolls; $i++) {
        $actual = & $script:ReadText
        if ($actual -ceq $expected) { break }
        Start-Sleep -Milliseconds 50
    }
    $ok = ($actual -ceq $expected)   # -ceq: case matters - this tests capitalization
    if (-not $ok -and $script:ReadLog) { Write-Host "    events before '$name': $(& $script:ReadLog)" }
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($ok) { "PASS" } else { "FAIL" }); Expected = (Show $expected); Actual = (Show $actual); Polls = $i + 1 })
}

# The same, passing on any of several texts - where an editor's timing
# allows more than one right outcome (see "mark goes in" below).
function Check-Any([string]$name, [string[]]$accepted, [int]$polls = $script:CheckPolls) {
    $actual = $null
    for ($i = 0; $i -lt $polls; $i++) {
        $actual = & $script:ReadText
        if ($accepted -ccontains $actual) { break }
        Start-Sleep -Milliseconds 50
    }
    $ok = ($accepted -ccontains $actual)
    if (-not $ok -and $script:ReadLog) { Write-Host "    events before '$name': $(& $script:ReadLog)" }
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($ok) { "PASS" } else { "FAIL" });
        Expected = (($accepted | ForEach-Object { Show $_ }) -join " or "); Actual = (Show $actual); Polls = $i + 1 })
}

# Polls like Check: the bar follows the app's report of its text, and that
# can come a moment after the text itself is on the page (a browser that
# hung over the keys reported the page's own "eh" 50 ms after the field
# showed it).
function Check-PopupHidden([string]$name) {
    $shown = $true
    for ($i = 0; $i -lt 40; $i++) {
        $shown = [PiE2E]::IsPopupVisible($targetPid)
        if (-not $shown) { break }
        Start-Sleep -Milliseconds 50
    }
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($shown) { "FAIL" } else { "PASS" });
        Expected = "hidden"; Actual = $(if ($shown) { "visible" } else { "hidden" }); Polls = [Math]::Min($i + 1, 40) })
}

function Check-PopupShown([string]$name) {
    $shown = [PiE2E]::IsPopupVisible($targetPid)
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($shown) { "PASS" } else { "FAIL" });
        Expected = "visible"; Actual = $(if ($shown) { "visible" } else { "hidden" }); Polls = 1 })
}

# The count Check-Kept reads, once (no waiting).
function Get-Kept([string]$word) {
    $kept = 0
    if (Test-Path $learnedPath) {
        foreach ($line in [IO.File]::ReadAllLines($learnedPath, [Text.Encoding]::UTF8)) {
            if ($line -ceq $word) { $kept++ }
            elseif ($line -ceq "-$word" -and $kept -gt 0) { $kept-- }
        }
    }
    return $kept
}

# How often the learned-words file has word kept (exact casing): one line
# each time, a "-word" line takes one back (src/prediction/learned_words.h).
# Polls: the text service writes the file on a thread of its own, a moment
# after the key (BackgroundWriter).
function Check-Kept([string]$name, [string]$word, [int]$expected) {
    # "Nothing kept" can't wait for a line to come: a moment for a late one.
    if ($expected -eq 0) { Start-Sleep -Milliseconds 300 }
    $kept = 0
    for ($i = 0; $i -lt 20; $i++) {
        $kept = 0
        if (Test-Path $learnedPath) {
            foreach ($line in [IO.File]::ReadAllLines($learnedPath, [Text.Encoding]::UTF8)) {
                if ($line -ceq $word) { $kept++ }
                elseif ($line -ceq "-$word" -and $kept -gt 0) { $kept-- }
            }
        }
        if ($kept -eq $expected) { break }
        Start-Sleep -Milliseconds 50
    }
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($kept -eq $expected) { "PASS" } else { "FAIL" });
        Expected = "kept $expected"; Actual = "kept $kept"; Polls = $i + 1 })
}

# Instead of a fixed pause after a key: waits until the field's text and
# whether the bar shows have stayed the same for a few reads (at least
# 150 ms in all), at most $max ms - the pause it replaces. Most keys settle
# in a fraction of that.
# An app that hangs for a moment looks settled too, before it has handled the
# key. So where no Check follows that waits for the text, $until names it: the
# field has to show it first (a few seconds at most, the checks then say
# what's wrong).
function Settle([int]$max, [string]$until) {
    for ($i = 0; $until -and $i -lt 60 -and "$(& $script:ReadText)" -cne $until; $i++) { Start-Sleep -Milliseconds 50 }
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $last = $null
    $stable = 0
    while ($clock.ElapsedMilliseconds -lt $max) {
        Start-Sleep -Milliseconds 40
        $state = "$(& $script:ReadText)|$([PiE2E]::IsPopupVisible($targetPid))"
        if ($state -ceq $last) { $stable++ } else { $stable = 0; $last = $state }
        if ($stable -ge 3 -and $clock.ElapsedMilliseconds -ge 150) { return }
    }
}

# The diagnostics file (src/common/diagnostics.h) got a line with these
# tab-separated fields, in this order, since the test turned recording on:
# "correct", the typed word and its correction, say. Polls like Check: the
# text service writes the line inside the edit that made it. $after: only
# lines behind that many (Count-Recorded), for a line the file may have had
# before.
function Check-Recorded([string]$name, [string[]]$fields, [int]$after = $diagnosticsLinesBefore) {
    $expected = $fields -join "`t"
    $found = $null
    for ($i = 0; $i -lt 10; $i++) {
        if (Test-Path $diagnosticsPath) {
            $lines = [IO.File]::ReadAllLines($diagnosticsPath, [Text.Encoding]::UTF8) | Select-Object -Skip $after
            $found = $lines | Where-Object { $_ -clike "*`t$expected*" } | Select-Object -First 1
            if ($found) { break }
        }
        Start-Sleep -Milliseconds 200
    }
    # Failed: the new lines' event and fields (not time, version, app,
    # language), so the log says what was recorded instead.
    $recorded = @($lines | ForEach-Object { ($_.Split("`t") | Select-Object -Skip 4) -join " " }) -join " | "
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($found) { "PASS" } else { "FAIL" });
        Expected = "a line with " + (Show $expected); Actual = $(if ($found) { Show $found } else { "none of " + @($lines).Count + " new lines: " + $recorded }); Polls = $i + 1 })
}

# How many lines the diagnostics file has right now (0 if there's none).
function Count-Recorded {
    if (Test-Path $diagnosticsPath) { return @([IO.File]::ReadAllLines($diagnosticsPath)).Count }
    return 0
}

# No line was added since the count $before was taken.
function Check-NothingRecorded([string]$name, [int]$before) {
    $now = Count-Recorded
    $results.Add([pscustomobject]@{ Case = $name; Result = $(if ($now -eq $before) { "PASS" } else { "FAIL" });
        Expected = "no new line"; Actual = "$($now - $before) new line(s)"; Polls = 1 })
}

function Clear-Field {
    [PiE2E]::Chord(0x11, 0x41); [PiE2E]::Tap(0x2E)   # Ctrl+A, Delete
}

# Test word per predictor language: 0 = English, 1 = German. Word gets a
# prefix so the test word isn't at a sentence start, and, in English, a
# name capitalization instead of "teh" - see the -App help above. The
# prefix is a digit, not a word: Word would capitalize a first *word*
# itself ("und" -> "Und"), and digits are too short for us to touch.
$languageValue = if ($Language -eq "de") { 1 } elseif ($Language -eq "es") { 2 } else { 0 }
if ($languageValue -eq 1) { $word = "haus"; $corrected = "Haus" }
else { $word = "teh"; $corrected = "the" }
$prefixWord = "1"
$prefix = ""
if ($App -eq "word") {
    $prefix = "$prefixWord "
    if ($languageValue -eq 0) { $word = "lucas"; $corrected = "Lucas" }
}

New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
# One marker per app: the test window is found by this title fragment, and
# a Notepad tab left open from an earlier run must never match the Chrome
# test (see the process check below too).
$marker = "pi_e2e_$App"
$expectedProcess = @{ chrome = "chrome"; edge = "msedge"; firefox = "firefox"; notepad = "Notepad"; word = "WINWORD"; marktext = "marktext" }[$App]

$previousEnabled = [PiE2E]::SetSharedField(4, 1)
if ($previousEnabled -lt 0) { throw "PredictiveInputTray.exe isn't running, or is an older build - (re)start it first." }
$previousLanguage = [PiE2E]::SetSharedField(0, $languageValue)
# The languages written (offset 52, a bit per language: English 1, German 2,
# Spanish 4): all three for the Spanish suite, so it also detects Spanish
# typed with the tray on German; else English and German, whatever a fresh
# installation found on this PC.
$previousLanguages = [PiE2E]::SetSharedField(52, $(if ($Language -eq "es") { 7 } else { 3 }))
$previousHighlight = $null
if ($Highlight) {
    $parts = $Highlight.Split(",")
    $previousHighlight = @([PiE2E]::SetSharedField(16, [int]$parts[0]), [PiE2E]::SetSharedField(20, [int]$parts[1]))
}

# Learned words: the test teaches its test word, then puts the existing
# file back exactly as it was.
$learnedPath = Join-Path $env:LOCALAPPDATA "PredictiveInput\learned_words.txt"
$learnedBackup = $null
if (Test-Path $learnedPath) { $learnedBackup = [IO.File]::ReadAllBytes($learnedPath) }
$script:restoreLearned = {
    # Emptied rather than deleted: the file must stay (only the tray creates
    # it - learned_words_file.h). The tray sees the change and tells every
    # app to re-read it.
    if ($null -ne $learnedBackup) { [IO.File]::WriteAllBytes($learnedPath, $learnedBackup) }
    elseif (Test-Path $learnedPath) { [IO.File]::WriteAllBytes($learnedPath, [byte[]]@()) }
}

# Shortcuts (src/prediction/text_shortcuts.h): turned on for their case,
# with the user's own file replaced by a test shortcut; both put back.
$shortcutsPath = Join-Path $env:LOCALAPPDATA "PredictiveInput\shortcuts.txt"
$shortcutsBackup = $null
if (Test-Path $shortcutsPath) { $shortcutsBackup = [IO.File]::ReadAllBytes($shortcutsPath) }
$previousShortcuts = -1
$script:restoreShortcuts = {
    if ($previousShortcuts -ge 0) { [void][PiE2E]::SetSharedField(48, $previousShortcuts) }
    if ($null -ne $shortcutsBackup) { [IO.File]::WriteAllBytes($shortcutsPath, $shortcutsBackup) }
    elseif (Test-Path $shortcutsPath) { Remove-Item $shortcutsPath -Force -ErrorAction SilentlyContinue }
}

# Diagnostics (src/common/diagnostics.h), in the diagnostics build only -
# the tray of the other build publishes -1 for the field, and so does one
# built before it existed: then the diagnostics cases are left out.
# Recording is turned on for the run, so the correction and its undo can
# be checked in the file; the original switch is put back afterwards.
# The file is created here if the tray hasn't (only an unpackaged process
# may - this script is one).
$diagnosticsPath = Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log"
$previousDiagnostics = [PiE2E]::SetSharedField(28, 1)
$diagnosticsBuild = $previousDiagnostics -ge 0
$diagnosticsExisted = Test-Path $diagnosticsPath
$diagnosticsLinesBefore = 0
if ($diagnosticsBuild) {
    if (-not $diagnosticsExisted) { New-Item -ItemType File -Force -Path $diagnosticsPath | Out-Null }
    $diagnosticsLinesBefore = @([IO.File]::ReadAllLines($diagnosticsPath)).Count
}
$script:restoreDiagnostics = {
    [void][PiE2E]::SetSharedField(28, $previousDiagnostics)
    if ($diagnosticsBuild -and -not $diagnosticsExisted) { Remove-Item -LiteralPath $diagnosticsPath -Force -ErrorAction SilentlyContinue }
}

$wordApp = $null
$wordDoc = $null
try {
    $hwnd = [IntPtr]::Zero
    if ($isBrowser) {
        $browserExe = @{ chrome = "chrome.exe"; edge = "msedge.exe"; firefox = "firefox.exe" }[$App]
        $chrome = (Get-ItemProperty "HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\$browserExe" -ErrorAction SilentlyContinue).'(default)'
        if (-not $chrome) { $chrome = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\$browserExe" -ErrorAction SilentlyContinue).'(default)' }
        if (-not $chrome -and $App -eq "chrome") { $chrome = Join-Path $env:LOCALAPPDATA "Google\Chrome\Application\chrome.exe" }
        if (-not $chrome -and $App -eq "edge") { $chrome = Join-Path ${env:ProgramFiles(x86)} "Microsoft\Edge\Application\msedge.exe" }
        if ($App -eq "firefox") {
            $chrome = if ($FirefoxExe) { $FirefoxExe } elseif (Test-Path "C:\firefox\firefox.exe") { "C:\firefox\firefox.exe" } elseif ($chrome) { $chrome } else { Join-Path $env:ProgramFiles "Mozilla Firefox\firefox.exe" }
        }
        $page = Join-Path $WorkDir "$marker.html"
        # F8 puts in the rest of the test word the way an app's own
        # autocomplete does (accepted with Tab): text that arrives without
        # being typed.
        $rest = $word.Substring(1)
        $autocomplete = "<script>document.addEventListener('keydown',function(ev){if(ev.key==='F8'){ev.preventDefault();document.execCommand('insertText',false,'$rest');}});</script>"
        # Leaving a page in a web app (Next.js and the like): the field goes
        # and the next page appears, with nothing loaded. F2 starts the next
        # step, three seconds later so a word can be typed before it: the
        # field loses the focus, a new field twice, then no field. Enter in
        # such a new field does the same as a form would.
        $navigation = "<script>var steps=[function(){document.activeElement.blur();},function(){go(true);},function(){go(true);},function(){go(false);}];" +
            "document.addEventListener('keydown',function(ev){if(ev.key==='F2'){ev.preventDefault();var s=steps.shift();if(s)setTimeout(s,3000);}},true);" +
            "function go(field){document.querySelectorAll('textarea,[contenteditable]').forEach(function(x){x.remove();});" +
            "if(field){var t=document.createElement('textarea');t.addEventListener('keydown',function(ev){if(ev.key==='Enter'){ev.preventDefault();go(true);}});" +
            "document.body.appendChild(t);t.focus();}}</script>"
        # For the editor pages: window.__title(text) puts the text in the
        # title between bars, and after the last bar the editor's last input
        # events (type/inputType/data/target range text) - printed with a
        # failed check (ReadLog), so a failure says what the editor got.
        $eventLog = "<script>window.__ev=[];window.__txt='';window.__title=function(t){if(t!==undefined)window.__txt=t;document.title='$marker|'+window.__txt+'|'+window.__ev.join(' ');};" +
            "var rt=function(x){try{var r=document.createRange();r.setStart(x.startContainer,x.startOffset);r.setEnd(x.endContainer,x.endOffset);return JSON.stringify(r.toString());}catch(e){return '?';}};" +
            "['beforeinput','compositionstart','compositionend'].forEach(function(t){document.addEventListener(t,function(e){var r=e.getTargetRanges?e.getTargetRanges():[];" +
            "window.__ev.push(t.replace('composition','c-').replace('beforeinput','b')+'/'+(e.inputType||'')+'/'+JSON.stringify(e.data==null?'':e.data)+'/'+Array.prototype.map.call(r,rt).join(';'));" +
            "if(window.__ev.length>12)window.__ev.shift();window.__title();},true);});</script>"
        $script:ReadLog = $null
        $titleReader = {
            $title = [PiE2E]::WindowTitle([PiE2E]::Target)
            if ($title -match '(?s)\|(.*)\|') { $matches[1].Replace([char]0x00A0, ' ') } else { $null }
        }
        $eventReader = {
            $title = [PiE2E]::WindowTitle([PiE2E]::Target)
            if ($title -match '(?s)\|[^|]*\|([^|]*)$') { $matches[1] } else { '' }
        }
        # Says when a key would reach the field: the test waits for it.
        $ready = "<script>(function ready(){var t=document.querySelector('textarea');if(document.readyState==='complete'&&document.hasFocus()&&document.activeElement===t)" +
            "requestAnimationFrame(function(){if(!t.value)document.title='$marker||';});else setTimeout(ready,50);})();</script>"
        if ($Field -eq "textarea" -and $App -eq "firefox") {
            # Firefox: the text is mirrored into the window title, between
            # bars (its UI Automation tree isn't reliable for a textarea),
            # and the field takes the focus again whenever the window gets
            # it, so the text service sees a focus change in the page.
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><textarea id=t autofocus style='width:600px;height:200px'></textarea>" +
                "<script>var t=document.getElementById('t');t.addEventListener('input',function(){document.title='$marker|'+t.value.split(String.fromCharCode(10)).join(String.fromCharCode(8629))+'|';});" +
                "window.addEventListener('focus',function(){t.blur();t.focus();});</script>$ready$autocomplete$navigation")
            # A title holds no line break: the page writes it as U+21B5.
            $script:ReadText = {
                $title = [PiE2E]::WindowTitle([PiE2E]::Target)
                if ($title -match '(?s)\|(.*)\|') { $matches[1].Replace([char]0x00A0, ' ').Replace([string][char]0x21B5, "`n") } else { $null }
            }
        } elseif ($Field -eq "textarea" -or $Field -eq "brake") {
            Set-Content -Path $page -Encoding ASCII -Value "<!doctype html><title>$marker</title><textarea autofocus style='width:600px;height:200px'></textarea>$ready$autocomplete$navigation"
        } elseif ($Field -eq "rich") {
            # Paragraph markup like a rich-text editor's; its text is
            # mirrored into the window title, between bars.
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker||</title><div id=e contenteditable style='width:600px;min-height:200px;border:1px solid #888'><p><br></p></div>" +
                "<script>var e=document.getElementById('e');e.focus();e.addEventListener('input',function(){document.title='$marker|'+e.innerText.replace(/\n+`$/,'')+'|';});</script>$autocomplete$navigation")
            # A space at the end of an editable paragraph is a no-break space.
            $script:ReadText = {
                $title = [PiE2E]::WindowTitle([PiE2E]::Target)
                if ($title -match '(?s)\|(.*)\|') { $matches[1].Replace([char]0x00A0, ' ') } else { $null }
            }
        } elseif ($Field -eq "prosemirror") {
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><div id=e style='width:600px;min-height:200px;border:1px solid #888'></div>$eventLog" +
                "<script type=module>import {Editor} from 'https://cdn.jsdelivr.net/npm/@tiptap/core@2.1.13/+esm';import StarterKit from 'https://cdn.jsdelivr.net/npm/@tiptap/starter-kit@2.1.13/+esm';" +
                "const ed=new Editor({element:document.getElementById('e'),extensions:[StarterKit],autofocus:true,onCreate:()=>{requestIdleCallback(()=>window.__title(''));},onUpdate:({editor})=>{window.__title(editor.getText());}});" +
                "document.addEventListener('keydown',ev=>{if(ev.key==='F8'){ev.preventDefault();ed.commands.insertContent('$rest');}});</script>$navigation")
            $script:ReadText = $titleReader
            $script:ReadLog = $eventReader
        } elseif ($Field -eq "atlaskit") {
            # Atlassian's comment editor, bundled into one local file (no
            # network): tools\e2e\atlaskit\build.ps1 writes build\atlaskit.
            $bundle = Join-Path $repoRoot "build\atlaskit\atlaskit.js"
            if (-not (Test-Path $bundle)) { throw "No $bundle - run tools\e2e\atlaskit\build.ps1 first." }
            $bundleUrl = "file:///" + ($bundle -replace '\\', '/')
            $cssUrl = $bundleUrl -replace '\.js$', '.css'
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><meta charset=utf-8><title>$marker</title><link rel=stylesheet href='$cssUrl'><div id=e style='width:600px;min-height:200px'></div>$eventLog" +
                "<script>window.__rest='$rest';</script><script charset=utf-8 src='$bundleUrl'></script>$navigation")
            # The editor makes quotes typographic as they're typed (its own
            # input rule, with or without us): read them as typed.
            $script:ReadText = {
                $text = & $titleReader
                if ($null -eq $text) { return $null }
                $text.Replace([char]0x2018, "'").Replace([char]0x2019, "'").Replace([char]0x201C, '"').Replace([char]0x201D, '"')
            }.GetNewClosure()
            $script:ReadLog = $eventReader
        } elseif ($Field -eq "slate") {
            # A Slate editor (React, from esm.sh: jsDelivr's bundles each bring
            # their own React), the kind Discord's message box is built on.
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><div id=e style='width:600px;min-height:200px;border:1px solid #888'></div>$eventLog" +
                "<script type=module>import React from 'https://esm.sh/react@18.3.1';import {createRoot} from 'https://esm.sh/react-dom@18.3.1/client';" +
                "import {createEditor,Node} from 'https://esm.sh/slate@0.100.0';import {Slate,Editable,withReact} from 'https://esm.sh/slate-react@0.100.0?deps=react@18.3.1,react-dom@18.3.1,slate@0.100.0';" +
                "const ed=withReact(createEditor());const show=v=>{window.__title(v.map(n=>Node.string(n)).join(String.fromCharCode(10)));};" +
                "createRoot(document.getElementById('e')).render(React.createElement(Slate,{editor:ed,initialValue:[{type:'p',children:[{text:''}]}],onChange:show}," +
                "React.createElement(Editable,{autoFocus:true,style:{minHeight:'200px'}})));setTimeout(()=>{window.__title('');},300);" +
                "document.addEventListener('keydown',ev=>{if(ev.key==='F8'){ev.preventDefault();ed.insertText('$rest');}});</script>$navigation")
            $script:ReadText = $titleReader
            $script:ReadLog = $eventReader
        } elseif ($Field -eq "lexical") {
            # A Lexical editor (Meta's, plain text; WhatsApp Web and others),
            # without React, from esm.sh.
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><div id=e style='width:600px;min-height:200px;border:1px solid #888'></div>$eventLog" +
                "<script type=module>import {createEditor,`$getRoot,`$getSelection,`$createParagraphNode} from 'https://esm.sh/lexical@0.17.1';" +
                "import {registerPlainText} from 'https://esm.sh/@lexical/plain-text@0.17.1?deps=lexical@0.17.1';" +
                "const el=document.getElementById('e');el.contentEditable='true';el.style.outline='none';" +
                "const ed=createEditor({namespace:'t',onError:e=>{throw e;}});ed.setRootElement(el);registerPlainText(ed);" +
                "ed.update(()=>{const r=`$getRoot();if(r.getFirstChild()===null){r.append(`$createParagraphNode());}});" +
                "ed.registerUpdateListener(({editorState})=>{editorState.read(()=>{window.__title(`$getRoot().getTextContent());});});" +
                "setTimeout(()=>{window.__title('');el.focus();},300);" +
                "document.addEventListener('keydown',ev=>{if(ev.key==='F8'){ev.preventDefault();ed.update(()=>{const s=`$getSelection();if(s)s.insertText('$rest');});}});</script>$navigation")
            $script:ReadText = $titleReader
            $script:ReadLog = $eventReader
        } elseif ($Field -eq "quill") {
            # A Quill editor (2.x, no toolbar), from esm.sh. Its text always
            # ends in a newline of its own. Its style sheet keeps spaces as
            # they are; without that rule Firefox drops one at the end.
            Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><style>.ql-editor{white-space:pre-wrap}</style><div id=e style='width:600px;min-height:200px;border:1px solid #888'></div>$eventLog" +
                "<script type=module>import Quill from 'https://esm.sh/quill@2.0.2';const q=new Quill('#e',{});" +
                "q.on('text-change',()=>{window.__title(q.getText().replace(/\n`$/,''));});" +
                "setTimeout(()=>{window.__title('');q.focus();},300);" +
                "document.addEventListener('keydown',ev=>{if(ev.key==='F8'){ev.preventDefault();const r=q.getSelection(true);q.insertText(r.index,'$rest','user');q.setSelection(r.index+'$rest'.length,0,'user');}});</script>$navigation")
            $script:ReadText = $titleReader
            $script:ReadLog = $eventReader
        } elseif ($Field -eq "input" -or $Field -eq "react") {
            # F9 opens a file dialog, for typing a name there. F8 makes the
            # page slow: busy for a while after every key. F13 makes it hang
            # once, for 3 s, from 1.5 s after the key.
            $picker = "<input type=file id=f style='position:fixed;top:300px'><script>document.addEventListener('keyup',function(ev){if(ev.key==='F9')document.getElementById('f').click();});" +
                "var slow=false;document.addEventListener('keydown',function(ev){if(ev.key==='F8'){ev.preventDefault();slow=!slow;}});" +
                "document.addEventListener('input',function(){if(slow){var until=performance.now()+150;while(performance.now()<until);}},true);" +
                "document.addEventListener('keydown',function(ev){if(ev.key==='F13'){ev.preventDefault();setTimeout(function(){var until=performance.now()+3000;while(performance.now()<until);},1500);}});</script>"
            if ($Field -eq "input") {
                Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><input id=t type=text style='width:600px'>$eventLog" +
                    "<script>var t=document.getElementById('t');t.addEventListener('input',function(){window.__title(t.value);});window.__title('');t.focus();</script>$picker")
            } else {
                Set-Content -Path $page -Encoding ASCII -Value ("<!doctype html><title>$marker</title><div id=e></div>$eventLog" +
                    "<script type=module>import React from 'https://esm.sh/react@18.3.1';import {createRoot} from 'https://esm.sh/react-dom@18.3.1/client';" +
                    "function F(){const [v,set]=React.useState('');React.useEffect(()=>{window.__title(v);},[v]);" +
                    "return React.createElement('input',{type:'text',autoFocus:true,style:{width:'600px'},value:v,onChange:e=>set(e.target.value)});}" +
                    "createRoot(document.getElementById('e')).render(React.createElement(F));</script>$picker")
            }
            $script:ReadText = $titleReader
            $script:ReadLog = $eventReader
        } else {
            # A password field doesn't expose its value to UI Automation, so
            # the page mirrors it into the window title, between bars.
            Set-Content -Path $page -Encoding ASCII -Value "<!doctype html><title>$marker||</title><input aria-label='Test field' type=$(if ($Field -eq "speech") { "text" } else { $Field }) autofocus style='width:600px' oninput=`"document.title='$marker|'+this.value+'|'`">"
            $script:ReadText = {
                $title = [PiE2E]::WindowTitle([PiE2E]::Target)
                if ($title -match '\|(.*)\|') { $matches[1] } else { $null }
            }
        }
        # A crash (ours is loaded into it) leaves a dump under this profile's
        # Crashpad folder; the sandbox keeps it (scripts\sandbox_inside.ps1).
        $profileDir = Join-Path $WorkDir "chrome-profile"
        if ($App -eq "firefox") {
            # A fresh throwaway profile each run, without first-run pages,
            # session restore or the default-browser question.
            $profileDir = Join-Path $WorkDir "firefox-profile"
            Remove-Item -LiteralPath $profileDir -Recurse -Force -ErrorAction SilentlyContinue
            New-Item -ItemType Directory -Force -Path $profileDir | Out-Null
            @(
                'user_pref("browser.shell.checkDefaultBrowser", false);',
                'user_pref("browser.startup.homepage_override.mstone", "ignore");',
                'user_pref("startup.homepage_welcome_url", "");',
                'user_pref("startup.homepage_welcome_url.additional", "");',
                'user_pref("browser.aboutwelcome.enabled", false);',
                'user_pref("browser.startup.page", 0);',
                'user_pref("browser.sessionstore.resume_from_crash", false);',
                'user_pref("datareporting.policy.dataSubmissionEnabled", false);',
                'user_pref("toolkit.telemetry.reportingpolicy.firstRun", false);',
                'user_pref("app.update.disabledForTesting", true);',
                'user_pref("app.normandy.enabled", false);',
                'user_pref("browser.startup.preXulSkeletonUI", false);',
                'user_pref("browser.preonboarding.enabled", false);'
            ) | Set-Content -Path (Join-Path $profileDir "user.js") -Encoding ASCII
            Start-Process -FilePath $chrome -ArgumentList @(
                "-no-remote", "-new-instance", "-profile", "`"$profileDir`"", "`"file:///$($page -replace '\\', '/')`"")
        } else {
        # The previous suite ended the browser by force, so it would offer to
        # restore pages ("Seiten wiederherstellen") and that bubble takes the
        # focus mid-suite: the profile is marked as closed normally first,
        # and the bubble is switched off as well.
        $preferences = Join-Path $profileDir "Default\Preferences"
        if (Test-Path $preferences) {
            $text = [IO.File]::ReadAllText($preferences)
            $text = $text -replace '"exit_type"\s*:\s*"[^"]*"', '"exit_type":"Normal"' -replace '"exited_cleanly"\s*:\s*false', '"exited_cleanly":true'
            [IO.File]::WriteAllText($preferences, $text)
        }
        Start-Process -FilePath $chrome -ArgumentList @(
            "--user-data-dir=`"$profileDir`"", "--no-first-run", "--no-default-browser-check", "--disable-features=msEdgeWelcomePage,msEdgeFRE",
            "--hide-crash-restore-bubble", "--disable-session-crashed-bubble", "--new-window", "`"file:///$($page -replace '\\', '/')`"")
        }
    } elseif ($App -eq "notepad") {
        $file = Join-Path $WorkDir "$marker.txt"
        Set-Content -Path $file -Value "" -NoNewline
        Start-Process -FilePath "notepad.exe" -ArgumentList "`"$file`""
    } elseif ($App -eq "marktext") {
        # Its window title is the file name; the text is read through UI
        # Automation like Notepad's (Get-FocusedText).
        $file = Join-Path $WorkDir "$marker.md"
        Set-Content -Path $file -Value "" -NoNewline
        Start-Process -FilePath $MarkTextExe -ArgumentList "`"$file`""
    } elseif ($App -eq "word") {
        if (Get-Process WINWORD -ErrorAction SilentlyContinue) {
            throw "Word is already running - close it first, so the test gets its own instance with the current DLL build."
        }
        $wordApp = New-Object -ComObject Word.Application
        $wordApp.Visible = $true
        $wordDoc = $wordApp.Documents.Add()
        $wordApp.ActiveWindow.Caption = $marker
        # Word turns a typed ' into a typographic one (U+2019) as you type;
        # read both as ' so the contraction cases check our part only.
        $script:ReadText = { $wordDoc.Content.Text.TrimEnd("`r").Replace([char]0x2019, [char]0x27) }
    }

    # The first window can take a while: an Electron app, a browser with a
    # fresh profile, any of them on a slow machine.
    $sinceStart = [Diagnostics.Stopwatch]::StartNew()
    $windowTries = if ($App -in @("marktext", "firefox", "edge", "chrome")) { 300 } else { 50 }
    for ($i = 0; $i -lt $windowTries -and $hwnd -eq [IntPtr]::Zero; $i++) {
        Start-Sleep -Milliseconds 200
        $hwnd = [PiE2E]::FindWindowByTitle($marker)
    }
    if ($hwnd -eq [IntPtr]::Zero) {
        # What was on screen instead: the visible windows and a picture
        # (next to the popup picture when one was asked for).
        $titles = @(Get-Process | Where-Object { $_.MainWindowHandle -ne 0 } | ForEach-Object { "$($_.ProcessName): '$($_.MainWindowTitle)'" })
        Write-Host "Windows on screen: $($titles -join '; ')"
        $started = @(Get-Process msedge, chrome, firefox -ErrorAction SilentlyContinue | ForEach-Object { "$($_.ProcessName) $($_.Id), $([int]$_.TotalProcessorTime.TotalSeconds) s of processor time" })
        Write-Host "Browser processes: $(if ($started) { $started -join '; ' } else { 'none' })"
        $shotPath = if ($PopupScreenshot) { [IO.Path]::ChangeExtension($PopupScreenshot, ".nowindow.png") } else { Join-Path $WorkDir "nowindow.png" }
        try {
            Add-Type -AssemblyName System.Drawing, System.Windows.Forms
            $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
            $shot = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
            $g = [System.Drawing.Graphics]::FromImage($shot)
            $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $shot.Size)
            $shot.Save($shotPath)
            $g.Dispose(); $shot.Dispose()
            Write-Host "Screen: $shotPath"
        } catch { Write-Host "No screenshot: $_" }
        throw "Test window didn't appear."
    }
    $windowMs = $sinceStart.ElapsedMilliseconds
    if ($sinceStart.ElapsedMilliseconds -gt 5000) { Write-Host "The test window took $([int]$sinceStart.Elapsed.TotalSeconds) s to appear." }
    $targetPid = [uint32]0
    [PiE2E]::TargetThread = [PiE2E]::GetWindowThreadProcessId($hwnd, [ref]$targetPid)
    $ownerName = (Get-Process -Id $targetPid).ProcessName
    if ($ownerName -ne $expectedProcess) {
        throw "Test window belongs to $ownerName, not $expectedProcess - nothing was typed."
    }
    [PiE2E]::Target = $hwnd
    $focused = $false
    for ($i = 0; $i -lt 5 -and -not $focused; $i++) {
        $focused = [PiE2E]::Focus($hwnd)
        # In Windows Sandbox only (its user is WDAGUtilityAccount): a
        # notification (the tray's restart notice after the update test)
        # can hold the foreground there, and no SetForegroundWindow gets it
        # back; ending ShellExperienceHost closes it (Windows restarts it).
        # The notice can come back after sandbox_inside.ps1 has ended it.
        # Never on a real desktop.
        if (-not $focused -and $env:USERNAME -eq "WDAGUtilityAccount") {
            $holderPid = [uint32]0
            [void][PiE2E]::GetWindowThreadProcessId([PiE2E]::GetForegroundWindow(), [ref]$holderPid)
            $holder = if ($holderPid -ne 0) { Get-Process -Id $holderPid -ErrorAction SilentlyContinue } else { $null }
            # Newer Windows builds show notifications and quick settings in
            # ShellHost instead.
            if ($holder -and $holder.ProcessName -in @("ShellExperienceHost", "ShellHost")) {
                Stop-Process -Id $holderPid -Force -ErrorAction SilentlyContinue
                Start-Sleep -Milliseconds 1500
            }
        }
    }
    if (-not $focused) {
        # Who has it instead - the first thing to know when this happens.
        $holder = [PiE2E]::GetForegroundWindow()
        $holderPid = [uint32]0
        [void][PiE2E]::GetWindowThreadProcessId($holder, [ref]$holderPid)
        $holderName = if ($holderPid -ne 0) { (Get-Process -Id $holderPid -ErrorAction SilentlyContinue).ProcessName } else { "none" }
        throw "Couldn't bring the test window to the foreground - nothing was typed. Foreground: $holderName '$([PiE2E]::WindowTitle($holder))'"
    }
    # Page load + autofocus: where the window was slow to come, so is its
    # page, and a key typed before that is lost.
    Start-Sleep -Milliseconds $(if ($App -eq "marktext") { 4000 } else { [int][Math]::Max(1500, [Math]::Min(8000, $windowMs / 2)) })
    # A fixed time is not enough on a busy PC: the plain text area says when
    # it has the focus.
    if ($Field -in @("textarea", "brake") -and $App -in @("edge", "chrome", "firefox")) {
        for ($i = 0; $i -lt 300 -and [PiE2E]::WindowTitle($hwnd) -notmatch '\|'; $i++) { Start-Sleep -Milliseconds 100 }
        Write-Host "The field was ready $($sinceStart.ElapsedMilliseconds - $windowMs) ms after the window came ($i waits)."
        if ([PiE2E]::WindowTitle($hwnd) -notmatch '\|') { throw "The page's field never got the focus - nothing was typed." }
    }
    # This editor comes over the network, and keys before it's there are lost.
    if ($Field -eq "prosemirror" -or $Field -eq "atlaskit" -or $Field -eq "slate" -or $Field -eq "lexical" -or $Field -eq "quill" -or $Field -eq "react" -or $App -eq "firefox") {
        for ($i = 0; $i -lt 150 -and [PiE2E]::WindowTitle($hwnd) -notmatch '\|'; $i++) { Start-Sleep -Milliseconds 200 }
        if ([PiE2E]::WindowTitle($hwnd) -notmatch '\|') { throw "The editor didn't load." }
        Start-Sleep -Milliseconds 300
    }

    # Which build is really mapped (follows renames into bin\stale\).
    $mapped = (Get-Process -Id $targetPid).Modules |
        Where-Object { $_.ModuleName -like "PredictiveInput*.dll" } |
        ForEach-Object { [PiE2E]::GetMappedPath([int]$targetPid, $_.BaseAddress) }
    # This repo's own build: the mapped path is "\Device\...\<path without
    # the drive>" (a copy in another folder counts as old).
    $ownDll = "*" + $tipDll.Substring(2)
    # The text service it loads lies next to it.
    $ownText = "*" + (Split-Path $tipDll).Substring(2) + "\PredictiveInputText*.dll"
    $current = $mapped | Where-Object { $_ -like $ownText }
    $old = $mapped | Where-Object { $_ -notlike $ownDll -and $_ -notlike $ownText }
    $build = if ($current -and -not $old) { "current build" }
             elseif ($current) { "current build (plus old copies loaded: $(($old | ForEach-Object { Split-Path -Leaf $_ }) -join ', '))" }
             elseif ($old) { "OLD build only ($(($old | ForEach-Object { Split-Path -Leaf $_ }) -join ', ')) - restart $expectedProcess first" }
             else { "no PredictiveInput DLL loaded" }

    # For a screen reader that writes down what it says
    # (screen_reader_on_ci.ps1): what is done, with the time, first without
    # corrections and then with them.
    if ($Field -eq "speech") {
        $marks = New-Object System.Collections.Generic.List[string]
        function Mark([string]$what) { Start-Sleep -Milliseconds 1500; $marks.Add("$((Get-Date).ToString('HH:mm:ss.fff')) $what") }
        # The next step's name is written after the last one's speech is over.
        foreach ($on in 0, 1) {
            [void][PiE2E]::SetSharedField(4, $on)
            $with = if ($on) { "on" } else { "off" }
            Clear-Field
            Mark "${with}: types: I saw teh"
            [PiE2E]::TypeText("I saw teh")
            if ($on) { Settle 500; Check-PopupShown "speech: the bar is shown" }
            Mark "${with}: Space"
            [PiE2E]::Tap(0x20)
            if ($on) { Check "speech: Space corrects with a screen reader running" "I saw the " }
            Mark "${with}: reads the line (Insert+Up)"
            [PiE2E]::Extended = $true
            [PiE2E]::Chord(0x2D, 0x26)
            [PiE2E]::Extended = $false
            Mark "${with}: Backspace"
            [PiE2E]::Tap(0x08)
            if ($on) { Check "speech: Backspace brings the word back" "I saw teh" }
            Mark "${with}: types: a cat and a dog"
            [PiE2E]::TypeText(" a cat and a dog")
            Mark "${with}: Left"
            [PiE2E]::Extended = $true
            [PiE2E]::Tap(0x25)
            [PiE2E]::Extended = $false
            Mark "${with}: end"
        }
        [IO.File]::WriteAllLines((Join-Path $WorkDir "speech-marks.txt"), $marks)
        Clear-Field
        Write-Host ""
        Write-Host "App: $App, speech (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
        $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
        return
    }

    if ($Field -in @("password", "email", "url")) {
        Clear-Field
        [PiE2E]::TypeText("1 $word"); Start-Sleep -Milliseconds 500
        $popupShown = [PiE2E]::IsPopupVisible($targetPid)
        $results.Add([pscustomobject]@{ Case = "$Field field: no popup while typing"; Result = $(if ($popupShown) { "FAIL" } else { "PASS" });
            Expected = "hidden"; Actual = $(if ($popupShown) { "visible" } else { "hidden" }); Polls = 1 })
        [PiE2E]::Tap(0x20); Start-Sleep -Milliseconds 700
        # Only what matters: the word wasn't corrected. (Chrome trims
        # whitespace in e-mail and URL inputs, so the exact text differs.)
        $actual = & $script:ReadText
        $untouched = ($actual -cmatch [regex]::Escape($word)) -and ($actual -cnotmatch [regex]::Escape($corrected))
        $results.Add([pscustomobject]@{ Case = "$Field field: $word + Space not corrected"; Result = $(if ($untouched) { "PASS" } else { "FAIL" });
            Expected = "contains '$word'"; Actual = (Show $actual); Polls = 1 })
        Clear-Field
        Write-Host ""
        Write-Host "App: $App, $Field field (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
        $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
        return
    }

    # Spanish: accents put in where only one form exists, both forms kept
    # where both are words, a typo, Backspace taking a correction back, and
    # Spanish detected after three clear words with the tray on German.
    if ($Language -eq "es") {
        $e = [char]0x00E9; $o = [char]0x00F3
        if ($previousLanguages -lt 0) { throw "The tray is an older build without the languages field - restart it on this build first." }
        Clear-Field
        [PiE2E]::TypeText("1 tambien"); Settle 500
        $popupSeen = [PiE2E]::IsPopupVisible($targetPid)
        [PiE2E]::Tap(0x20); Settle 700
        Check "es: tambien + Space -> accent put in" "1 tambi${e}n "
        [PiE2E]::Tap(0x08); Settle 700
        Check "es: then Backspace -> as typed" "1 tambien"
        Clear-Field
        [PiE2E]::TypeText("1 cancion"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "es: cancion + Space -> cancion with its accent" "1 canci${o}n "
        Clear-Field
        [PiE2E]::TypeText("1 esta"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "es: esta + Space -> left alone (esta and esta with accent are both words)" "1 esta "
        Clear-Field
        [PiE2E]::TypeText("1 qeu"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "es: qeu + Space -> que" "1 que "
        Clear-Field
        [void][PiE2E]::SetSharedField(0, 1)
        [PiE2E]::TypeText("1 muchas gracias por tu ayuda tambien"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "es: tray on German, Spanish typed -> detected, accent put in" "1 muchas gracias por tu ayuda tambi${e}n "
        # Hindi in Latin letters (offset 56): its words stay while it's
        # ticked, in English text too.
        [void][PiE2E]::SetSharedField(0, 0)
        $previousHinglish = [PiE2E]::SetSharedField(56, 1)
        Clear-Field
        [PiE2E]::TypeText("1 yaar aur"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "hinglish: yaar aur + Space -> left alone" "1 yaar aur "
        [void][PiE2E]::SetSharedField(56, 0)
        Clear-Field
        [PiE2E]::TypeText("1 aur"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "hinglish not ticked: aur + Space -> air" "1 air "
        [void][PiE2E]::SetSharedField(56, $(if ($previousHinglish -eq 1) { 1 } else { 0 }))
        # The preferred spelling (offset 60).
        $previousSpelling = [PiE2E]::SetSharedField(60, 2)
        Clear-Field
        [PiE2E]::TypeText("1 centr"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "British spelling: centr + Space -> centre" "1 centre "
        [void][PiE2E]::SetSharedField(60, [Math]::Max(0, $previousSpelling))
        # Sentence starts left as typed (offset 100: 1 is off).
        $previousStarts = [PiE2E]::SetSharedField(100, 1)
        Clear-Field
        [PiE2E]::TypeText("hello"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "sentence starts off: hello + Space -> stays small" "hello "
        [void][PiE2E]::SetSharedField(100, 0)
        Clear-Field
        [PiE2E]::TypeText("hello"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "sentence starts on: hello + Space -> Hello" "Hello "
        [void][PiE2E]::SetSharedField(100, [Math]::Max(0, $previousStarts))
        # The other languages (their numbers in languages.h), each ticked
        # with English and German: that the installed lists are found and
        # letters beyond the keyboard's arrive in the page. What they
        # correct is the unit tests' part.
        $others = @(
            @{ Name = "it"; Number = 3; Typed = "perche"; Expected = "perch$([char]0x00E9)" },
            @{ Name = "pt"; Number = 4; Typed = "voce"; Expected = "voc$([char]0x00EA)" },
            @{ Name = "nl"; Number = 5; Typed = "onmiddelijk"; Expected = "onmiddellijk" },
            @{ Name = "fr"; Number = 6; Typed = "television"; Expected = "t$([char]0x00E9)l$([char]0x00E9)vision" },
            @{ Name = "pl"; Number = 7; Typed = "zrobic"; Expected = "zrobi$([char]0x0107)" },
            @{ Name = "sv"; Number = 8; Typed = "ocksa"; Expected = "ocks$([char]0x00E5)" },
            @{ Name = "id"; Number = 11; Typed = "tdak"; Expected = "tidak" },
            @{ Name = "tr"; Number = 12; Typed = "guzel"; Expected = "g$([char]0x00FC)zel" },
            @{ Name = "cs"; Number = 13; Typed = "prilis"; Expected = "p$([char]0x0159)$([char]0x00ED)li$([char]0x0161)" },
            @{ Name = "nb"; Number = 15; Typed = "ogsa"; Expected = "ogs$([char]0x00E5)" },
            @{ Name = "da"; Number = 16; Typed = "ogsa"; Expected = "ogs$([char]0x00E5)" },
            @{ Name = "ro"; Number = 17; Typed = "multumesc"; Expected = "mul$([char]0x021B)umesc" })
        foreach ($other in $others) {
            Clear-Field
            [void][PiE2E]::SetSharedField(52, 3 -bor (1 -shl $other.Number))
            [void][PiE2E]::SetSharedField(0, $other.Number)
            [PiE2E]::TypeText("1 $($other.Typed)"); Settle 900
            [PiE2E]::Tap(0x20); Settle 700
            Check "$($other.Name): $($other.Typed) + Space -> corrected" "1 $($other.Expected) "
        }
        # French puts a space before a question mark: it stays after a
        # correction, where other languages' marks take its place.
        [void][PiE2E]::SetSharedField(52, 3 -bor (1 -shl 6))
        [void][PiE2E]::SetSharedField(0, 6)
        Clear-Field
        [PiE2E]::TypeText("1 television"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        [PiE2E]::TypeText("?"); Settle 700
        Check "fr: a question mark after a correction keeps the space" "1 t$([char]0x00E9)l$([char]0x00E9)vision ?"
        # Keyboards of another alphabet, by the keys' places: what the text
        # service reads of the layout, and that it works in that input
        # language at all. English stays the tray's language: the alphabet
        # picks Russian and Ukrainian.
        $keyboards = @(
            @{ Name = "ru"; Number = 10; Layout = "00000419"; Tray = 0; Keys = "ghbdnt"; Expected = -join [char[]](0x43F, 0x440, 0x438, 0x432, 0x435, 0x442) },
            @{ Name = "uk"; Number = 9; Layout = "00000422"; Tray = 0; Keys = "ghbdns"; Expected = -join [char[]](0x43F, 0x440, 0x438, 0x432, 0x456, 0x442) },
            @{ Name = "tr"; Number = 12; Layout = "0000041F"; Tray = 12; Keys = "isik"; Expected = -join [char[]](0x131, 0x15F, 0x131, 0x6B) },
            @{ Name = "el"; Number = 14; Layout = "00000408"; Tray = 0; Keys = "kalhmera"; Expected = -join [char[]](0x3BA, 0x3B1, 0x3BB, 0x3B7, 0x3BC, 0x3AD, 0x3C1, 0x3B1) },
            # Hebrew: the last letter in the form for the middle of a word.
            @{ Name = "he"; Number = 19; Layout = "0000040D"; Tray = 0; Keys = "akun"; Expected = -join [char[]](0x5E9, 0x5DC, 0x5D5, 0x5DD) },
            # Arabic: b writes two letters, lam and alef; the madda is left out.
            @{ Name = "ar"; Number = 18; Layout = "00000401"; Tray = 0; Keys = "hbk"; Expected = -join [char[]](0x627, 0x644, 0x622, 0x646) },
            # Czech has marked letters where others have digits: e with caron
            # is on the 2, and the 1 writes a plus.
            @{ Name = "cs"; Number = 13; Layout = "00000405"; Tray = 13; Keys = "m2sot"; Expected = "m$([char]0x011B)sto"; Before = "+" })
        foreach ($keyboard in $keyboards) {
            [void][PiE2E]::SetSharedField(52, 3 -bor (1 -shl $keyboard.Number))
            [void][PiE2E]::SetSharedField(0, $keyboard.Tray)
            if (-not [PiE2E]::SwitchLayout($hwnd, $keyboard.Layout)) { Write-Host "$($keyboard.Name): the window didn't take the layout" }
            Settle 700
            Clear-Field
            [PiE2E]::TypeText("1 $($keyboard.Keys)"); Settle 900
            [PiE2E]::Tap(0x20); Settle 700
            $before = if ($keyboard.Before) { $keyboard.Before } else { "1" }
            Check "$($keyboard.Name) keyboard: keys $($keyboard.Keys) + Space -> corrected" "$before $($keyboard.Expected) "
        }
        [void][PiE2E]::SwitchLayout($hwnd, $null)
        [void][PiE2E]::SetSharedField(52, 7)
        [void][PiE2E]::SetSharedField(0, $languageValue)
        Clear-Field
        Write-Host ""
        Write-Host "App: $App, Spanish (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
        Write-Host "Popup visible while typing 'tambien': $popupSeen" -ForegroundColor Cyan
        $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
        return
    }

    # The emergency brake: our calls are made slow with a learned-words file so
    # long that reading it takes a good part of a second, read again at every
    # key. Then the word stays as typed and the tray says why; a minute later
    # it is corrected again, and Backspace takes back nothing from before.
    # Returns the tray's sentence, null if it never came.
    function SlowDown {
        $lines = New-Object System.Text.StringBuilder
        for ($i = 0; $i -lt 20000; $i++) {
            $n = $i; $end = ""
            for ($j = 0; $j -lt 4; $j++) { $end += [char](97 + $n % 26); $n = [int][Math]::Floor($n / 26) }
            [void]$lines.Append("zzxq$end`n")
        }
        [IO.File]::WriteAllText($learnedPath, $lines.ToString())
        Start-Sleep -Milliseconds 1500
        $sentence = $null
        for ($round = 1; $round -le 12 -and $null -eq $sentence; $round++) {
            [void][PiE2E]::SetSharedField(24, (Get-Random -Minimum 100000 -Maximum 100000000))
            [PiE2E]::TypeText("a")
            for ($i = 0; $i -lt 30 -and $null -eq $sentence; $i++) { Start-Sleep -Milliseconds 100; $sentence = [PiE2E]::OsdText() }
        }
        [IO.File]::WriteAllBytes($learnedPath, [byte[]]@())
        $sentence
    }
    if ($Field -eq "brake") {
        Clear-Field
        [PiE2E]::TypeText("1 $word"); Settle 500
        $popupSeen = [PiE2E]::IsPopupVisible($targetPid)
        [PiE2E]::Tap(0x20); Settle 700
        Check "brake: before it, $word + Space" "1 $corrected "
        $sentence = SlowDown
        $said = $null -ne $sentence
        $sinceBrake = [Diagnostics.Stopwatch]::StartNew()
        $results.Add([pscustomobject]@{ Case = "brake: the tray says so"; Result = $(if ($sentence -match "TapCorrect.* 1 [Mm]inute") { "PASS" } else { "FAIL" });
            Expected = "a sentence with 1 minute"; Actual = (Show $sentence); Polls = 1 })
        if ($said -and $PopupScreenshot) {
            Add-Type -AssemblyName System.Drawing
            $r = [PiE2E]::OsdRect()
            $picture = New-Object System.Drawing.Bitmap(($r.Right - $r.Left), ($r.Bottom - $r.Top))
            [System.Drawing.Graphics]::FromImage($picture).CopyFromScreen($r.Left, $r.Top, 0, 0, $picture.Size)
            $picture.Save($PopupScreenshot, [System.Drawing.Imaging.ImageFormat]::Png)
        }
        Start-Sleep -Milliseconds 5500
        $hidden = $null -eq [PiE2E]::OsdText()
        $results.Add([pscustomobject]@{ Case = "brake: the sentence goes again"; Result = $(if ($hidden) { "PASS" } else { "FAIL" }); Expected = "hidden"; Actual = "hidden: $hidden"; Polls = 1 })
        Clear-Field; Settle 700
        [PiE2E]::TypeText("1 $word"); Settle 700
        Check-PopupHidden "brake: no popup within the pause"
        [PiE2E]::Tap(0x20); Settle 700
        Check "brake: $word + Space stays as typed within the pause" "1 $word "
        while ($sinceBrake.ElapsedMilliseconds -lt 62000) { Start-Sleep -Milliseconds 200 }
        [PiE2E]::Tap(0x08); Settle 700
        Check "brake: Backspace after the pause deletes one character" "1 $word"
        Clear-Field; Settle 700
        [PiE2E]::TypeText("1 $word"); Settle 700
        Check-PopupShown "brake: the popup is back after the pause"
        [PiE2E]::Tap(0x20); Settle 700
        Check "brake: $word + Space is corrected again" "1 $corrected "
        [PiE2E]::Tap(0x08); Settle 700
        Check "brake: then Backspace -> as typed" "1 $word"
        # A longer pause this time, ended by restarting the tray.
        $sentence = SlowDown
        $results.Add([pscustomobject]@{ Case = "brake: slow again, five minutes"; Result = $(if ($sentence -match "TapCorrect.* 5 [Mm]inute") { "PASS" } else { "FAIL" });
            Expected = "a sentence with 5 minutes"; Actual = (Show $sentence); Polls = 1 })
        Start-Sleep -Milliseconds 5500
        Clear-Field; Settle 700
        [PiE2E]::TypeText("1 $word"); Settle 700
        Check-PopupHidden "brake: no popup within the second pause"
        $trayPath = (Get-Process PredictiveInputTray | Select-Object -First 1).Path
        Get-Process PredictiveInputTray | Stop-Process -Force
        Start-Sleep -Milliseconds 1000
        Start-Process -FilePath $trayPath
        for ($i = 0; $i -lt 100 -and [PiE2E]::SetSharedField(4, 1) -lt 0; $i++) { Start-Sleep -Milliseconds 100 }
        [void][PiE2E]::SetSharedField(0, $languageValue)
        [void][PiE2E]::SetSharedField(28, 1)
        Start-Sleep -Milliseconds 1500
        Clear-Field; Settle 700
        [PiE2E]::TypeText("1 $word"); Settle 700
        Check-PopupShown "brake: the popup is back once the tray was restarted"
        [PiE2E]::Tap(0x20); Settle 700
        Check "brake: $word + Space is corrected after the restart" "1 $corrected "
        Clear-Field
        Write-Host ""
        Write-Host "App: $App, emergency brake (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
        Write-Host "Popup visible while typing '$word': $popupSeen" -ForegroundColor Cyan
        $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
        return
    }

    # One-line fields: corrected as in a text area, at three typing speeds,
    # taken back by Backspace; then a name typed into a file dialog the page
    # opens, where every letter has to arrive.
    if ($Field -eq "input" -or $Field -eq "react") {
        $lineCases = if ($languageValue -eq 1) { @(@("vieleicht", "vielleicht"), @("nciht", "nicht"), @("haus", "Haus")) }
            else { @(@("teh", "the"), @("sone", "some"), @("wnat", "want"), @("didn", "didn't")) }
        # A browser just started can hang for seconds on its first letters, and
        # the cases below send Space right after the word: the field takes a
        # first word before them.
        Clear-Field; [PiE2E]::TypeText("1 ja")
        for ($i = 0; $i -lt 200 -and "$(& $script:ReadText)" -cne "1 ja"; $i++) { Start-Sleep -Milliseconds 50 }
        foreach ($speed in @(@(20, 40), @(20, 120), @(8, 12))) {
            foreach ($case in $lineCases) {
                Clear-Field; Settle 400
                [PiE2E]::HoldMs = $speed[0]; [PiE2E]::GapMs = $speed[1]
                try { [PiE2E]::TypeText("1 " + $case[0]); [PiE2E]::Tap(0x20) }
                finally { [PiE2E]::HoldMs = 20; [PiE2E]::GapMs = 40 }
                Settle 900
                Check "one line: $($case[0]) + Space ($($speed[0])/$($speed[1]) ms)" ("1 " + $case[1] + " ")
            }
        }
        $case = $lineCases[0]
        Clear-Field; Settle 400
        [PiE2E]::TypeText("1 " + $case[0]); Settle 500
        $popupSeen = [PiE2E]::IsPopupVisible($targetPid)
        [PiE2E]::Tap(0x20); Settle 700
        [PiE2E]::Tap(0x08); Settle 700
        Check "one line: then Backspace -> as typed" ("1 " + $case[0])
        Clear-Field; Settle 400
        [PiE2E]::TypeText("1 " + $case[0] + " 2 " + $case[0] + ","); Settle 900
        Check "one line: two in a row, the second by a comma" ("1 " + $case[1] + " 2 " + $case[1] + ",")

        $page0 = [PiE2E]::Target; $thread0 = [PiE2E]::TargetThread
        # A page that can't keep up reports its text several keys late. Each
        # word may stay as typed there, but nothing else may change.
        Clear-Field; Settle 400
        [PiE2E]::Tap(0x77)   # F8
        foreach ($sentence in @("teh wnat didn't sone", "didn't teh glaube das teh")) {
            $accepted = @("1 ")
            foreach ($part in $sentence.Split(" ")) {
                $ways = @($part)
                foreach ($case in $lineCases) { if ($case[0] -ceq $part) { $ways += $case[1] } }
                $accepted = @(foreach ($start in $accepted) { foreach ($way in $ways) { "$start$way " } })
            }
            # The short wait, in Firefox too: by now the page has to be done.
            # Typing the whole sentence again would keep this page busy for
            # six seconds; a late correction here is a few keys.
            [PiE2E]::TypeText("1 $sentence "); Start-Sleep -Milliseconds 5000
            Check-Any "slow page: no word damaged ($sentence)" $accepted 40
            Clear-Field; Start-Sleep -Milliseconds 1500
        }
        [PiE2E]::Tap(0x77); Settle 400

        # A page that hangs keeps reporting the text it had: here "1 teh",
        # while the rest is typed. The word at the end of that text reads like
        # the one Space ends, but it is an earlier one and stays as it is.
        # (The apostrophe after it corrects nothing; the last word may be
        # corrected where the page was back in time.)
        Clear-Field; Settle 400
        $recordedBeforeHang = Count-Recorded
        [PiE2E]::Tap(0x7C)   # F13
        $sinceHangKey = [Diagnostics.Stopwatch]::StartNew()
        [PiE2E]::TypeText("1 $($lineCases[0][0])")
        for ($i = 0; $i -lt 20 -and "$(& $script:ReadText)" -cne "1 $($lineCases[0][0])"; $i++) { Start-Sleep -Milliseconds 50 }
        if ($sinceHangKey.ElapsedMilliseconds -lt 1800) { Start-Sleep -Milliseconds (1800 - $sinceHangKey.ElapsedMilliseconds) }
        [PiE2E]::TypeText("'ja das $($lineCases[0][0]) "); Start-Sleep -Milliseconds 5000
        Check-Any "page hangs: an earlier word isn't taken for the last" @("1 $($lineCases[0][0])'ja das $($lineCases[0][0]) ", "1 $($lineCases[0][0])'ja das $($lineCases[0][1]) ")
        Clear-Field; Start-Sleep -Milliseconds 1500

        # Two words with a slip typed into the hang. A window that decides
        # such words once the page has caught up (Firefox) corrects both
        # then, though the text is typed again from the first of them on;
        # anywhere else each may stay as typed, and nothing else may change.
        # The diagnostics file gets the wait: the page's doing, not ours (one
        # line for both hangs is enough: a second wait so soon after the
        # first is only written when it was longer).
        $lateWords = if ($languageValue -eq 1) { @(@("vieleicht", "vielleicht"), @("nciht", "nicht"), "so da") }
            else { @(@("teh", "the"), @("weahter", "weather"), "is nice") }
        $recordedBeforeLate = Count-Recorded
        [PiE2E]::Tap(0x7C)   # F13
        $sinceHangKey = [Diagnostics.Stopwatch]::StartNew()
        [PiE2E]::TypeText("1 $($lineCases[0][0])")
        for ($i = 0; $i -lt 20 -and "$(& $script:ReadText)" -cne "1 $($lineCases[0][0])"; $i++) { Start-Sleep -Milliseconds 50 }
        if ($sinceHangKey.ElapsedMilliseconds -lt 1800) { Start-Sleep -Milliseconds (1800 - $sinceHangKey.ElapsedMilliseconds) }
        [PiE2E]::TypeText("'ja $($lateWords[0][0]) $($lateWords[1][0]) $($lateWords[2]) "); Start-Sleep -Milliseconds 5000
        $hangStart = "1 $($lineCases[0][0])'ja"
        if ($App -eq "firefox") {
            Check "page hangs: the words typed meanwhile are corrected after it" "$hangStart $($lateWords[0][1]) $($lateWords[1][1]) $($lateWords[2]) "
        } else {
            Check-Any "page hangs: the words typed meanwhile stay or are corrected" @(foreach ($first in $lateWords[0]) { foreach ($second in $lateWords[1]) { "$hangStart $first $second $($lateWords[2]) " } })
        }
        if ($diagnosticsBuild) {
            Check-Recorded "diagnostics: the page's wait recorded" @("textwait") $recordedBeforeHang
            if ($App -eq "firefox") { Check-Recorded "diagnostics: the words decided late recorded" @("late", "2", "2") $recordedBeforeLate }
        }
        Clear-Field; Start-Sleep -Milliseconds 1500

        # The page's own file dialog, then the browser's Save As dialog.
        foreach ($kind in @("file dialog", "save dialog")) {
            if ($kind -eq "file dialog") { [PiE2E]::Tap(0x78) } else { [PiE2E]::Chord(0x11, 0x53) }   # F9, Ctrl+S
            $dialog = [IntPtr]::Zero
            for ($i = 0; $i -lt 60 -and $dialog -eq [IntPtr]::Zero; $i++) {
                Start-Sleep -Milliseconds 250
                $front = [PiE2E]::GetForegroundWindow()
                if ($front -ne $page0 -and [PiE2E]::ClassOf($front) -eq "#32770") { $dialog = $front }
            }
            if ($dialog -eq [IntPtr]::Zero) {
                $results.Add([pscustomobject]@{ Case = "${kind}: opens"; Result = "FAIL"; Expected = "a dialog in front"; Actual = "none"; Polls = $i })
            } else {
                Start-Sleep -Milliseconds 1500
                $dialogPid = [uint32]0
                [PiE2E]::Target = $dialog
                [PiE2E]::TargetThread = [PiE2E]::GetWindowThreadProcessId($dialog, [ref]$dialogPid)
                # The name field gets the focus only once the dialog is complete.
                for ($i = 0; $i -lt 40 -and [PiE2E]::ClassOf([PiE2E]::FocusedControl()) -ne "Edit"; $i++) { Start-Sleep -Milliseconds 250 }
                Start-Sleep -Milliseconds 300
                Write-Host "${kind}: focus on '$([PiE2E]::ClassOf([PiE2E]::FocusedControl()))', process $((Get-Process -Id $dialogPid).ProcessName) $dialogPid (the page: $targetPid)"
                $typed = "teh sone vieleicht2"
                [PiE2E]::TypeText($typed)
                Start-Sleep -Milliseconds 700
                $name = [PiE2E]::FocusedControlText()
                $results.Add([pscustomobject]@{ Case = "${kind}: every letter arrives"; Result = $(if ($name.Length -ge $typed.Length -and $name.EndsWith("2")) { "PASS" } else { "FAIL" });
                    Expected = (Show $typed); Actual = (Show $name); Polls = 1 })
                [PiE2E]::Cancel($dialog)
                Start-Sleep -Milliseconds 700
                [PiE2E]::Target = $page0; [PiE2E]::TargetThread = $thread0
                [void][PiE2E]::Focus($page0)
            }
        }
        Write-Host ""
        Write-Host "App: $App, $Field field (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
        Write-Host "Popup visible while typing: $popupSeen" -ForegroundColor Cyan
        $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
        return
    }

    # 0. The bar stays up from letter to letter
    Clear-Field
    $steadyWord = if ($Language -eq "de") { "gewechselt" } else { "wonderful" }
    [PiE2E]::TypeText("1 " + $steadyWord.Substring(0, 2)); Settle 1500 ("1 " + $steadyWord.Substring(0, 2))
    $steady = "no popup"
    if ([PiE2E]::WatchPopup($targetPid)) {
        foreach ($letter in $steadyWord.Substring(2).ToCharArray()) { [PiE2E]::TypeText("$letter"); Start-Sleep -Milliseconds 120 }
        $steady = [PiE2E]::PopupGaps()
    }
    $results.Add([pscustomobject]@{ Case = "the popup stays from letter to letter"; Result = $(if ($steady -eq "stayed") { "PASS" } else { "FAIL" });
        Expected = "stayed"; Actual = $steady; Polls = 1 })

    # 1. Word + Space -> correction
    Clear-Field
    if ($prefix) { [PiE2E]::TypeWord($prefixWord); [PiE2E]::Tap(0x20) }
    [PiE2E]::TypeWord($word)
    # A browser just started can hang for seconds on its first letters. A
    # Space in that time leaves the word alone on purpose (the text is behind
    # the keys), so the field has to show the word first.
    for ($i = 0; $i -lt 200 -and "$(& $script:ReadText)" -cnotlike "*$word*"; $i++) { Start-Sleep -Milliseconds 50 }
    Settle 500
    $popupSeen = [PiE2E]::IsPopupVisible($targetPid)
    if ($PopupScreenshot -and $popupSeen) {
        Add-Type -AssemblyName System.Drawing
        $r = [PiE2E]::PopupRect($targetPid)
        $shot = New-Object System.Drawing.Bitmap(($r.Right - $r.Left), ($r.Bottom - $r.Top))
        $g = [System.Drawing.Graphics]::FromImage($shot)
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $shot.Size)
        $shot.Save($PopupScreenshot)
        $g.Dispose(); $shot.Dispose()
    } elseif ($PopupScreenshot) {
        # No popup: the whole screen instead, to see what took the keys.
        Add-Type -AssemblyName System.Drawing, System.Windows.Forms
        $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $shot = New-Object System.Drawing.Bitmap($b.Width, $b.Height)
        $g = [System.Drawing.Graphics]::FromImage($shot)
        $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $shot.Size)
        $shot.Save($PopupScreenshot)
        $g.Dispose(); $shot.Dispose()
    }
    [PiE2E]::Tap(0x20)   # Space
    Settle 700
    # Outside Word, this is typed at the very start of the field - a
    # sentence start, so the correction comes out capitalized ("The ").
    $expectedCorrection = $corrected
    if (-not $prefix) { $expectedCorrection = $corrected.Substring(0, 1).ToUpper() + $corrected.Substring(1) }
    Check "$word + Space -> correction" "$prefix$expectedCorrection "

    # 2. Immediate Backspace -> revert to what was typed
    [PiE2E]::Tap(0x08)
    Settle 700
    Check "then Backspace -> revert" "$prefix$word"
    # Both in the diagnostics file (the test turned recording on) - in the
    # diagnostics build. A word that only changed its case ("haus" ->
    # "Haus") is recorded as "casing".
    if ($diagnosticsBuild) {
        $recordedKind = if ($word -ieq $expectedCorrection) { "casing" } else { "correct" }
        Check-Recorded "diagnostics: the correction recorded" @($recordedKind, "space", $word, $expectedCorrection)
        Check-Recorded "diagnostics: the undo recorded" @("undo", $recordedKind, $word, $expectedCorrection)
    }

    # Then Space keeps it rather than correcting it again: kept once. A word
    # is learned the third time it's kept (LearnedWords::kTimesToLearn),
    # quietly - no notice. So typed again it's still corrected, twice;
    # undone and kept a third time, it's learned and stays. Any existing
    # learned words are put back right after.
    [PiE2E]::Tap(0x20)
    Settle 700
    Check "then Space -> kept as typed" "$prefix$word "
    # What became of the undone word: kept exactly as typed.
    if ($diagnosticsBuild) { Check-Recorded "diagnostics: the kept word recorded" @("undone", "kept", $word, $expectedCorrection) }
    Check-Kept "kept once" $word 1
    [PiE2E]::TypeWord($word)
    [PiE2E]::Tap(0x20)
    Settle 700
    Check "typed again -> still corrected" "$prefix$word $corrected "
    [PiE2E]::Tap(0x08); Settle 700 "$prefix$word $word"
    [PiE2E]::Tap(0x20); Settle 700 "$prefix$word $word "
    Check-Kept "undone and kept again -> not learned yet" $word 2
    [PiE2E]::TypeWord($word)
    [PiE2E]::Tap(0x20)
    Settle 700
    Check "typed a third time -> still corrected" "$prefix$word $word $corrected "
    [PiE2E]::Tap(0x08); Settle 700 "$prefix$word $word $word"
    [PiE2E]::Tap(0x20); Settle 700 "$prefix$word $word $word "
    Check-Kept "undone and kept a third time -> learned" $word 3
    [PiE2E]::TypeWord($word)
    [PiE2E]::Tap(0x20)
    Settle 700
    Check "typed a fourth time -> stays" "$prefix$word $word $word $word "
    & $script:restoreLearned

    # An undone word that's edited instead: the diagnostics file says what
    # it became, read from the text (the last letter deleted and typed
    # again, so the word is the same but was edited - and Space corrects it
    # again, which is what "edited" then reports). After "1 " so the
    # sentence start stays out of it.
    if ($diagnosticsBuild) {
        Clear-Field
        [PiE2E]::TypeText("1 $word"); [PiE2E]::Tap(0x20); Settle 700
        $seen = (Get-FocusedText).TrimEnd().Split(" ")[-1]
        [PiE2E]::Tap(0x08); Settle 700
        Check "edited undo: Backspace -> revert" "1 $word"
        [PiE2E]::Tap(0x08); Settle 400
        [PiE2E]::TypeText($word.Substring($word.Length - 1)); Settle 400
        [PiE2E]::Tap(0x20); Settle 700
        $final = (Get-FocusedText).TrimEnd().Split(" ")[-1]
        Check-Recorded "diagnostics: the edited word recorded" @("undone", "edited", $word, $seen, $final)
        # Edited after the undo: not kept, so nothing learned ("Accout").
        Check-Kept "edited undo: nothing kept" $word 0
    }

    # Shortcuts: off by default; turned on, Space writes the shipped one
    # out, Backspace right after brings the shortcut back, and an own one
    # from the user's file works too (in both languages).
    $previousShortcuts = [PiE2E]::SetSharedField(48, 1)
    if ($previousShortcuts -ge 0) {
        [IO.File]::WriteAllText($shortcutsPath, "btw`tby the way`n", (New-Object Text.UTF8Encoding($false)))
        # The tray sees the file change and tells the text service to re-read it.
        Start-Sleep -Milliseconds 1200
        if ($Language -eq "de") {
            $shortcutTyped = "mfg"
            $shortcutExpansion = "Mit freundlichen Gr$([char]0x00FC)$([char]0x00DF)en"
        } else {
            $shortcutTyped = "brgds"
            $shortcutExpansion = "Best regards"
        }
        Clear-Field
        [PiE2E]::TypeText("1 $shortcutTyped"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "shortcut: $shortcutTyped + Space -> written out" "1 $shortcutExpansion "
        [PiE2E]::Tap(0x08); Settle 700
        Check "shortcut: then Backspace -> the shortcut back" "1 $shortcutTyped"
        Clear-Field
        [PiE2E]::TypeText("1 btw"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "shortcut: an own one from the user's file" "1 by the way "
        & $script:restoreShortcuts
        $previousShortcuts = -1
        & $script:restoreLearned
        Start-Sleep -Milliseconds 800
        Clear-Field
        [PiE2E]::TypeText("1 btw"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "shortcut: off again -> left alone (an abbreviation)" "1 btw "
    }

    # 3. Tab is the app's, with a correction on offer or without: on to the
    # next thing on the page (the first button), and back with Shift+Tab. The
    # word stays as typed, no space, nothing kept.
    if ($Field -eq "textarea") {
        $plainWord = if ($languageValue -eq 1) { "und" } else { "and" }
        foreach ($tabWord in @($word, $plainWord)) {
            Clear-Field
            [PiE2E]::TypeText("1 $tabWord"); Settle 300
            [PiE2E]::Tap(0x09); Settle 500   # Tab
            Check-PopupHidden "$tabWord + Tab: popup gone"
            [PiE2E]::Chord(0x10, 0x09); Settle 500
            Check "$tabWord + Tab: moved on, no space" "1 $tabWord"
            Check-Kept "$tabWord + Tab: nothing kept" $tabWord 0
        }
    }
    Settle 300

    # Contractions: typed with their apostrophe, they're left alone; the
    # English fragment without "'t" is finished. After "1 " so sentence-start
    # capitalization stays out of it.
    if ($languageValue -eq 1) {
        $contractionCases = @(, @("geht's", "geht's"))
        # Typos are judged on the keyboard actually in use: on QWERTZ, the
        # u-umlaut key is next to "p", so "fpt" is "fuer" with two slips
        # (US QWERTY would make it "for").
        if ([PiE2E]::IsGermanLayout()) { $contractionCases += , @("fpt", ("f" + [char]0x00FC + "r")) }
    }
    else { $contractionCases = @(@("didn't", "didn't"), @("it's", "it's"), @("we're", "we're"), @("didn", "didn't"), @("i'm", "I'm")) }
    # An apostrophe in front of a word is an opening quote, not part of the
    # word. (Not in Word: it turns that one into a low opening quote.)
    if ($languageValue -eq 0 -and $App -ne "word") { $contractionCases += , @("'teh", "'the") }
    foreach ($case in $contractionCases) {
        Clear-Field
        [PiE2E]::TypeText("1 " + $case[0]); [PiE2E]::Tap(0x20); Settle 700
        Check "contraction: $($case[0]) + Space" ("1 " + $case[1] + " ")
    }

    # Automatic language detection: with the tray on
    # this test's language, a sentence in the other language is still
    # corrected in its own language, and a common English word in a German
    # sentence is left alone. Not in Word (its own AutoCorrect fixes "teh").
    if ($App -ne "word") {
        if ($languageValue -eq 1) {
            # The language leaves the tray's only after three clear words:
            # "i" is still judged as German, "teh" no more.
            $languageCases = @(@("i think this is teh", "i think this is the"), @("das war echt nice", "das war echt nice"))
        } else {
            $languageCases = @(, @("ich glaube das ist vieleicht", "ich glaube das ist vielleicht"))
        }
        foreach ($case in $languageCases) {
            Clear-Field
            [PiE2E]::TypeText("1 " + $case[0]); [PiE2E]::Tap(0x20); Settle 700
            Check "other language: $($case[0])" ("1 " + $case[1] + " ")
        }
    }

    # Corrections on punctuation: ". , ! ? ; :" apply
    # a correction like Space and go in after it - typed with the layout's
    # own keys ("?" is Shift+sharp-s on German). A completion too, except on
    # "." and ":", which may follow an abbreviation.
    # Backspace right after gives the word back, and typing the mark again
    # keeps it (and learns it - put back right after).
    if ($App -eq "word") {
        # Word's own AutoCorrect fixes "teh" itself; a name it leaves alone.
        if ($languageValue -eq 1) { $punctuationCases = @(@("haus,", "Haus,")) } else { $punctuationCases = @(@("lucas,", "Lucas,")) }
    }
    elseif ($languageValue -eq 1) { $punctuationCases = @(@("haus,", "Haus,"), @("vieleicht?", "vielleicht?"), @("haus.", "Haus."), @("haus`"", "Haus`""), @("haus)", "Haus)"), @("geburtst,", "Geburtstag,"), @("geburtst`"", "Geburtstag`""), @("geburtst.", "geburtst.")) }
    else { $punctuationCases = @(@("teh,", "the,"), @("wnat?", "want?"), @("teh.", "the."), @("teh`"", "the`""), @("teh)", "the)"), @("hel,", "help,"), @("hel`"", "help`""), @("hel.", "hel."), @("hel:", "hel:")) }
    foreach ($case in $punctuationCases) {
        Clear-Field
        [PiE2E]::TypeText("1 " + $case[0]); Settle 700
        Check "punctuation: $($case[0])" ("1 " + $case[1])
    }
    $undoCase = $punctuationCases[0]
    $undoWord = $undoCase[0].Substring(0, $undoCase[0].Length - 1)
    $undoMark = $undoCase[0].Substring($undoCase[0].Length - 1)
    Clear-Field
    [PiE2E]::TypeText("1 " + $undoCase[0]); Settle 700
    [PiE2E]::Tap(0x08); Settle 700
    Check "punctuation: then Backspace -> $undoWord" ("1 " + $undoWord)
    [PiE2E]::TypeText($undoMark); Settle 700
    Check "punctuation: then '$undoMark' again -> kept" ("1 " + $undoCase[0])
    & $script:restoreLearned
    Settle 300

    # A mark typed right after a correction Space applied takes the place of
    # that space, as on a phone: "the " + "," -> "the,".
    $spaceWord = $punctuationCases[0][0].Substring(0, $punctuationCases[0][0].Length - 1)
    $spaceFixed = $punctuationCases[0][1].Substring(0, $punctuationCases[0][1].Length - 1)
    Clear-Field
    [PiE2E]::TypeText("1 $spaceWord"); [PiE2E]::Tap(0x20); Settle 500
    [PiE2E]::TypeText(","); Settle 700
    Check "punctuation after a correction: '$spaceWord' + Space + ','" ("1 $spaceFixed,")
    # Not a quote: after a space it opens something, so the space stays.
    Clear-Field
    [PiE2E]::TypeText("1 $spaceWord"); [PiE2E]::Tap(0x20); Settle 500
    [PiE2E]::TypeText("`""); Settle 700
    Check "quote after a correction: the space stays" ("1 $spaceFixed `"")
    # The same with a mark that takes Shift: Shift on its own is no key that
    # ends "right after the correction" (it was, and "the ?" kept its space).
    Clear-Field
    [PiE2E]::TypeText("1 $spaceWord"); [PiE2E]::Tap(0x20); Settle 500
    [PiE2E]::TypeText("?"); Settle 700
    Check "punctuation after a correction: '$spaceWord' + Space + '?'" ("1 ${spaceFixed}?")
    # A mark the key was eaten for always goes in, typed calmly or as fast as
    # keys come, right after the word or after the space of the correction.
    # A browser editor reports the space the app typed a moment later (an IPC
    # round trip); a mark inside that moment finds no space to take the
    # place of, passes, and lands after it - "the ." - rather than being
    # edited into a text the app hasn't caught up with (that crashed Edge).
    # So after the space, those editors may show either.
    $lagging = $Field -in @("prosemirror", "atlaskit", "slate", "lexical", "quill")
    foreach ($mark in @(".", ",")) {
        foreach ($speed in @(@(20, 40), @(8, 12))) {
            Clear-Field
            [PiE2E]::HoldMs = $speed[0]; [PiE2E]::GapMs = $speed[1]
            try { [PiE2E]::TypeText("1 $spaceWord"); [PiE2E]::Tap(0x20); [PiE2E]::TypeText($mark) }
            finally { [PiE2E]::HoldMs = 20; [PiE2E]::GapMs = 40 }
            Settle 900
            if ($lagging) {
                Check-Any "mark goes in: Space then '$mark' ($($speed[0]) ms)" @("1 $spaceFixed$mark", "1 $spaceFixed $mark")
            } else {
                Check "mark goes in: Space then '$mark' ($($speed[0]) ms)" ("1 $spaceFixed$mark")
            }
            Clear-Field
            [PiE2E]::HoldMs = $speed[0]; [PiE2E]::GapMs = $speed[1]
            try { [PiE2E]::TypeText("1 $spaceWord$mark") }
            finally { [PiE2E]::HoldMs = 20; [PiE2E]::GapMs = 40 }
            Settle 900
            Check "mark goes in: '$mark' right after the word ($($speed[0]) ms)" ("1 $spaceFixed$mark")
        }
    }

    # Esc closes the popup; Space then only adds a space - not corrected,
    # and not learned: typed again, the word is corrected as before. (The
    # pause before Esc: nobody presses it before they see the popup.)
    Clear-Field
    [PiE2E]::TypeText("1 $word"); Settle 500
    [PiE2E]::Tap(0x1B); Settle 400
    Check-PopupHidden "Esc: popup closed"
    [PiE2E]::Tap(0x20); Settle 700
    Check "Esc: then Space -> left alone" "1 $word "
    [PiE2E]::TypeWord($word); [PiE2E]::Tap(0x20); Settle 700
    Check "Esc: typed again -> corrected, not learned" "1 $word $corrected "

    # A digit ends the popup, as Esc does, and Space leaves the word alone.
    Clear-Field
    [PiE2E]::TypeText("1 $word"); Settle 500
    [PiE2E]::TypeText("2"); Settle 400
    Check-PopupHidden "digit: popup closed"
    [PiE2E]::Tap(0x20); Settle 700
    Check "digit: then Space -> left alone" "1 ${word}2 "

    # Ctrl tapped on its own takes the right word, and Backspace gives back
    # what was typed. Ctrl held isn't a tap, a shortcut neither (Clear-Field is
    # one, with this very popup showing), and with no right word the tap
    # does nothing ("hte": only "the" in the middle; "teh" has "Tehran" on the
    # right since the right slot is filled whenever it can be).
    if ($languageValue -eq 1) { $rightCase = @("geburtst", "Geburtstagsparty", "vieleicht") } else { $rightCase = @("hel", "hello", "hte") }
    Clear-Field
    [PiE2E]::TypeText("1 " + $rightCase[0]); Settle 500
    [PiE2E]::Tap(0x11); Settle 700
    Check "Ctrl tapped: the right word" ("1 " + $rightCase[1] + " ")
    [PiE2E]::Tap(0x08); Settle 700
    Check "Ctrl tapped: then Backspace -> typed word" ("1 " + $rightCase[0])
    Clear-Field
    [PiE2E]::TypeText("1 " + $rightCase[0]); Settle 500
    [PiE2E]::Hold(0x11, 600); Settle 500
    Check "Ctrl held: nothing" ("1 " + $rightCase[0])
    Clear-Field
    [PiE2E]::TypeText("1 " + $rightCase[2]); Settle 500
    [PiE2E]::Tap(0x11); Settle 500
    Check "Ctrl tapped, no right word: nothing" ("1 " + $rightCase[2])

    # A click on the bar: the middle takes the correction with a space (an
    # immediate Backspace undoes it), the left keeps the word as typed and
    # teaches it (see AcceptCandidate), the right takes the second word.
    # Where the segments are, the popup says itself (ClickPopup).
    function Click-Popup([int]$index, [string]$name) {
        $clicked = [PiE2E]::ClickPopup($targetPid, $index)
        if (-not $clicked) {
            $results.Add([pscustomobject]@{ Case = $name; Result = "FAIL"; Expected = "a click on segment $index"; Actual = "no popup, or no such segment"; Polls = 1 })
        }
        Settle 700
        return $clicked
    }
    Clear-Field
    [PiE2E]::TypeText("1 $word"); Settle 500
    if (Click-Popup 1 "click middle: $word -> $corrected") {
        Check "click middle: $word -> $corrected" "1 $corrected "
        [PiE2E]::Tap(0x08); Settle 700
        Check "click middle: then Backspace -> revert" "1 $word"
    }
    Clear-Field
    [PiE2E]::TypeText("1 $word"); Settle 500
    if (Click-Popup 0 "click left: $word kept as typed") {
        Check "click left: $word kept as typed" "1 $word "
        Check-Kept "click left: taught" $word 1
    }
    & $script:restoreLearned
    Clear-Field
    [PiE2E]::TypeText("1 " + $rightCase[0]); Settle 500
    if (Click-Popup 2 "click right: the second word") {
        Check "click right: the second word" ("1 " + $rightCase[1] + " ")
    }

    # Pasted text isn't typed: no popup for the word it ends in, Space
    # leaves it alone; typing on works as usual. The clipboard's text is put
    # back afterwards (e2e_sandbox.ps1 gives the sandbox a clipboard of its
    # own).
    $savedClipboard = Get-Clipboard -Format Text -Raw -ErrorAction SilentlyContinue
    try {
        Set-Clipboard -Value $word
        Clear-Field
        $recordedBeforePaste = Count-Recorded
        [PiE2E]::TypeText("1 "); [PiE2E]::Chord(0x11, 0x56); Settle 600   # Ctrl+V
        Check-PopupHidden "paste: no popup"
        [PiE2E]::Tap(0x20); Settle 700
        Check "paste: then Space -> left alone" "1 $word "
        # Nothing pasted reaches the diagnostics file (only what's
        # typed) - in the diagnostics build, where the file is written at all.
        if ($diagnosticsBuild) { Check-NothingRecorded "paste: nothing in the diagnostics file" $recordedBeforePaste }
        [PiE2E]::TypeWord($word); [PiE2E]::Tap(0x20); Settle 700
        Check "paste: then typed -> corrected" "1 $word $corrected "

        # Pasted English doesn't make what's typed next English (the language
        # comes only from what's typed). "nciht" is "nicht" in
        # German, "night" in English.
        if ($languageValue -eq 1) {
            $pastedEnglish = "Please check the build output and tell me what failed "
            Set-Clipboard -Value $pastedEnglish
            Clear-Field
            [PiE2E]::Chord(0x11, 0x56); Settle 600   # Ctrl+V
            [PiE2E]::TypeWord("nciht"); [PiE2E]::Tap(0x20); Settle 700
            Check "paste: English pasted, German typed -> German" ($pastedEnglish + "nicht ")
        }
    }
    finally {
        if ($savedClipboard) { Set-Clipboard -Value $savedClipboard }
    }

    # Ctrl+Z right after a key taught a word takes that keep back: undone and
    # kept until learned, then Ctrl+Z - kept twice again, and typed, the word
    # is corrected as before. Until learned, not three times: a word no list
    # knows is also learned when typed unchanged three times
    # (kTimesTypedToLearn), and each keep counts as one of those, as do its
    # earlier uses in this run - it may be learned at the second keep.
    Clear-Field
    [PiE2E]::TypeText("1 $word"); [PiE2E]::Tap(0x20); Settle 700 "1 $corrected "
    [PiE2E]::Tap(0x08); Settle 700 "1 $word"
    [PiE2E]::Tap(0x20); Settle 400 "1 $word "
    $textBefore = "1 $word "
    for ($round = 2; $round -le 3 -and (Get-Kept $word) -lt 3; $round++) {
        # The file is written a moment after the key (BackgroundWriter).
        Start-Sleep -Milliseconds 300
        if ((Get-Kept $word) -ge 3) { break }
        [PiE2E]::TypeWord($word); [PiE2E]::Tap(0x20); Settle 700 "$textBefore$corrected "
        [PiE2E]::Tap(0x08); Settle 700 "$textBefore$word"
        [PiE2E]::Tap(0x20); Settle 400 "$textBefore$word "
        $textBefore += "$word "
    }
    Check-Kept "undone and kept until learned" $word 3
    [PiE2E]::Chord(0x11, 0x5A); Settle 400   # Ctrl+Z
    Check-Kept "then Ctrl+Z -> kept twice again" $word 2
    Clear-Field
    [PiE2E]::TypeText("1 $word"); [PiE2E]::Tap(0x20); Settle 700
    Check "Ctrl+Z after a keep: corrected again" "1 $corrected "
    & $script:restoreLearned
    Settle 300

    # Text the app puts in itself, as an autocomplete does (F8 on the test
    # page): more letters at once than keys typed - no popup, and Space
    # leaves the word alone (only typed letters count).
    if ($isBrowser) {
        Clear-Field
        [PiE2E]::TypeText("1 " + $word.Substring(0, 1)); [PiE2E]::Tap(0x77); Settle 600   # F8
        Check "app autocomplete: word in" "1 $word"
        Check-PopupHidden "app autocomplete: no popup"
        [PiE2E]::Tap(0x20); Settle 700
        Check "app autocomplete: then Space -> left alone" "1 $word "
    }

    # Fast typing: keys at a fast typist's pace, Space right after the last
    # letter. Slower apps reported the last letter after
    # Space arrived; the correction then replaced a stale range, one
    # character off ("ggewechselt").
    if ($App -ne "word") {
        if ($languageValue -eq 1) { $fastCases = @(, @("ich habe gewchselt und das funktioneirt", "ich habe gewechselt und das funktioniert")) }
        else { $fastCases = @(, @("i think teh weahter is nice", "I think the weather is nice")) }
        foreach ($case in $fastCases) {
            Clear-Field
            [PiE2E]::HoldMs = 8; [PiE2E]::GapMs = 12
            try { [PiE2E]::TypeText("1 " + $case[0]); [PiE2E]::Tap(0x20) }
            finally { [PiE2E]::HoldMs = 20; [PiE2E]::GapMs = 40 }
            Settle 1200
            Check "fast typing: $($case[0])" ("1 " + $case[1] + " ")
            # The same with rollover: the next key (Space too) goes down
            # before the last one comes up, a key every 35 ms.
            Clear-Field
            [PiE2E]::TypeRolled("1 " + $case[0] + " ", 35)
            Settle 1200
            Check "rollover: $($case[0])" ("1 " + $case[1] + " ")
        }

        # A long word corrected: the replacement deletes one character per
        # step (StepwiseReplace), up to ten here, then writes the new word.
        # Typed calmly, fast, and with a mark instead of Space; once with a
        # capital typed with Shift (TypeText itself types small letters).
        if ($languageValue -eq 1) { $longCases = @(@("bearbietet", "bearbeitet", $false), @("bearbietet", "Bearbeitet", $true)) }
        else { $longCases = @(@("definately", "definitely", $false), @("accomodation", "accommodation", $false)) }
        foreach ($case in $longCases) {
            $typed = if ($case[2]) { $case[0].Substring(0, 1).ToUpper() + $case[0].Substring(1) } else { $case[0] }
            $typeWord = {
                if ($case[2]) { [PiE2E]::Chord(0x10, [uint16][char]$case[0].Substring(0, 1).ToUpper()); [PiE2E]::TypeText($case[0].Substring(1)) }
                else { [PiE2E]::TypeText($case[0]) }
            }
            Clear-Field
            [PiE2E]::TypeText("1 "); & $typeWord; [PiE2E]::Tap(0x20); Settle 900
            Check "long word: $typed + Space" ("1 " + $case[1] + " ")
            Clear-Field
            [PiE2E]::HoldMs = 8; [PiE2E]::GapMs = 12
            try { [PiE2E]::TypeText("1 "); & $typeWord; [PiE2E]::Tap(0x20) }
            finally { [PiE2E]::HoldMs = 20; [PiE2E]::GapMs = 40 }
            Settle 1200
            Check "long word fast: $typed + Space" ("1 " + $case[1] + " ")
            Clear-Field
            [PiE2E]::TypeText("1 "); & $typeWord; [PiE2E]::TypeText(","); Settle 900
            Check "long word: $typed + ','" ("1 " + $case[1] + ",")
        }
    }

    # In the middle of a line, not at its end: the last letter typed after
    # moving the caret back, then Space corrects at the caret and Backspace
    # undoes it there; the text after the caret stays. (Not in Word: its own
    # AutoCorrect fixes "teh".)
    if ($App -ne "word") {
        # First what the editor itself makes of a space typed right before a
        # space, with a word nothing corrects: that is what to expect.
        $plain = if ($languageValue -eq 1) { "und" } else { "and" }
        Clear-Field
        [PiE2E]::TypeText("1 $plain xyz"); Settle 300
        for ($i = 0; $i -lt 4; $i++) { [PiE2E]::Tap(0x25) }   # Left: to right after the word
        Settle 300
        [PiE2E]::Tap(0x20); Settle 700
        $native = "$(& $script:ReadText)"
        $gap = if ($native -eq "1 $plain  xyz") { "  " } else { " " }
        $head = $word.Substring(0, $word.Length - 1)
        $last = $word.Substring($word.Length - 1)
        Clear-Field
        [PiE2E]::TypeText("1 $head xyz"); Settle 300
        for ($i = 0; $i -lt 4; $i++) { [PiE2E]::Tap(0x25) }
        Settle 300
        [PiE2E]::TypeText($last); Settle 500
        Check-PopupShown "mid-line: popup for the word"
        [PiE2E]::Tap(0x20); Settle 700
        Check "mid-line: $word + Space -> correction, rest stays (editor keeps '$gap')" "1 $corrected${gap}xyz"
        [PiE2E]::Tap(0x08); Settle 700
        Check "mid-line: then Backspace -> revert" "1 $word xyz"
    }

    # Excluded app (src/common/app_exclusions.h): nothing happens; included
    # again: works again - both live, without restarting the app. Only the
    # registry is changed here: the tray notices and publishes the list,
    # the way it does for any change. The exclusion is undone in the
    # finally block below if anything fails.
    $exclusionsKey = "HKCU:\Software\PredictiveInput\ExcludedApps"
    $excludedExe = @{ chrome = "chrome.exe"; edge = "msedge.exe"; firefox = "firefox.exe"; notepad = "notepad.exe"; word = "winword.exe" }[$App]
    $script:undoExclusion = $null
    if (-not [PiE2E]::TrayPublishesExclusions()) {
        Write-Host "The tray app is an older build that doesn't publish the exclusion list - restart it; skipping the exclusion cases." -ForegroundColor Yellow
    } elseif (-not (Get-ItemProperty -Path $exclusionsKey -Name $excludedExe -ErrorAction SilentlyContinue)) {
        if (-not (Test-Path $exclusionsKey)) { New-Item -Path $exclusionsKey -Force | Out-Null }
        $script:undoExclusion = { Remove-ItemProperty -Path $exclusionsKey -Name $excludedExe -ErrorAction SilentlyContinue }
        New-ItemProperty -Path $exclusionsKey -Name $excludedExe -Value "e2e test" -PropertyType String | Out-Null
        Settle 300
        Clear-Field
        [PiE2E]::TypeText("1 $word"); Settle 400
        # The popup says directly whether the text service stays out - the
        # text alone could also be the app's own autocorrect.
        $popupShown = [PiE2E]::IsPopupVisible($targetPid)
        $results.Add([pscustomobject]@{ Case = "excluded app: no popup while typing"; Result = $(if ($popupShown) { "FAIL" } else { "PASS" });
            Expected = "hidden"; Actual = $(if ($popupShown) { "visible" } else { "hidden" }); Polls = 1 })
        [PiE2E]::Tap(0x20); Settle 700
        Check "excluded app: $word + Space left alone" "1 $word "
        & $script:undoExclusion
        $script:undoExclusion = $null
        Settle 300
        Clear-Field
        [PiE2E]::TypeText("1 $word"); [PiE2E]::Tap(0x20); Settle 700
        Check "included again: $word + Space -> correction" "1 $corrected "
    } else {
        Write-Host "$excludedExe is on the user's exclusion list - skipping the exclusion cases." -ForegroundColor Yellow
    }

    # 4-8. Sentence-start capitalization. Not in Word: Word capitalizes
    # sentence starts itself, which would mask whether we did.
    if ($App -ne "word") {
        if ($languageValue -eq 1) { $plain = "hallo"; $earlier = "ja"; $abbreviation = "z.b." }
        else { $plain = "hello"; $earlier = "yes"; $abbreviation = "e.g." }
        $capital = $plain.Substring(0, 1).ToUpper() + $plain.Substring(1)

        Clear-Field
        [PiE2E]::TypeText($plain); [PiE2E]::Tap(0x20); Settle 700
        Check "field start: $plain + Space" "$capital "
        [PiE2E]::Tap(0x08); Settle 700
        Check "then Backspace -> revert" $plain
        [PiE2E]::Tap(0x20); Settle 700
        Check "then Space -> stays lowercase" "$plain "

        # The same with the letters sent as text (VK_PACKET), as remote tools
        # (RustDesk) and on-screen keyboards type. Space comes as a key: a
        # Space sent as text isn't handled.
        Clear-Field
        [PiE2E]::TypePackets($plain); Settle 500
        Check-PopupShown "text input: popup for the first word"
        Clear-Field
        [PiE2E]::TypePackets($plain); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "text input: field start $plain + Space (key)" "$capital "
        Clear-Field
        [PiE2E]::TypePackets("1 $word"); Settle 500
        [PiE2E]::Tap(0x20); Settle 700
        Check "text input: $word + Space mid-text" "1 $corrected "

        Clear-Field
        # After "1 ", so the period itself (which corrects, and capitalizes at
        # a sentence start, like Space) leaves the first word alone.
        [PiE2E]::TypeText("1 $earlier. $plain"); [PiE2E]::Tap(0x20); Settle 700
        Check "after '.': $plain + Space" "1 $earlier. $capital "

        Clear-Field
        [PiE2E]::TypeText("1 $abbreviation $plain"); [PiE2E]::Tap(0x20); Settle 700
        Check "after '$abbreviation': stays lowercase" "1 $abbreviation $plain "

        # (Not in a ProseMirror or Quill editor: they turn "16. " into a numbered list.)
        if ($Field -ne "prosemirror" -and $Field -ne "atlaskit" -and $Field -ne "quill") {
            Clear-Field
            [PiE2E]::TypeText("16. $plain"); [PiE2E]::Tap(0x20); Settle 700
            Check "after '16.': stays lowercase" "16. $plain "
        }
    }

    # Enter is the app's and changes nothing: the word stays as typed and the
    # key goes through (an edit right in front of Enter lost the word in the
    # ProseMirror editor). Not in Word: its AutoCorrect fixes "teh" itself.
    if ($App -ne "word") {
        Clear-Field
        [PiE2E]::TypeText("1 $word"); [PiE2E]::Tap(0x0D); Settle 700
        $text = "$(& $script:ReadText)"
        # The line break can take a moment, see Settle.
        for ($i = 0; $i -lt 40 -and $Field -eq "textarea" -and -not $text.Contains("`n"); $i++) {
            Start-Sleep -Milliseconds 50
            $text = "$(& $script:ReadText)"
        }
        $ok = ($text.TrimEnd() -ceq "1 $word")
        if ($Field -eq "textarea") { $ok = $ok -and $text.Contains("`n") }
        $results.Add([pscustomobject]@{ Case = "Enter: word stays, and the line break goes in"; Result = $(if ($ok) { "PASS" } else { "FAIL" });
            Expected = (Show "1 $word`n"); Actual = (Show $text); Polls = 1 })
    }

    # Numbers: nothing to suggest, no popup.
    Clear-Field
    [PiE2E]::TypeText("1 2026"); Settle 500
    Check-PopupHidden "number: no popup"

    # Leaving the field with no Space, as a web app's next page does (the
    # popup must not stay in the air). These change the page, so they come last. Each one first
    # checks there is a popup to get rid of.
    if ($isBrowser) {
        # The field goes by itself, with no key and no click (F2 above; it
        # comes before the word, so the popup is up when it happens). Real
        # pauses here: Settle ends as soon as nothing changes, long before
        # the step runs.
        Clear-Field
        [PiE2E]::Tap(0x71); [PiE2E]::TypeText("1 $word"); Settle 500
        Check-PopupShown "the field loses the focus: popup up"
        Start-Sleep -Milliseconds 3200
        Check-PopupHidden "the field loses the focus: popup gone"
        [PiE2E]::Tap(0x71); Start-Sleep -Milliseconds 3300   # a new field to go on in

        [PiE2E]::Tap(0x71); [PiE2E]::TypeText("1 $word"); Settle 500
        Check-PopupShown "next page with a new field: popup up"
        Start-Sleep -Milliseconds 3200
        Check-PopupHidden "next page with a new field: popup gone"

        [PiE2E]::TypeText("1 $word"); Settle 500
        Check-PopupShown "next page by Enter: popup up"
        [PiE2E]::Tap(0x0D); Settle 600
        Check-PopupHidden "next page by Enter: popup gone"

        [PiE2E]::Tap(0x71); [PiE2E]::TypeText("1 $word"); Settle 500
        Check-PopupShown "next page without a field: popup up"
        Start-Sleep -Milliseconds 3200
        Check-PopupHidden "next page without a field: popup gone"
    }

    Clear-Field

    Write-Host ""
    Write-Host "App: $App (pid $targetPid) - DLL: $build" -ForegroundColor Cyan
    Write-Host "Popup visible while typing '$word': $popupSeen" -ForegroundColor Cyan
    $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
}
catch {
    # What ran so far, and why it stopped (e2e_sandbox.ps1 counts ABORTED
    # as a failure, sandbox_inside.ps1 runs the suite once more).
    Write-Host ""
    Write-Host "ABORTED: $($_.Exception.Message)" -ForegroundColor Red
    $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
    throw
}
finally {
    & $script:restoreLearned
    & $script:restoreShortcuts
    & $script:restoreDiagnostics
    if ($script:undoExclusion) { & $script:undoExclusion }
    [void][PiE2E]::SetSharedField(0, $previousLanguage)
    if ($previousLanguages -ge 0) { [void][PiE2E]::SetSharedField(52, $previousLanguages) }
    [void][PiE2E]::SetSharedField(4, $previousEnabled)
    if ($previousHighlight) {
        [void][PiE2E]::SetSharedField(16, $previousHighlight[0])
        [void][PiE2E]::SetSharedField(20, $previousHighlight[1])
    }
    if ($isBrowser) {
        # Only the throwaway test instance - matched by its own profile dir.
        Get-CimInstance Win32_Process -Filter "Name = '$browserExe'" |
            Where-Object { $_.CommandLine -like "*$WorkDir*" } |
            ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    } elseif ($App -eq "word" -and $null -ne $wordApp) {
        # Word's COM methods take these optional arguments by reference.
        $doNotSave = [ref]0   # wdDoNotSaveChanges
        if ($null -ne $wordDoc) { $wordDoc.Close($doNotSave) }
        $wordApp.Quit($doNotSave)
        [void][System.Runtime.InteropServices.Marshal]::ReleaseComObject($wordApp)
        # Quit returns before the process is gone; wait so a following run
        # doesn't find Word "already running".
        for ($i = 0; $i -lt 30 -and (Get-Process WINWORD -ErrorAction SilentlyContinue); $i++) {
            Settle 500
        }
    }
}
