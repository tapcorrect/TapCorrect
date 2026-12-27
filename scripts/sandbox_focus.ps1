<#
.SYNOPSIS
    Keeps Windows Sandbox's window from becoming the active one on this PC.
    Dot-sourced by e2e_sandbox.ps1; checked by sandbox_focus_test.ps1.

.DESCRIPTION
    While its window is active, Windows Sandbox moves this PC's mouse
    pointer wherever the guest moves its own, and it has the keyboard.
    Two things keep that from happening:

    - The window is marked "never activate" (WS_EX_NOACTIVATE) and put
      below all others as soon as it is there. Windows then passes it over
      when the window in front is closed or minimized, and a click on it
      doesn't activate it. The mark stays on the window, so it also holds
      while no script is running (a kept sandbox between two runs).
    - A program can still put it in front itself. A thread gives the focus
      back to the window that had it and puts the sandbox below again. It
      hears of a change of the window in front through an event, and looks
      by itself about every 15 ms too: Windows sends no such event for a
      window that was clicked before.

    The window is never minimized by this script. When someone minimizes
    it, the session inside stops drawing and nothing can be typed there
    (no foreground window, SendKeys refused), so it is shown again within
    a quarter of a second, without the focus and below all others.

    [SandboxFocus]::Start("WindowsSandbox")   the start of the process name
    [SandboxFocus]::Stop()
    [SandboxFocus]::Times                     how often it had to step in
    [SandboxFocus]::LongestMs                 the longest it took to step in
    [SandboxFocus]::Restored                  how often it was minimized and shown again
#>
Add-Type @"
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading;
public static class SandboxFocus {
    delegate bool EnumProc(IntPtr h, IntPtr l);
    delegate void EventProc(IntPtr hook, uint ev, IntPtr h, int obj, int child, uint thread, uint time);
    [StructLayout(LayoutKind.Sequential)] struct MSG { public IntPtr h; public uint m; public IntPtr w; public IntPtr l; public uint t; public int x; public int y; }
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr GetShellWindow();
    [DllImport("user32.dll")] static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int command);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc p, IntPtr l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool LockSetForegroundWindow(uint code);
    [DllImport("user32.dll")] static extern bool AttachThreadInput(uint a, uint b, bool attach);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] static extern IntPtr GetLong(IntPtr h, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] static extern IntPtr SetLong(IntPtr h, int index, IntPtr value);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int w, int t, uint flags);
    [DllImport("user32.dll")] static extern IntPtr SetWinEventHook(uint min, uint max, IntPtr module, EventProc p, uint pid, uint thread, uint flags);
    [DllImport("user32.dll")] static extern bool UnhookWinEvent(IntPtr hook);
    [DllImport("user32.dll")] static extern uint MsgWaitForMultipleObjects(uint count, IntPtr handles, bool all, uint ms, uint mask);
    [DllImport("user32.dll")] static extern bool PeekMessage(out MSG m, IntPtr h, uint min, uint max, uint remove);
    [DllImport("user32.dll")] static extern IntPtr DispatchMessage(ref MSG m);
    [DllImport("kernel32.dll")] static extern uint GetCurrentThreadId();

    const int ExStyle = -20;
    const long NoActivate = 0x08000000;

    static string prefix;
    static IntPtr previous = IntPtr.Zero;
    static Dictionary<uint, bool> known = new Dictionary<uint, bool>();
    static Thread thread;
    static volatile bool stop;
    // Kept referenced, or the garbage collector takes the callback away.
    static EventProc onForeground;
    public static volatile int Times = 0;
    public static volatile int LongestMs = 0;
    public static volatile int Restored = 0;

    public static bool Lock() { return LockSetForegroundWindow(1); }
    public static void Unlock() { LockSetForegroundWindow(2); }

    static bool IsSandbox(IntPtr h) {
        if (h == IntPtr.Zero) return false;
        uint pid;
        GetWindowThreadProcessId(h, out pid);
        bool sandbox;
        lock (known) if (known.TryGetValue(pid, out sandbox)) return sandbox;
        try { using (var p = Process.GetProcessById((int)pid)) sandbox = p.ProcessName.StartsWith(prefix, StringComparison.OrdinalIgnoreCase); }
        catch { return false; }
        lock (known) known[pid] = sandbox;
        return sandbox;
    }

    public static bool HasWindow() {
        bool found = false;
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            if (IsWindowVisible(h) && IsSandbox(h) && GetProcessName(h).StartsWith(prefix + "RemoteSession", StringComparison.OrdinalIgnoreCase)) found = true;
            return !found;
        }, IntPtr.Zero);
        return found;
    }

    static string GetProcessName(IntPtr h) {
        uint pid;
        GetWindowThreadProcessId(h, out pid);
        try { using (var p = Process.GetProcessById((int)pid)) return p.ProcessName; } catch { return ""; }
    }

    // Below all others, not moved, sized or activated; not waited for (the
    // window belongs to another program, which may be busy).
    static void PutBelow(IntPtr h) { SetWindowPos(h, new IntPtr(1), 0, 0, 0, 0, 0x4013); }

    static void MarkWindows() {
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            if (!IsWindowVisible(h) || !IsSandbox(h)) return true;
            // Minimized: shown again without activating it (SW_SHOWNOACTIVATE).
            if (IsIconic(h)) { Restored++; ShowWindow(h, 4); PutBelow(h); }
            long style = GetLong(h, ExStyle).ToInt64();
            if ((style & NoActivate) == 0) {
                SetLong(h, ExStyle, new IntPtr(style | NoActivate));
                PutBelow(h);
            }
            return true;
        }, IntPtr.Zero);
    }

    static void GiveTo(IntPtr window, IntPtr from) {
        SetForegroundWindow(window);
        if (GetForegroundWindow() != from) return;
        // Refused: the thread in front may always give the focus away, so
        // share its input for the moment of the call.
        uint pid, me = GetCurrentThreadId(), front = GetWindowThreadProcessId(from, out pid);
        if (!AttachThreadInput(me, front, true)) return;
        SetForegroundWindow(window);
        AttachThreadInput(me, front, false);
    }

    static void Look() {
        IntPtr h = GetForegroundWindow();
        if (!IsSandbox(h)) {
            if (h != IntPtr.Zero) previous = h;
            return;
        }
        var clock = Stopwatch.StartNew();
        Times++;
        if (previous != IntPtr.Zero && IsWindow(previous) && !IsIconic(previous)) GiveTo(previous, h);
        // No window to go back to, or refused: the desktop.
        if (GetForegroundWindow() == h) GiveTo(GetShellWindow(), h);
        PutBelow(h);
        while (GetForegroundWindow() == h && clock.ElapsedMilliseconds < 200) Thread.Sleep(1);
        if (clock.ElapsedMilliseconds > LongestMs) LongestMs = (int)clock.ElapsedMilliseconds;
    }

    static void Run() {
        onForeground = delegate { Look(); };
        IntPtr hook = SetWinEventHook(3, 3, IntPtr.Zero, onForeground, 0, 0, 0);  // EVENT_SYSTEM_FOREGROUND
        var forget = Stopwatch.StartNew();
        var marked = new Stopwatch();
        while (!stop) {
            MsgWaitForMultipleObjects(0, IntPtr.Zero, false, 10, 0x04FF);
            MSG m;
            while (PeekMessage(out m, IntPtr.Zero, 0, 0, 1)) DispatchMessage(ref m);
            Look();
            // New windows four times a second: it goes through all of them.
            if (!marked.IsRunning || marked.ElapsedMilliseconds > 250) { MarkWindows(); marked.Restart(); }
            // Process ids are given out again.
            if (forget.ElapsedMilliseconds > 5000) { lock (known) known.Clear(); forget.Restart(); }
        }
        if (hook != IntPtr.Zero) UnhookWinEvent(hook);
    }

    public static void Start(string processPrefix) {
        if (thread != null) return;
        prefix = processPrefix;
        stop = false;
        Times = 0;
        LongestMs = 0;
        Restored = 0;
        thread = new Thread(Run);
        thread.IsBackground = true;
        thread.Start();
    }

    public static void Stop() {
        if (thread == null) return;
        stop = true;
        thread.Join(2000);
        thread = null;
    }
}
"@
