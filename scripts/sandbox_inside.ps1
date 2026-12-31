<#
.SYNOPSIS
    Runs inside Windows Sandbox (started by e2e_sandbox.ps1, never by hand):
    installs the Release build, starts the tray and runs the typing tests,
    writing everything to the results folder the host maps in.

.DESCRIPTION
    The repo is mapped read-only at C:\pi, the results folder read-write at
    C:\results. The sandbox is a fresh, throwaway Windows: whatever this
    installs and registers vanishes when it closes - which it does at the
    end (shutdown), so the host knows it's over even without the marker.

    With -Setup, the real installer is tested as an end user would get it:
    installed silently, the typing tests run against the installed copy,
    then uninstalled - and checked that nothing is left registered or
    running ("installer" in the summary). With -UpdateFiles as well, the
    installed copy then updates itself silently to a newer one through the
    update task, from a local stand-in for tapcorrect.com.
#>
param(
    # "app:language:field" entries, e.g. "edge:en:textarea".
    [string[]]$Suites = @(),
    # The installer to test (TapCorrect-Setup-*.exe), instead of
    # copying the build.
    [string]$Setup = "",
    # An older installer (PredictiveInput-Setup-*.exe) installed first, so
    # $Setup runs as an update of it.
    [string]$PreviousSetup = "",
    # The folder the older installer is put in (its /DIR=), e.g. one at a
    # drive root: the update must move to Program Files\TapCorrect.
    [string]$PreviousDir = "",
    # The build to copy from (its bin\ folder).
    [string]$Build = "C:\pi\build-release",
    # A Debug build: its debug C runtime (C:\pi\build\sandbox\crt) goes to
    # System32, and dbgmon.exe writes its OutputDebugString log to
    # C:\results\dbgmon.txt.
    [switch]$DebugLog,
    # The kept sandbox (e2e_sandbox.ps1 -Keep): stays open and runs each job
    # the host puts in C:\kept\<time>\job.json, until C:\kept\stop appears.
    [switch]$Kept,
    # A job's own results folder, and no shutdown after it (-Kept runs these).
    [string]$Results = "C:\results",
    [switch]$NoShutdown,
    # With -Setup: a folder with a newer installer, its signed manifest
    # (update.txt or update-diagnostics.txt) and version.txt. tapcorrect.com
    # is pointed at a local server for it (sandbox_update_server.ps1), and
    # the installed tray has to update itself silently through the update
    # task: no prompt, no notification, the tray back on the new version.
    [string]$UpdateFiles = ""
)
$ErrorActionPreference = "Stop"

if ($Kept) {
    $keptDir = "C:\kept"
    $lastBeat = [datetime]::MinValue
    while (-not (Test-Path (Join-Path $keptDir "stop"))) {
        if (((Get-Date) - $lastBeat).TotalSeconds -ge 2) {
            Set-Content -Path (Join-Path $keptDir "alive") -Value (Get-Date -Format o)
            $lastBeat = Get-Date
        }
        $job = Get-ChildItem $keptDir -Directory -ErrorAction SilentlyContinue | Sort-Object Name |
            Where-Object { (Test-Path (Join-Path $_.FullName "job.json")) -and -not (Test-Path (Join-Path $_.FullName "started")) } |
            Select-Object -First 1
        if (-not $job) { Start-Sleep -Milliseconds 500; continue }
        Set-Content -Path (Join-Path $job.FullName "started") -Value (Get-Date -Format o)
        $spec = Get-Content (Join-Path $job.FullName "job.json") -Raw | ConvertFrom-Json
        # Its own process, so the heartbeat keeps going while it runs.
        $run = Start-Process powershell.exe -ArgumentList "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            "C:\pi\scripts\sandbox_inside.ps1", "-Suites", (@($spec.Suites) -join ","), "-Build", $spec.Build,
            "-Results", $job.FullName, "-NoShutdown" -PassThru -WindowStyle Minimized
        while (-not $run.HasExited) {
            Set-Content -Path (Join-Path $keptDir "alive") -Value (Get-Date -Format o)
            Start-Sleep -Seconds 2
        }
        if (-not (Test-Path (Join-Path $job.FullName "done"))) { Set-Content -Path (Join-Path $job.FullName "done") -Value "done" }
    }
    Remove-Item (Join-Path $keptDir "stop"), (Join-Path $keptDir "alive") -ErrorAction SilentlyContinue
    shutdown /s /t 2
    exit 0
}

# -File passes "a,b" as one suite; it's two.
$Suites = @($Suites | ForEach-Object { $_ -split "," } | Where-Object { $_ })
$results = $Results
$jobStart = Get-Date
Start-Transcript -Path (Join-Path $results "inside.log") | Out-Null

$clsidKey = "HKLM:\SOFTWARE\Classes\CLSID\{E5007226-A15A-4617-8A76-10D3A5C06A99}"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$installerLog = Join-Path $results "installer.log"
Add-Type -Namespace PI -Name Win32Focus -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
[DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint process);'

# An Edge window (Chromium), started and focused until
# its browser process has the text service loaded; that process, or $null
# after 20 s. Each call gets a fresh profile, so it's a new process. With
# -WindowOnly, done as soon as its window is there (before an install).
function StartWithTextService([switch]$WindowOnly, [string]$Page = "about:blank") {
    $edge = Join-Path ${env:ProgramFiles(x86)} "Microsoft\Edge\Application\msedge.exe"
    $profileDir = Join-Path $env:TEMP ("stale-edge-" + [guid]::NewGuid().ToString("N"))
    $before = @(Get-Process msedge -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
    Start-Process -FilePath $edge -ArgumentList "--user-data-dir=`"$profileDir`"", "--no-first-run", "--no-default-browser-check",
        "--disable-features=msEdgeWelcomePage,msEdgeFRE", "--new-window", $Page
    # Long: on a busy PC the window comes to the front late.
    for ($i = 0; $i -lt 360; $i++) {
        Start-Sleep -Milliseconds 500
        $window = Get-Process msedge -ErrorAction SilentlyContinue |
            Where-Object { $before -notcontains $_.Id -and $_.MainWindowHandle -ne 0 } | Select-Object -First 1
        if (-not $window) { continue }
        [void][PI.Win32Focus]::SetForegroundWindow($window.MainWindowHandle)
        if ($WindowOnly) { return $window }
        if ($window.Modules | Where-Object { $_.ModuleName -eq "PredictiveInputTIP.dll" }) { return $window }
    }
    return $null
}

# A page with one text field whose text is also the window's title, so an app
# can be typed in across an update and read without touching it otherwise.
$typingPage = "C:\typing-page.html"
Set-Content -Path $typingPage -Encoding ASCII -Value ('<!DOCTYPE html><title>T:</title><textarea autofocus rows=8 cols=60 ' +
    'oninput="document.title=''T:''+this.value"></textarea><script>onfocus=()=>document.querySelector("textarea").focus()</script>')

# The versions of the text service (PredictiveInputText-<version>.dll) that
# process has loaded, in the order they came.
function TextServicesIn($process) {
    @((Get-Process -Id $process.Id -ErrorAction SilentlyContinue).Modules | ForEach-Object { $_.ModuleName } |
        Where-Object { $_ -like "PredictiveInputText-*.dll" } | ForEach-Object { $_ -replace '^PredictiveInputText-|\.dll$', '' })
}

# Which window has the keyboard, for a check that got no keys.
function InFront() {
    $id = [uint32]0
    [void][PI.Win32Focus]::GetWindowThreadProcessId([PI.Win32Focus]::GetForegroundWindow(), [ref]$id)
    $p = Get-Process -Id $id -ErrorAction SilentlyContinue
    return "$($p.ProcessName) $id '$($p.MainWindowTitle)'"
}

# Types into that page like a person, and what its field holds then.
function TypeIntoPage($process, [string]$text) {
    Add-Type -AssemblyName System.Windows.Forms
    # The text service is there before the page is.
    for ($i = 0; $i -lt 60 -and (Get-Process -Id $process.Id).MainWindowTitle -notlike "T:*"; $i++) { Start-Sleep -Milliseconds 500 }
    # Only a process that sent the last input may bring a window to the front,
    # or the keys go to the desktop: a key first that nothing uses.
    [System.Windows.Forms.SendKeys]::SendWait("{F15}")
    for ($i = 0; $i -lt 20; $i++) {
        [void][PI.Win32Focus]::SetForegroundWindow((Get-Process -Id $process.Id).MainWindowHandle)
        Start-Sleep -Milliseconds 700
        if ((InFront) -like "* $($process.Id) *") { break }
    }
    Start-Sleep -Milliseconds 800
    $front = InFront
    foreach ($c in $text.ToCharArray()) {
        [System.Windows.Forms.SendKeys]::SendWait([string]$c)
        Start-Sleep -Milliseconds 80
    }
    Write-Host "typed '$text' into $($process.Id): in front before $front, after $(InFront)"
    Start-Sleep -Milliseconds 1200
    return ((Get-Process -Id $process.Id).MainWindowTitle -replace '^T:', '' -replace ' - .*$', '')
}

# What the tray says about open apps (PredictiveInputTray.exe --stale-apps):
# "older|current <tab> exe <tab> name" lines.
function StaleApps([string]$tray) {
    $file = Join-Path $env:TEMP "stale-apps.txt"
    Remove-Item $file -ErrorAction SilentlyContinue
    $run = Start-Process -FilePath $tray -ArgumentList "--stale-apps", "`"$file`"" -Wait -PassThru
    # What was open, for a failed check (inside.log).
    $edges = @(Get-Process msedge -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 } |
        ForEach-Object { "$($_.Id) '$($_.MainWindowTitle)' started $($_.StartTime.ToString('HH:mm:ss.fff'))" })
    $listed = if (Test-Path $file) { @(Get-Content $file -Encoding UTF8) -join " | " } else { "" }
    Write-Host "stale-apps: exit $($run.ExitCode), listed: $listed; Edge windows: $($edges -join '; ')"
    if (Test-Path $file) { return @(Get-Content $file -Encoding UTF8) }
    return @()
}

# One line per check, in the typing tests' format (the host counts " PASS "
# and " FAIL ").
function Report([string]$name, [bool]$ok, [string]$detail = "") {
    Add-Content -Path $installerLog -Value ("{0,-50} {1}   {2}" -f $name, $(if ($ok) { "PASS" } else { "FAIL" }), $detail)
}

Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
// The tray's setup window (settings_window.cpp, ShowSetup), used by messages
// to the window, never the pointer. Control IDs from ControlId there.
public static class SetupUi {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc f, IntPtr l);
    [DllImport("user32.dll")] static extern int GetDlgCtrlID(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")] static extern IntPtr GetText(IntPtr h, uint msg, IntPtr w, StringBuilder s);
    static string TextOf(IntPtr h) { var s = new StringBuilder(512); GetText(h, 0x000D, (IntPtr)512, s); return s.ToString(); }
    // The window while it is the setup window: only that has "Next" (140).
    public static IntPtr Window() {
        IntPtr h = FindWindowW("TapCorrectSettings", null);
        return h != IntPtr.Zero && GetDlgItem(h, 140) != IntPtr.Zero ? h : IntPtr.Zero;
    }
    // From the settings (the tray's command 1017), its link clicked.
    public static void OpenAgain() {
        PostMessageW(FindWindowW("PredictiveInputTrayWindow", null), 0x0111, (IntPtr)1017, IntPtr.Zero);
        for (int i = 0; i < 40 && FindWindowW("TapCorrectSettings", null) == IntPtr.Zero; i++) System.Threading.Thread.Sleep(250);
        System.Threading.Thread.Sleep(500);
        IntPtr link = GetDlgItem(FindWindowW("TapCorrectSettings", null), 142);
        PostMessageW(link, 0x0201, (IntPtr)1, (IntPtr)0x000A000A);
        PostMessageW(link, 0x0202, IntPtr.Zero, (IntPtr)0x000A000A);
    }
    public static bool InFront() { return Window() != IntPtr.Zero && GetForegroundWindow() == Window(); }
    public static bool Shows(int id) { return IsWindowVisible(GetDlgItem(Window(), id)); }
    public static void Click(int id) {
        RECT r;
        IntPtr h = GetDlgItem(Window(), id);
        GetWindowRect(h, out r);
        IntPtr at = (IntPtr)(((r.Bottom - r.Top) / 2 << 16) | 10);
        PostMessageW(h, 0x0201, (IntPtr)1, at);
        PostMessageW(h, 0x0202, IntPtr.Zero, at);
    }
    // The check box of a language (400 to 499) by its name, 0 without one.
    public static int Language(string english, string german) {
        int found = 0;
        EnumChildWindows(Window(), (h, l) => {
            int id = GetDlgCtrlID(h);
            string text = id >= 400 && id < 500 ? TextOf(h) : "";
            if (text != "" && (text == english || text == german)) found = id;
            return found == 0;
        }, IntPtr.Zero);
        return found;
    }
}
"@
function SetupSetting([string]$name) { (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).$name }
function WaitForSetup([bool]$there) {
    for ($i = 0; $i -lt 60 -and (([SetupUi]::Window() -ne [IntPtr]::Zero) -ne $there); $i++) { Start-Sleep -Milliseconds 250 }
    return ([SetupUi]::Window() -ne [IntPtr]::Zero) -eq $there
}
function ScreenShot([string]$file) {
    try {
        Add-Type -AssemblyName System.Drawing, System.Windows.Forms
        $area = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
        $picture = New-Object System.Drawing.Bitmap $area.Width, $area.Height
        $g = [System.Drawing.Graphics]::FromImage($picture)
        $g.CopyFromScreen(0, 0, 0, 0, $picture.Size)
        $picture.Save((Join-Path $results $file))
        $g.Dispose(); $picture.Dispose()
    } catch { Write-Host "picture ${file}: $_" }
}

# Watches for notifications while it runs: every visible window of the
# shell's notification hosts (ShellExperienceHost, ShellHost), or whose
# title says "notification" (a toast or balloon shows as "Neue
# Benachrichtigung" / "New notification"), that wasn't there when it
# started, one line each in $file. A background job; stop it with
# Stop-Job.
function StartNoticeWatcher([string]$file) {
    Remove-Item $file -ErrorAction SilentlyContinue
    Start-Job -ArgumentList $file -ScriptBlock {
        param($file)
        Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class NoticeWatch {
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    public static List<string> Scan() {
        var found = new List<string>();
        EnumWindows((h, l) => {
            if (!IsWindowVisible(h)) return true;
            var title = new StringBuilder(256);
            GetWindowTextW(h, title, 256);
            string t = title.ToString();
            uint pid;
            GetWindowThreadProcessId(h, out pid);
            string process = "";
            try { process = System.Diagnostics.Process.GetProcessById((int)pid).ProcessName; } catch { }
            bool shell = process.Equals("ShellExperienceHost", StringComparison.OrdinalIgnoreCase) ||
                process.Equals("ShellHost", StringComparison.OrdinalIgnoreCase);
            if (shell || t.IndexOf("Benachrichtigung", StringComparison.OrdinalIgnoreCase) >= 0 ||
                t.IndexOf("notification", StringComparison.OrdinalIgnoreCase) >= 0) {
                found.Add(h.ToInt64() + " " + process + " '" + t + "'");
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
"@
        $baseline = @([NoticeWatch]::Scan())
        Add-Content -Path "$file.baseline" -Value ($baseline -join "; ")
        while ($true) {
            foreach ($window in [NoticeWatch]::Scan()) {
                if ($baseline -notcontains $window) { Add-Content -Path $file -Value "$(Get-Date -Format HH:mm:ss.fff) $window" }
            }
            Start-Sleep -Milliseconds 200
        }
    }
}

# Smart App Control in this throwaway Windows: some sandboxes start with it on
# (state 1) and block every unsigned file, ours included; others in evaluation
# (2), where everything runs. Turned off here so a run doesn't depend on which
# one we got; only this sandbox is affected, it vanishes when it closes.
$ciKey = "HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy"
$sacBefore = (Get-ItemProperty -Path $ciKey -ErrorAction SilentlyContinue).VerifiedAndReputablePolicyState
Set-ItemProperty -Path $ciKey -Name VerifiedAndReputablePolicyState -Value 0 -Type DWord
$ciTool = cmd /c "echo.| CiTool.exe -r 2>&1"
Write-Host "Smart App Control in the sandbox: was $sacBefore, now off (CiTool -r: $($ciTool -join ' '))"
# What the apps here run as: the text service writes no files from an app
# run as administrator under UAC (process_security.h).
$lua = (Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System" -ErrorAction SilentlyContinue).EnableLUA
$label = (whoami /groups | Select-String "S-1-16-" | Select-Object -First 1) -replace '\s{2,}', ' '
Write-Host "UAC (EnableLUA): $lua; this script: $label"

# A crash of the app under test (ours is loaded into it) leaves a dump in the
# results folder: Windows Error Reporting's LocalDumps for every process in
# this throwaway Windows, and Edge's own crash reporter's dumps (it keeps
# them in its profile; copied after the suites). Read them on the host with
# symresolve.exe --dump.
$dumps = Join-Path $results "dumps"
New-Item -ItemType Directory -Force -Path $dumps | Out-Null
$werKey = "HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps"
New-Item -Path $werKey -Force | Out-Null
Set-ItemProperty -Path $werKey -Name DumpFolder -Value $dumps -Type String
Set-ItemProperty -Path $werKey -Name DumpType -Value 2 -Type DWord
Set-ItemProperty -Path $werKey -Name DumpCount -Value 5 -Type DWord

try {
    if ($UpdateFiles) {
        # tapcorrect.com is this Windows itself from now on: a certificate
        # for it, trusted here, and the local server. The manifest is served
        # only once the test is ready for it (C:\update-live gets it then):
        # until then the tray finds nothing.
        $live = "C:\update-live"
        New-Item -ItemType Directory -Force -Path $live | Out-Null
        Copy-Item (Join-Path $UpdateFiles "*.exe") $live
        $cert = New-SelfSignedCertificate -DnsName "tapcorrect.com" -CertStoreLocation "Cert:\LocalMachine\My" -NotAfter (Get-Date).AddDays(2)
        $rootStore = New-Object Security.Cryptography.X509Certificates.X509Store("Root", "LocalMachine")
        $rootStore.Open("ReadWrite"); $rootStore.Add($cert); $rootStore.Close()
        netsh http add sslcert ipport=0.0.0.0:443 certhash=$($cert.Thumbprint) "appid={5b0bd0c1-6a5c-4b1e-9d0e-3f7c1a2b9e41}" | Out-Null
        Add-Content -Path "$env:WINDIR\System32\drivers\etc\hosts" -Value "`r`n127.0.0.1 tapcorrect.com"
        Start-Process powershell.exe -ArgumentList "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "C:\pi\scripts\sandbox_update_server.ps1",
            "-Root", $live, "-Log", (Join-Path $results "update-server.log") -WindowStyle Hidden
        Start-Sleep -Seconds 2
    }
    if ($Setup) {
        # A new install goes to Program Files\TapCorrect; an update stays in
        # the folder the old version was installed to if that's directly
        # under Program Files, and moves to Program Files\TapCorrect from
        # anywhere else.
        $install = Join-Path $env:ProgramFiles $(if ($PreviousSetup -and -not $PreviousDir) { "PredictiveInput" } else { "TapCorrect" })
        if ($PreviousSetup) {
            $previousArgs = @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$results\setup-previous.log`"")
            if ($PreviousDir) {
                $previousArgs += "/DIR=`"$PreviousDir`""
            } else {
                # The first versions' folder, where their users still have it: a
                # newer installer goes there only over a copy that is there.
                $known = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1"
                New-Item $known -Force | Out-Null
                Set-ItemProperty $known -Name "Inno Setup: App Path" -Value $install
            }
            $process = Start-Process -FilePath $PreviousSetup -ArgumentList $previousArgs -PassThru
            $process.WaitForExit()
            Report "upgrade: old version installed" ($process.ExitCode -eq 0) "$($process.ExitCode)"
            # Its tray is up (a silent install starts it); the new installer
            # closes it, as an update from the tray menu does.
            Start-Sleep -Seconds 3
            # An app open across the update keeps the old text service; the
            # new tray has to name it (stale_apps.h).
            $openAcross = StartWithTextService
            Report "upgrade: an open app has the old text service" ($null -ne $openAcross)
            $settings = Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue
            $colorBefore = "$($settings.HighlightColor),$($settings.HighlightStrong)"
        }
        else {
            # A first install: an app already open can't get the text service
            # until it restarts; the tray has to name it (FindNotYetActive).
            $openBefore = StartWithTextService -WindowOnly
            Report "install: an app is open before it" ($null -ne $openBefore)
            Start-Sleep -Seconds 2
        }
        # Not -Wait: that also waits for every descendant, and a silent
        # install starts the tray (PredictiveInput.iss, "Check: WizardSilent"),
        # which never exits. WaitForExit waits for the installer alone.
        $process = Start-Process -FilePath $Setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
            "/LOG=`"$results\setup.log`"" -PassThru
        $process.WaitForExit()
        Report "install: exit code" ($process.ExitCode -eq 0) "$($process.ExitCode)"
        $dll = Join-Path $install "PredictiveInputTIP.dll"
        $registered = (Get-ItemProperty -Path "$clsidKey\InprocServer32" -ErrorAction SilentlyContinue).'(default)'
        Report "install: text service registered" ($registered -eq $dll) "$registered"
        $autostart = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
        Report "install: starts with Windows" ($autostart -eq "`"$install\PredictiveInputTray.exe`"") "$autostart"
        $programs = "$env:ProgramData\Microsoft\Windows\Start Menu\Programs"
        Report "install: start menu entry" (Test-Path "$programs\TapCorrect.lnk")
        Report "install: no start menu entry under the old name" (-not (Test-Path "$programs\PredictiveInput.lnk"))
        $uninstallKey = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1"
        $listedAs = (Get-ItemProperty -Path $uninstallKey -ErrorAction SilentlyContinue).DisplayName
        Report "install: listed as TapCorrect in installed apps" ($listedAs -eq "TapCorrect") "$listedAs"
        # Shortcuts (text_shortcuts.h) are off unless the installer's task is checked.
        $expand = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).ExpandShortcuts
        Report "install: shortcuts off by default" (-not $expand) "$expand"
        # The update task (update_task.h): the system account runs the
        # installed tray; signed-in users may start it, never change it.
        $task = Get-ScheduledTask -TaskName "TapCorrect Update" -ErrorAction SilentlyContinue
        $taskRunsAs = if ($task) { $task.Principal.UserId } else { "" }
        $taskRuns = if ($task) { "$($task.Actions[0].Execute) $($task.Actions[0].Arguments)" } else { "" }
        Report "install: update task runs as the system account" ($taskRunsAs -in @("SYSTEM", "S-1-5-18")) "$taskRunsAs"
        Report "install: update task runs the installed tray" ($taskRuns -eq "$install\PredictiveInputTray.exe --install-update") "$taskRuns"
        if ($PreviousDir) {
            # Left as it was: its files are no longer registered or started.
            Report "upgrade: the custom folder is left alone" (Test-Path (Join-Path $PreviousDir "PredictiveInputTray.exe"))
        }
        # The color of the word Space takes (highlight_colors.h): a new user
        # starts with the strong Windows accent, everyone else keeps theirs,
        # the white from before included.
        $color = $null
        for ($i = 0; $i -lt 20 -and $null -eq $color; $i++) {
            $color = Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue
            if ($null -eq $color.HighlightColor) { $color = $null; Start-Sleep -Milliseconds 500 }
        }
        $colorIs = "$($color.HighlightColor),$($color.HighlightStrong)"
        if ($PreviousSetup) { Report "upgrade: the color stays as it was" ($colorIs -eq $colorBefore) "before $colorBefore, now $colorIs" }
        # With -UpdateFiles the older version is installed here: its default.
        elseif ($UpdateFiles) { $colorBefore = $colorIs }
        else { Report "install: the Windows accent is the color" ($colorIs -eq "6,1") $colorIs }
        # A new user's first start asks for the languages and the look; the
        # user of an older version is never asked. "Skip" (139) keeps what it
        # started with. (The older installer of -UpdateFiles may not ask yet.)
        if ($PreviousSetup) {
            Start-Sleep -Seconds 2
            Report "upgrade: no setup window" ([SetupUi]::Window() -eq [IntPtr]::Zero)
        }
        elseif (-not $UpdateFiles) {
            Report "setup window: a new user gets it" (WaitForSetup $true)
            $languages = SetupSetting "Languages"
            [SetupUi]::Click(139)
            Report "setup window: Skip closes it" (WaitForSetup $false)
            Report "setup window: Skip keeps the languages found" ($languages -gt 0 -and (SetupSetting "Languages") -eq $languages) "$languages"
        }
        elseif (WaitForSetup $true) { [SetupUi]::Click(139); Start-Sleep -Seconds 1 }
        if (-not $PreviousSetup) {
            $tray = Join-Path $install "PredictiveInputTray.exe"
            # The tray notes the install time at its first start (a silent
            # install starts it); give it a moment.
            $installedAt = $null
            for ($i = 0; $i -lt 20 -and -not $installedAt; $i++) {
                Start-Sleep -Milliseconds 500
                $installedAt = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).InstalledAt
            }
            Report "install: the install time is noted" ([int64]$installedAt -gt 0) "$installedAt"
            # The hint about a star on GitHub waits a week from here. (The
            # installer tested with -UpdateFiles is the older one.)
            if (-not $UpdateFiles) {
                $starSince = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).StarHintSince
                $age = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() - [int64]$starSince
                Report "star hint: the week starts with the install" ($age -ge 0 -and $age -lt 3600) "$age s ago"
            }
            # Windows loads a newly installed text service into an app that
            # is already open once it has the focus again (Edge here): then
            # it's current and needs no restart. Only an app that really runs
            # without it is "notyet" and named in the notice - never one that
            # has it.
            $edgeState = @(StaleApps $tray | Where-Object { $_ -like "*msedge.exe*" }) -join "; "
            Report "install: the app open before it has it or is named" ($edgeState -match "^(current|notyet)") $edgeState
            # No notice any more: an older tray noted the one it showed here,
            # this one names such apps only in its menu. It was due about
            # 10 s after the tray's first start.
            Start-Sleep -Seconds 12
            $noticeVersion = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeVersion
            Report "install: no notice" (-not $noticeVersion) "$noticeVersion"
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 2
            $restarted = StartWithTextService
            $after = @(StaleApps $tray)
            Report "install: after a restart it has it" ($null -ne $restarted -and ($after -join " ") -like "*current*msedge.exe*" -and ($after -join " ") -notlike "*notyet*msedge*") ($after -join "; ")
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            # The notice would keep the foreground from every suite (below).
            Get-Process ShellExperienceHost, ShellHost -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 3
        }
        if ($PreviousSetup) {
            $tray = Join-Path $install "PredictiveInputTray.exe"
            $older = @(StaleApps $tray | Where-Object { $_ -like "older*" })
            Report "upgrade: the app open across it is named as old" (($older -join " ") -like "*msedge.exe*") ($older -join "; ")
            # No restart notice from the new tray (the old one may have
            # noted its own first-install notice): an older tray showed it
            # about 10 s after its first start of a new version.
            $version = [regex]::Match((Split-Path -Leaf $Setup), '[0-9]+(\.[0-9]+)+').Value
            Start-Sleep -Seconds 12
            $noticeVersion = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeVersion
            Report "upgrade: no restart notice" ($noticeVersion -ne $version) "$noticeVersion"
            # Every Edge process goes, so the next window is a new browser.
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 2
            $restarted = StartWithTextService
            $after = @(StaleApps $tray)
            Report "upgrade: after a restart it's current" ($null -ne $restarted -and ($after -join " ") -like "*current*msedge.exe*" -and ($after -join " ") -notlike "*older*") ($after -join "; ")
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            # The restart notice stays in front in this throwaway Windows and
            # keeps the foreground from every suite (Esc, waiting and
            # bringing the console to the front don't help). The process that
            # shows notifications is restarted by Windows at once; the notice
            # goes.
            Get-Process ShellExperienceHost, ShellHost -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            Start-Sleep -Seconds 3
        }
    }
    else {
        # A local copy: the text service is loaded into every app, so it
        # shouldn't depend on the mapped folder staying reachable.
        # In the kept sandbox each run gets a folder of its own: the previous
        # run's DLL is still loaded (Explorer), and its tray still runs.
        $install = if ($NoShutdown) { "C:\PredictiveInput-" + (Get-Date -Format "yyyyMMddHHmmss") } else { "C:\PredictiveInput" }
        if ($NoShutdown) { Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force }
        New-Item -ItemType Directory -Force -Path $install | Out-Null
        Copy-Item "$Build\bin\PredictiveInputTIP.dll", "$Build\bin\PredictiveInputText.dll", "$Build\bin\PredictiveInputTray.exe" $install
        Copy-Item "$Build\bin\dictionaries" $install -Recurse -Force
        $dll = Join-Path $install "PredictiveInputTIP.dll"
        if ($DebugLog) {
            Copy-Item "C:\pi\build\sandbox\crt\*.dll" "$env:WINDIR\System32" -Force
            Copy-Item "$Build\bin\dbgmon.exe" $install
            $dbgmon = Start-Process -FilePath (Join-Path $install "dbgmon.exe") -RedirectStandardOutput (Join-Path $results "dbgmon.txt") -PassThru -WindowStyle Hidden
            Write-Host "dbgmon started (pid $($dbgmon.Id))"
        }

        $regsvr32 = Join-Path $env:WINDIR "System32\regsvr32.exe"
        $registration = Start-Process -FilePath $regsvr32 -ArgumentList "/s", "`"$dll`"" -Wait -PassThru
        Write-Host "regsvr32 exit code: $($registration.ExitCode)"
        if ($registration.ExitCode -ne 0) { throw "Registering the text service failed ($($registration.ExitCode))." }
        # The bar in colors of the user's own: the picture each suite takes
        # of it has to show them (below). An installed copy keeps the defaults.
        # The languages too, or the tray would ask a new user for them.
        $look = "HKCU:\Software\PredictiveInput"
        if (-not (Test-Path $look)) { New-Item $look -Force | Out-Null }
        foreach ($value in @{ Languages = 3; BarDesign = 9; BarOwnBackground = 0x204060; BarOwnText = 0xFFFFFF; BarOwnHighlight = 0xFFD400 }.GetEnumerator()) {
            Set-ItemProperty $look -Name $value.Key -Type DWord -Value $value.Value
        }
    }

    if ($UpdateFiles) {
        $tray = Join-Path $install "PredictiveInputTray.exe"
        $newVersion = (Get-Content (Join-Path $UpdateFiles "version.txt") -Raw).Trim()
        $uninstallKey = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{36ABD995-0287-4300-A3EF-2D60D7EECFA9}_is1"
        $autostartBefore = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray

        # The watcher has to see a notification when there is one: a balloon
        # from a throwaway process first. Windows now and then drops one sent
        # right after its icon was added, so it is sent up to four times; how
        # often it took is in the report.
        $notices = Join-Path $results "notices.txt"
        $watcher = StartNoticeWatcher $notices
        for ($i = 0; $i -lt 60 -and -not (Test-Path "$notices.baseline"); $i++) { Start-Sleep -Milliseconds 500 }
        $sent = 0
        while ($sent -lt 4 -and -not (Test-Path $notices)) {
            $sent++
            $balloon = Start-Process powershell.exe -PassThru -WindowStyle Hidden -ArgumentList "-NoProfile", "-Command",
                "Add-Type -AssemblyName System.Windows.Forms, System.Drawing; `$n = New-Object System.Windows.Forms.NotifyIcon; `$n.Icon = [System.Drawing.SystemIcons]::Information; `$n.Visible = `$true; for (`$i = 0; `$i -lt 90; `$i++) { if (`$i -eq 10) { `$n.ShowBalloonTip(5000, 'Control', 'The watcher has to see this.', 'Info') }; [System.Windows.Forms.Application]::DoEvents(); Start-Sleep -Milliseconds 100 }; `$n.Dispose()"
            for ($i = 0; $i -lt 30 -and -not (Test-Path $notices); $i++) { Start-Sleep -Milliseconds 500 }
        }
        if (-not $balloon.HasExited) { $balloon.WaitForExit(15000) | Out-Null }
        $control = if (Test-Path $notices) { "sent $sent time(s); " + (@(Get-Content $notices) -join "; ") } else { "" }
        Report "silent update: the watcher sees a test notification" ([bool]$control) $control
        Stop-Job $watcher; Remove-Job $watcher -Force
        Start-Sleep -Seconds 9
        Get-Process ShellExperienceHost -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 3

        # The manifest goes live, the tray is started afresh (its first check
        # comes a minute later), and an app stays open across the update.
        Copy-Item (Join-Path $UpdateFiles "update*.txt") $live
        $check = Join-Path $results "check-update.txt"
        Start-Process -FilePath $tray -ArgumentList "--check-update", "`"$check`"" -Wait
        $checked = if (Test-Path $check) { @(Get-Content $check) -join " | " } else { "" }
        Report "silent update: the signed test manifest is accepted" ($checked -like "*ok $newVersion*") $checked
        Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
        Start-Sleep -Seconds 1
        $watcher = StartNoticeWatcher $notices
        Start-Process -FilePath $tray
        $trayStarted = Get-Date
        $openAcross = StartWithTextService -Page "file:///$($typingPage.Replace('\', '/'))"
        Report "silent update: an app has the old text service" ($null -ne $openAcross)
        # Whether the older version already comes with the loader (src/loader):
        # then the open app changes over by itself, without a restart.
        $installedText = @(Get-ChildItem $install -Filter "PredictiveInputText-*.dll" | ForEach-Object { $_.Name })
        $changesOver = $installedText.Count -gt 0
        if ($changesOver) {
            $typed = TypeIntoPage $openAcross "ich weiss es vieleicht "
            ScreenShot "change-over-before.png"
            Report "change over: the old version corrects" ($typed -match "vielleicht") "$typed; loaded: $((TextServicesIn $openAcross) -join ', ')"
        }

        $starBefore = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).StarHintSince

        # The tray's first check, the task, the download and the install.
        $installed = ""
        for ($i = 0; $i -lt 300 -and $installed -ne $newVersion; $i++) {
            Start-Sleep -Seconds 1
            $installed = (Get-ItemProperty -Path $uninstallKey -ErrorAction SilentlyContinue).DisplayVersion
        }
        # Its entry is written before the installer ends, the update task's
        # note after it.
        for ($i = 0; $i -lt 60; $i++) {
            $lastUpdate = (Get-ItemProperty "HKLM:\SOFTWARE\PredictiveInput" -ErrorAction SilentlyContinue).LastUpdate
            if ($lastUpdate -or $installed -ne $newVersion) { break }
            Start-Sleep -Seconds 1
        }
        # The installer's log, from the system account's temp folder.
        $setupLogs = Join-Path $results "system-setup-logs"
        New-Item -ItemType Directory -Force -Path $setupLogs | Out-Null
        foreach ($temp in @("$env:WINDIR\SystemTemp", "$env:WINDIR\Temp")) {
            Get-ChildItem $temp -Filter "Setup Log*.txt" -ErrorAction SilentlyContinue | Copy-Item -Destination $setupLogs -ErrorAction SilentlyContinue
        }
        if ($installed -ne $newVersion) {
            # The same installer run as the system account without the tray in
            # between, to tell its own failure from the way it was started.
            $diag = "C:\diag"
            New-Item -ItemType Directory -Force -Path $diag | Out-Null
            $newSetup = (Get-ChildItem $live -Filter "*.exe" | Select-Object -First 1).FullName
            $action = New-ScheduledTaskAction -Execute "cmd.exe" -Argument "/c `"`"$newSetup`" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SYSTEMUPDATE=1 /LOG=`"$diag\setup.log`" & echo %errorlevel% > `"$diag\exit.txt`"`""
            Register-ScheduledTask -TaskName "PiDiag" -Action $action -User "SYSTEM" -RunLevel Highest -Force | Out-Null
            Start-ScheduledTask -TaskName "PiDiag"
            for ($i = 0; $i -lt 180 -and -not (Test-Path "$diag\exit.txt"); $i++) { Start-Sleep -Seconds 1 }
            Copy-Item "$diag\*" $setupLogs -ErrorAction SilentlyContinue
            Write-Host "Diagnostic install as SYSTEM: exit $(Get-Content "$diag\exit.txt" -ErrorAction SilentlyContinue)"
            Unregister-ScheduledTask -TaskName "PiDiag" -Confirm:$false
        }
        Report "silent update: installed by the update task" ($installed -eq $newVersion -and $lastUpdate -eq "$newVersion installed") "$installed after $([int]((Get-Date) - $trayStarted).TotalSeconds) s; LastUpdate: $lastUpdate"
        # The tray restarts itself on it, as the user.
        $newTray = $null
        for ($i = 0; $i -lt 60 -and -not $newTray; $i++) {
            Start-Sleep -Seconds 1
            $newTray = Get-CimInstance Win32_Process -Filter "Name = 'PredictiveInputTray.exe'" |
                Where-Object { $_.CreationDate -gt $trayStarted.AddSeconds(5) -and $_.CommandLine -notlike "*--*" } | Select-Object -First 1
        }
        $owner = if ($newTray) { (Invoke-CimMethod -InputObject $newTray -MethodName GetOwner).User } else { "" }
        # Not the update task's own process (the system account, session 0).
        $trays = @(Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Where-Object { $_.SessionId -ne 0 }).Count
        Report "silent update: the tray restarted itself on it" ($newTray -and $newTray.ExecutablePath -eq $tray -and $trays -eq 1) "$($newTray.ExecutablePath), $trays running"
        Report "silent update: the tray runs as the user" ($owner -eq $env:USERNAME) "$owner"
        # A default exclusion added after the older version reaches a list
        # that version already wrote, once (AppExclusions::EnsureDefaults).
        $excluded = $null
        for ($i = 0; $i -lt 10 -and -not $excluded; $i++) {
            $excluded = (Get-ItemProperty "HKCU:\Software\PredictiveInput\ExcludedApps" -ErrorAction SilentlyContinue)."keeperpasswordmanager.exe"
            if (-not $excluded) { Start-Sleep -Seconds 1 }
        }
        $revision = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).ExcludedAppsDefaults
        Report "silent update: new default exclusions added" ($excluded -eq "Keeper" -and $revision -ge 1) "$excluded, revision $revision"
        $settings = Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue
        $colorIs = "$($settings.HighlightColor),$($settings.HighlightStrong)"
        Report "silent update: the color stays as it was" ($colorIs -eq $colorBefore) "before $colorBefore, now $colorIs"
        $older = @(StaleApps $tray | Where-Object { $_ -like "older*" })
        if (-not $changesOver) {
            Report "silent update: the open app is named as old" (($older -join " ") -like "*msedge.exe*") ($older -join "; ")
        }
        else {
            # The same window, never closed: it goes on typing, and between two
            # words the new version takes over.
            Report "change over: the open app is not named as old" (($older -join " ") -notlike "*msedge.exe*") ($older -join "; ")
            $current = (Get-Content (Join-Path $install "current.txt") -Raw).Trim()
            Report "change over: the new version is the installed one" ($current -like "$newVersion*" -and (Test-Path (Join-Path $install "PredictiveInputText-$current.dll"))) $current
            $left = @(Get-ChildItem $install -Filter "PredictiveInputText-*.dll" | ForEach-Object { $_.Name })
            Report "change over: no older text service is left" ($left.Count -eq 1) ($left -join ", ")
            $before = TextServicesIn $openAcross
            # Without a pause: whichever version is there, every slip is
            # corrected, once, and no key is lost.
            $typed = TypeIntoPage $openAcross "und das ist vieleicht gut und das ist vieleicht neu und das ist vieleicht alt "
            Report "change over: typing on across it" ($typed -match "und das ist vielleicht gut und das ist vielleicht neu und das ist vielleicht alt ?$") $typed
            for ($i = 0; $i -lt 20 -and (TextServicesIn $openAcross) -notcontains $current; $i++) { Start-Sleep -Milliseconds 500 }
            $loaded = TextServicesIn $openAcross
            Report "change over: the open app has the new version" ($loaded -contains $current) "before: $($before -join ', '); now: $($loaded -join ', '); $typed"
            Start-Sleep -Seconds 1
            # Exactly one of the two at work: twice corrected would show.
            $typed = TypeIntoPage $openAcross "es ist vieleicht gut "
            Report "change over: the new version corrects, once" ($typed -cmatch "alt es ist vielleicht gut ?$") $typed
            $typed = TypeIntoPage $openAcross "und vieleicht "
            [System.Windows.Forms.SendKeys]::SendWait("{BACKSPACE}")
            Start-Sleep -Milliseconds 1200
            $undone = (Get-Process -Id $openAcross.Id).MainWindowTitle
            Report "change over: Backspace takes it back" ($typed -cmatch "und vielleicht ?$" -and $undone -cmatch "und vieleicht") "$typed -> $undone"
            Report "change over: the app is still the same process" (-not (Get-Process -Id $openAcross.Id).HasExited -and @(Get-ChildItem $dumps -Filter "*.dmp").Count -eq 0)
        }
        $autostart = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
        Report "silent update: autostart left as it was" ($autostart -eq $autostartBefore) "$autostart"
        Start-Sleep -Seconds 12
        Stop-Job $watcher; Remove-Job $watcher -Force
        $seen = if (Test-Path $notices) { @(Get-Content $notices) -join "; " } else { "" }
        Report "silent update: no notification" (-not $seen) $seen
        $noticeVersion = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeVersion
        Report "silent update: no restart notice" ($noticeVersion -ne $newVersion) "$noticeVersion"

        # A signed-in user without administrator rights may start the task
        # (it finds nothing newer now and exits), but not change it.
        $password = ConvertTo-SecureString ("Pi-" + [guid]::NewGuid().ToString("N") + "!a") -AsPlainText -Force
        New-LocalUser -Name "pitest" -Password $password -AccountNeverExpires | Out-Null
        Add-LocalGroupMember -Group (Get-LocalGroup -SID "S-1-5-32-545").Name -Member "pitest"
        Start-Service seclogon -ErrorAction SilentlyContinue
        $credential = New-Object Management.Automation.PSCredential("pitest", $password)
        $asUser = {
            param($arguments)
            $out = Join-Path $env:TEMP ("pitest-" + [guid]::NewGuid().ToString("N") + ".txt")
            $p = Start-Process schtasks.exe -ArgumentList $arguments -Credential $credential -WorkingDirectory $env:WINDIR -Wait -PassThru `
                -RedirectStandardOutput $out -RedirectStandardError "$out.err" -WindowStyle Hidden
            "$($p.ExitCode) $((Get-Content $out, "$out.err" -ErrorAction SilentlyContinue) -join ' ')"
        }
        $ran = & $asUser '/run /tn "TapCorrect Update"'
        Report "update task: a standard user may start it" ($ran -like "0 *") $ran
        $changed = & $asUser '/change /tn "TapCorrect Update" /disable'
        $task = Get-ScheduledTask -TaskName "TapCorrect Update" -ErrorAction SilentlyContinue
        Report "update task: a standard user can't change it" ($changed -notlike "0 *" -and $task.State -ne "Disabled") "$changed; $($task.State)"
        # The week before the hint about a star counts from the install, not
        # from the update, minutes later. The two times are taken one after
        # the other at the first start: seconds apart at most.
        for ($i = 0; $i -lt 40; $i++) {
            $values = Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue
            if ($values.StarHintSince) { break }
            Start-Sleep -Milliseconds 500
        }
        $off = [int64]$values.StarHintSince - [Math]::Floor([decimal][int64]$values.InstalledAt / 10000000 - 11644473600)
        $ago = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds() - [int64]$values.StarHintSince
        # The time from the registration to the tray's start is the rest of the
        # installation, longer on a busy PC: with the value from before the
        # update at hand, that is what counts.
        $same = if ($starBefore) { $values.StarHintSince -eq $starBefore } else { [Math]::Abs($off) -le 10 }
        Report "star hint: an update doesn't start the week again" ([int64]$values.InstalledAt -gt 0 -and $same -and $ago -gt 30) "off by $off s, started $ago s ago"
        Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
        Start-Sleep -Seconds 2
    }

    # A silent install starts the tray (PredictiveInput.iss, "Check:
    # WizardSilent"); the local copy needs starting. Not a second time: that
    # opens the running tray's settings window.
    if (-not (Get-Process PredictiveInputTray -ErrorAction SilentlyContinue)) {
        Start-Process -FilePath (Join-Path $install "PredictiveInputTray.exe")
        Start-Sleep -Seconds 3
    }

    # About half a minute after logon Windows runs a regional settings
    # update in a console window (rgnupdt.exe) that takes the focus, and the
    # test window can lose it to that. Wait until it has come and gone, or
    # until 90 s after startup.
    $bootTime = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime
    $seen = $false
    while (((Get-Date) - $bootTime).TotalSeconds -lt 90) {
        if (Get-Process rgnupdt -ErrorAction SilentlyContinue) { $seen = $true }
        elseif ($seen) { break }
        Start-Sleep -Milliseconds 500
    }
    Write-Host "rgnupdt seen: $seen, waited until $([int]((Get-Date) - $bootTime).TotalSeconds) s after startup"

    # The diagnostics build's file, made here so the suites leave it for
    # the copy below (e2e_typing.ps1 removes a file it had to create).
    $diagnosticsFile = Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log"
    if ($Build -like "*diagnostics*") {
        New-Item -ItemType Directory -Force -Path (Split-Path $diagnosticsFile) | Out-Null
        if (-not (Test-Path $diagnosticsFile)) { New-Item -ItemType File -Path $diagnosticsFile | Out-Null }
    }

    # MarkText (e2e_typing.ps1 -App marktext): the repo's build\marktext
    # (copied there from the host's own installation, never downloaded) goes
    # to a local folder first - an Electron app is slow to start from a
    # mapped folder.
    if (($Suites | Where-Object { $_ -like "marktext:*" }) -and -not (Test-Path "C:\marktext\marktext.exe")) {
        if (-not (Test-Path "C:\pi\build\marktext\marktext.exe")) { throw "build\marktext is missing - copy the MarkText folder there first." }
        Copy-Item "C:\pi\build\marktext" "C:\marktext" -Recurse -Force
        Write-Host "MarkText copied to C:\marktext"
    }
    # Firefox (e2e_typing.ps1 -App firefox) the same way: build\firefox is a
    # copy of the host's installation folder.
    if (($Suites | Where-Object { $_ -like "firefox:*" }) -and -not (Test-Path "C:\firefox\firefox.exe")) {
        if (-not (Test-Path "C:\pi\build\firefox\firefox.exe")) { throw "build\firefox is missing - copy the Firefox folder there first." }
        Copy-Item "C:\pi\build\firefox" "C:\firefox" -Recurse -Force
        # A fresh profile opens with a terms-of-use dialog that takes every
        # key; the enterprise policy accepts them for this throwaway copy.
        New-Item -ItemType Directory -Force "C:\firefox\distribution" | Out-Null
        Set-Content -Path "C:\firefox\distribution\policies.json" -Encoding ASCII -Value '{"policies":{"SkipTermsOfUse":true,"DisableAppUpdate":true,"DontCheckDefaultBrowser":true,"OverrideFirstRunPage":"","OverridePostUpdatePage":""}}'
        Write-Host "Firefox copied to C:\firefox"
    }

    foreach ($suite in $Suites) {
        $app, $language, $field = $suite.Split(":")
        $log = Join-Path $results ($suite.Replace(":", "_") + ".log")
        # "demo:en", "demo:de": the README's demo, recorded as frames
        # (record_demo.ps1), no checks; "demo:de:clip" the longer clip.
        if ($app -eq "demo") {
            Write-Host "=== $suite"
            $ErrorActionPreference = "Continue"
            $clipArgs = @()
            $outName = "demo-$language"
            if ($field -eq "clip") { $clipArgs = @("-Clip"); $outName += "-clip" }
            & powershell -NoProfile -ExecutionPolicy Bypass -File "C:\pi\scripts\record_demo.ps1" -Language $language `
                -Out (Join-Path $results $outName) @clipArgs *> $log
            $ErrorActionPreference = "Stop"
            Write-Host "    exit code $LASTEXITCODE"
            continue
        }
        # "look": the color picker, Windows' contrast mode, Remote Desktop
        # (look_checks.ps1).
        if ($app -eq "look") {
            Write-Host "=== $suite"
            $ErrorActionPreference = "Continue"
            & powershell -NoProfile -ExecutionPolicy Bypass -File "C:\pi\scripts\look_checks.ps1" -Results $results `
                -Tray (Join-Path $install "PredictiveInputTray.exe") *> $log
            $ErrorActionPreference = "Stop"
            Write-Host "    exit code $LASTEXITCODE"
            continue
        }
        # A suite stops when its window loses the focus (something else
        # popped up, sometimes right at the start): then
        # it's run once more, the first attempt's log kept next to it.
        for ($attempt = 1; $attempt -le 2; $attempt++) {
            Write-Host "=== $suite (attempt $attempt)"
            # Its errors go to the log; with "Stop", the first one would end
            # this whole script (and the suites after it).
            $ErrorActionPreference = "Continue"
            # The first word's popup, or the screen when there's none.
            $shot = Join-Path $results ($suite.Replace(":", "_") + ".png")
            & powershell -NoProfile -ExecutionPolicy Bypass -File "C:\pi\scripts\e2e_typing.ps1" -App $app -Language $language -Field $field `
                -TipDll $dll -WorkDir "C:\e2e" -PopupScreenshot $shot *> $log
            $ErrorActionPreference = "Stop"
            Write-Host "    exit code $LASTEXITCODE"
            if (-not (Select-String -Path $log -Pattern "^ABORTED:" -Quiet)) { break }
            if ($attempt -eq 1) { Move-Item -LiteralPath $log -Destination ($log -replace "\.log$", ".attempt1.log") -Force }
        }
        if (-not $Setup -and (Test-Path $shot)) {
            # Most of the bar is its background, part of it the highlight.
            Add-Type -AssemblyName System.Drawing
            $picture = New-Object System.Drawing.Bitmap($shot)
            $own = 0; $marked = 0
            for ($y = 0; $y -lt $picture.Height; $y++) {
                for ($x = 0; $x -lt $picture.Width; $x++) {
                    $pixel = $picture.GetPixel($x, $y).ToArgb() -band 0xFFFFFF
                    if ($pixel -eq 0x204060) { $own++ } elseif ($pixel -eq 0xFFD400) { $marked++ }
                }
            }
            $all = $picture.Width * $picture.Height
            $picture.Dispose()
            $ok = $own -gt $all / 4 -and $marked -gt $all / 20
            ("{0,-62} {1}   {2} and {3} of {4} pixels" -f "look: the bar in the user's own colors", $(if ($ok) { "PASS" } else { "FAIL" }), $own, $marked, $all) |
                Out-File $log -Append -Encoding Unicode
        }
    }

    # What crashed, if anything: Windows' own record of it (next to the dumps
    # LocalDumps wrote), and any dump Edge's crash reporter made after all.
    $crashes = @(Get-WinEvent -FilterHashtable @{ LogName = "Application"; ProviderName = "Application Error"; StartTime = $jobStart } -ErrorAction SilentlyContinue)
    if ($crashes.Count -gt 0) {
        $crashes | Select-Object -First 10 | Format-List TimeCreated, Message | Out-File (Join-Path $results "crashes.txt") -Width 200
        Write-Host "CRASHED: $($crashes.Count) application error(s) - see crashes.txt and dumps\"
    }
    foreach ($dir in "C:\e2e\chrome-profile\Crashpad\reports", "C:\e2e\chrome-profile\Crashpad\pending") {
        if (Test-Path $dir) { Get-ChildItem $dir -Filter *.dmp -ErrorAction SilentlyContinue | Copy-Item -Destination $dumps }
    }
    if (-not (Get-ChildItem $dumps -ErrorAction SilentlyContinue)) { Remove-Item $dumps -Force -ErrorAction SilentlyContinue }
    # The diagnostics file the suites wrote (diagnostics build), for a
    # failed "diagnostics:" case.
    $diagnosticsFile = Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log"
    if (Test-Path $diagnosticsFile) { Copy-Item $diagnosticsFile (Join-Path $results "diagnostics.log") -Force }

    if ($Setup) {
        # The first week is over: the menu starts with the lines about a
        # coffee and a star on GitHub.
        if (-not $UpdateFiles) {
            Set-ItemProperty "HKCU:\Software\PredictiveInput" -Name StarHintSince -Type QWord `
                -Value ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds() - 8 * 86400)
        }
        # A fresh tray for the menu picture below.
        $tray = Join-Path $install "PredictiveInputTray.exe"
        Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
        Start-Sleep -Seconds 1
        Start-Process -FilePath $tray
        for ($i = 0; $i -lt 40; $i++) {
            Start-Sleep -Milliseconds 250
            if (Get-Process PredictiveInputTray -ErrorAction SilentlyContinue) { break }
        }
        Start-Sleep -Seconds 2
        Get-Process ShellExperienceHost -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue

        # The tray menu, as a picture to look at:
        # the tray's own right-click message, then a screenshot of the menu.
        Add-Type -AssemblyName System.Drawing
        Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class TrayMenuShot {
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern uint GetMenuState(IntPtr menu, uint id, uint flags);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] static extern uint GetMenuItemID(IntPtr menu, int position);
    // The command at this place of the open menu.
    public static uint ItemAt(IntPtr menuWindow, int position) {
        return GetMenuItemID(SendMessageW(menuWindow, 0x01E1, IntPtr.Zero, IntPtr.Zero), position);
    }
    [DllImport("user32.dll")] static extern int GetMenuItemCount(IntPtr menu);
    public static int Count(IntPtr menuWindow) {
        return GetMenuItemCount(SendMessageW(menuWindow, 0x01E1, IntPtr.Zero, IntPtr.Zero));
    }
    // Whether the open menu (its window) has the command (MN_GETHMENU).
    public static bool HasItem(IntPtr menuWindow, uint id) {
        return GetMenuState(SendMessageW(menuWindow, 0x01E1, IntPtr.Zero, IntPtr.Zero), id, 0) != 0xFFFFFFFF;
    }
}
"@
        $trayWindow = [TrayMenuShot]::FindWindowW("PredictiveInputTrayWindow", $null)
        [TrayMenuShot]::PostMessageW($trayWindow, 0x8001, [IntPtr]::Zero, [IntPtr]0x0205) | Out-Null
        $menuWindow = [IntPtr]::Zero
        for ($i = 0; $i -lt 20 -and $menuWindow -eq [IntPtr]::Zero; $i++) {
            Start-Sleep -Milliseconds 250
            $menuWindow = [TrayMenuShot]::FindWindowW("#32768", $null)
        }
        Report "tray: the menu opens" ($menuWindow -ne [IntPtr]::Zero) "tray window $trayWindow"
        if ($menuWindow -ne [IntPtr]::Zero) {
            Start-Sleep -Milliseconds 400
            $r = New-Object TrayMenuShot+RECT
            [TrayMenuShot]::GetWindowRect($menuWindow, [ref]$r) | Out-Null
            $shot = New-Object System.Drawing.Bitmap ([Math]::Max(1, $r.Right - $r.Left)), ([Math]::Max(1, $r.Bottom - $r.Top))
            $g = [System.Drawing.Graphics]::FromImage($shot)
            # Only a picture: a screen that can't be read (the sandbox's
            # window not drawn) doesn't end the installer test.
            try {
                $g.CopyFromScreen($r.Left, $r.Top, 0, 0, $shot.Size)
                $shot.Save((Join-Path $results "tray-menu.png"))
            } catch { Write-Host "tray menu picture: $_" }
            $g.Dispose(); $shot.Dispose()
            # kMenuIdCoffee and kMenuIdStar.
            if (-not $UpdateFiles) {
                Report "coffee and star: first in the menu after a week" ([TrayMenuShot]::ItemAt($menuWindow, 0) -eq 1008 -and [TrayMenuShot]::ItemAt($menuWindow, 1) -eq 1019)
            }
            Add-Type -AssemblyName System.Windows.Forms
            [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
        }

        # The settings window, every page as a picture (General, Language,
        # Appearance, Excluded apps, Learned words, Updates).
        $settingsShots = Join-Path $results "settings"
        New-Item -ItemType Directory -Force -Path $settingsShots | Out-Null
        $shotRun = Start-Process -FilePath $tray -ArgumentList @("--settings-shots", "`"$settingsShots`"") -PassThru -Wait
        $pages = @(Get-ChildItem $settingsShots -Filter *.png -ErrorAction SilentlyContinue)
        Report "settings: every page drawn" ($shotRun.ExitCode -eq 0 -and $pages.Count -ge 6) "exit $($shotRun.ExitCode), $($pages.Count) pages"

        # The settings window itself, used like a person does: a second start
        # of the tray opens it. Searching the learned words, Esc (empties the
        # field first, then closes the window), and "Update now" with the
        # line that says when it last checked.
        Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class SettingsUi {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] static extern IntPtr GetDlgItem(IntPtr h, int id);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc f, IntPtr l);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, EntryPoint = "SendMessageW")] static extern IntPtr GetText(IntPtr h, uint msg, IntPtr w, StringBuilder s);
    public static IntPtr Window() { return FindWindowW("TapCorrectSettings", null); }
    static string TextOf(IntPtr h) { var s = new StringBuilder(512); GetText(h, 0x000D, (IntPtr)512, s); return s.ToString(); }
    public static string Text(int id) { return TextOf(GetDlgItem(Window(), id)); }
    public static int Rows(int id) { return (int)SendMessageW(GetDlgItem(Window(), id), 0x1004, IntPtr.Zero, IntPtr.Zero); }
    // Every visible text on the page, one per line.
    public static string Texts() {
        var all = new StringBuilder();
        EnumChildWindows(Window(), (h, l) => { if (IsWindowVisible(h)) all.Append(TextOf(h)).Append('\n'); return true; }, IntPtr.Zero);
        return all.ToString();
    }
    // Goes through the navigation until the page with this control shows.
    public static bool ShowPageWith(int id) {
        IntPtr nav = GetDlgItem(Window(), 100);
        int pages = (int)SendMessageW(nav, 0x018B, IntPtr.Zero, IntPtr.Zero);
        for (int i = 0; i < pages; i++) {
            SendMessageW(nav, 0x0186, (IntPtr)i, IntPtr.Zero);
            SendMessageW(Window(), 0x0111, (IntPtr)(100 | (1 << 16)), nav);
            if (IsWindowVisible(GetDlgItem(Window(), id))) return true;
        }
        return false;
    }
    // Clicks are messages to the window, never the pointer (e2e_sandbox.ps1).
    public static void Click(int id) {
        RECT r;
        IntPtr h = GetDlgItem(Window(), id);
        GetWindowRect(h, out r);
        IntPtr at = (IntPtr)(((r.Bottom - r.Top) / 2 << 16) | ((r.Right - r.Left) / 2));
        PostMessageW(h, 0x0201, (IntPtr)1, at);
        PostMessageW(h, 0x0202, IntPtr.Zero, at);
    }
}
"@
        Add-Type -AssemblyName System.Windows.Forms
        # Control IDs from settings_window.cpp (ControlId).
        $idWords = 110; $idUpdateNow = 114; $idWordsSearch = 129
        $learnedFile = Join-Path $env:LOCALAPPDATA "PredictiveInput\learned_words.txt"
        [byte[]]$learnedBefore = @(if (Test-Path $learnedFile) { [IO.File]::ReadAllBytes($learnedFile) })
        $testWords = foreach ($word in "zqkoeln", "zqkoffer", "zqtisch") { 1..5 | ForEach-Object { $word } }
        [IO.File]::WriteAllText($learnedFile, (($testWords -join "`n") + "`n"))
        Start-Sleep -Seconds 1
        Start-Process -FilePath $tray
        for ($i = 0; $i -lt 40 -and [SettingsUi]::Window() -eq [IntPtr]::Zero; $i++) { Start-Sleep -Milliseconds 250 }
        Report "settings: a second start opens the window" ([SettingsUi]::Window() -ne [IntPtr]::Zero)
        if ([SettingsUi]::Window() -ne [IntPtr]::Zero) {
            if (-not $UpdateFiles) {
                # The two buttons under the pages, on every one of them. The
                # star's opens the project's page, and its line leaves the
                # menu; the coffee's stays. kIdStar 131, kIdCoffee 132.
                $buttons = "(Kaffee spendieren|Buy me a coffee)\n(Stern auf GitHub|Star on GitHub)\n"
                $everywhere = [SettingsUi]::Texts() -match $buttons -and [SettingsUi]::ShowPageWith($idUpdateNow) -and [SettingsUi]::Texts() -match $buttons
                Report "coffee and star: buttons on every page" $everywhere
                [SettingsUi]::Click(131)
                Start-Sleep -Milliseconds 1500
                $answered = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).StarHintAnswered
                Report "star: the click is noted, the button stays" ($answered -eq 1 -and [SettingsUi]::Texts() -match $buttons) "answered: $answered"
                [TrayMenuShot]::PostMessageW($trayWindow, 0x8001, [IntPtr]::Zero, [IntPtr]0x0205) | Out-Null
                $menuWindow = [IntPtr]::Zero
                for ($i = 0; $i -lt 20 -and $menuWindow -eq [IntPtr]::Zero; $i++) {
                    Start-Sleep -Milliseconds 250
                    $menuWindow = [TrayMenuShot]::FindWindowW("#32768", $null)
                }
                Report "menu: Exit after the guide, no version line" ([TrayMenuShot]::ItemAt($menuWindow, [TrayMenuShot]::Count($menuWindow) - 1) -eq 1004 -and
                    [TrayMenuShot]::ItemAt($menuWindow, [TrayMenuShot]::Count($menuWindow) - 3) -eq 1015)
                Report "star: not in the menu any more, the coffee is" ($menuWindow -ne [IntPtr]::Zero -and
                    [TrayMenuShot]::ItemAt($menuWindow, 0) -eq 1008 -and -not [TrayMenuShot]::HasItem($menuWindow, 1019))
                [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
                Start-Sleep -Milliseconds 300
                # The menu took the focus: a second start brings the window back.
                Start-Process -FilePath $tray
                Start-Sleep -Seconds 1
            }
            $found = [SettingsUi]::ShowPageWith($idWordsSearch)
            Start-Sleep -Milliseconds 500
            $rows = [SettingsUi]::Rows($idWords)
            Report "settings: the learned words are listed" ($found -and $rows -eq 3) "$rows rows"
            [SettingsUi]::Click($idWordsSearch)
            Start-Sleep -Milliseconds 500
            foreach ($key in "z", "q", "k", "o") { [System.Windows.Forms.SendKeys]::SendWait($key); Start-Sleep -Milliseconds 120 }
            Start-Sleep -Milliseconds 500
            $rows = [SettingsUi]::Rows($idWords)
            Report "settings: typing in the search filters the list" ([SettingsUi]::Text($idWordsSearch) -eq "zqko" -and $rows -eq 2) "'$([SettingsUi]::Text($idWordsSearch))', $rows rows"
            [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
            Start-Sleep -Milliseconds 500
            $rows = [SettingsUi]::Rows($idWords)
            Report "settings: Esc empties the search first" ([SettingsUi]::Window() -ne [IntPtr]::Zero -and [SettingsUi]::Text($idWordsSearch) -eq "" -and $rows -eq 3) "'$([SettingsUi]::Text($idWordsSearch))', $rows rows"

            # The check reaches the stand-in for tapcorrect.com with
            # -UpdateFiles; otherwise this Windows is offline or has the
            # real site, and the line may only move when it was read.
            $lastCheck = { @([SettingsUi]::Texts() -split "`n" | Where-Object { $_ -match "^(Zuletzt gepr|Last checked)" }) -join "" }
            $readBefore = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).LastUpdateCheck
            [SettingsUi]::ShowPageWith($idUpdateNow) | Out-Null
            Start-Sleep -Milliseconds 300
            $lineBefore = & $lastCheck
            [SettingsUi]::Click($idUpdateNow)
            $answer = ""
            for ($i = 0; $i -lt 120 -and -not $answer; $i++) {
                Start-Sleep -Milliseconds 250
                $answer = @([SettingsUi]::Texts() -split "`n" | Where-Object { $_ -match "^(Up to date|Ist aktuell|Couldn't|Suche hat nicht)" }) -join ""
            }
            $line = & $lastCheck
            $readNow = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).LastUpdateCheck
            $moved = "$readBefore" -ne "$readNow"
            $detail = "'$lineBefore' -> '$line', '$answer', time written: $moved"
            if ($UpdateFiles) {
                Report "settings: Update now checks, and says when" ($answer -match "^(Up to date|Ist aktuell)" -and $moved -and $line -match "(heute|today), ") $detail
            }
            else {
                $worked = $answer -match "^(Up to date|Ist aktuell)"
                Report "settings: a check that failed isn't the last one" ($answer -and $worked -eq $moved -and ($worked -or $line -eq $lineBefore)) $detail
            }

            # The empty field: Esc closes the window.
            [SettingsUi]::ShowPageWith($idWordsSearch) | Out-Null
            [SettingsUi]::Click($idWordsSearch)
            Start-Sleep -Milliseconds 300
            [System.Windows.Forms.SendKeys]::SendWait("{ESC}")
            Start-Sleep -Milliseconds 700
            Report "settings: Esc with an empty search closes" ([SettingsUi]::Window() -eq [IntPtr]::Zero)
        }
        [IO.File]::WriteAllBytes($learnedFile, $learnedBefore)

        # The same installer again with the shortcuts task checked: it turns
        # them on (the setting the tray starts from).
        $process = Start-Process -FilePath $Setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
            "/TASKS=`"autostart,shortcuts`"", "/LOG=`"$results\setup-shortcuts.log`"" -PassThru
        $process.WaitForExit()
        $expand = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).ExpandShortcuts
        Report "install: the shortcuts task turns them on" ($process.ExitCode -eq 0 -and $expand -eq 1) "exit $($process.ExitCode), $expand"

        # "For all users" (/STARTFOR=all): one entry for the whole PC instead
        # of this user's. A later silent install and an update by the system
        # account keep the choice, /STARTFOR=me goes back. Not with
        # -UpdateFiles: the installer tested there is the older one.
        if (-not $UpdateFiles) {
            $runKeyForAll = "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run"
            $forAll = "`"$install\PredictiveInputTray.exe`" --autostart"
            $installAgain = {
                param([string[]]$more = @())
                # Without extra arguments $more must add nothing: a $null
                # element makes Start-Process refuse the whole list.
                $setupArgs = @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART") + @($more | Where-Object { $_ })
                $p = Start-Process -FilePath $Setup -ArgumentList $setupArgs -PassThru
                $p.WaitForExit()
                $mine = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
                $all = (Get-ItemProperty -Path $runKeyForAll -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
                [pscustomobject]@{ Exit = $p.ExitCode; Mine = $mine; All = $all; Text = "exit $($p.ExitCode), mine '$mine', all '$all'" }
            }
            $now = & $installAgain
            Report "for whom: only me unless chosen" ($now.Exit -eq 0 -and $now.Mine -and -not $now.All) $now.Text
            $now = & $installAgain "/STARTFOR=all"
            Report "for whom: for all users" ($now.Exit -eq 0 -and $now.All -eq $forAll -and -not $now.Mine) $now.Text
            $now = & $installAgain
            Report "for whom: a later silent install keeps it" ($now.Exit -eq 0 -and $now.All -eq $forAll -and -not $now.Mine) $now.Text
            $now = & $installAgain "/STARTFOR=me"
            Report "for whom: back to only me" ($now.Exit -eq 0 -and $now.Mine -and -not $now.All) $now.Text
            $now = & $installAgain "/STARTFOR=all"
            $now = & $installAgain "/SYSTEMUPDATE=1"
            Report "for whom: an update by the system account keeps it" ($now.Exit -eq 0 -and $now.All -eq $forAll -and -not $now.Mine) $now.Text

            # Windows' start at sign-in while a tray runs: no second one,
            # and not its settings window either.
            $settingsWindows = { @(Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowTitle }).Count }
            Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
            Start-Sleep -Seconds 1
            # An own entry next to the one for all is removed by the tray.
            Set-ItemProperty -Path $runKey -Name PredictiveInputTray -Value "`"$tray`""
            Start-Process -FilePath $tray -ArgumentList "--autostart"
            Start-Sleep -Seconds 3
            $mine = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
            Report "for whom: a double entry is removed" (-not $mine) "$mine"
            Start-Process -FilePath $tray -ArgumentList "--autostart"
            Start-Sleep -Seconds 3
            $running = @(Get-Process PredictiveInputTray -ErrorAction SilentlyContinue).Count
            $open = & $settingsWindows
            Report "for whom: the start at sign-in opens nothing" ($running -eq 1 -and $open -eq 0) "$running running, $open windows"
            Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
            Start-Sleep -Seconds 1

            # Another user without administrator rights: the tray runs for
            # them, and once they switched it off it doesn't, for them only.
            $password = ConvertTo-SecureString ("Pi-" + [guid]::NewGuid().ToString("N") + "!a") -AsPlainText -Force
            New-LocalUser -Name "pisecond" -Password $password -AccountNeverExpires | Out-Null
            Add-LocalGroupMember -Group (Get-LocalGroup -SID "S-1-5-32-545").Name -Member "pisecond"
            Start-Service seclogon -ErrorAction SilentlyContinue
            $credential = New-Object Management.Automation.PSCredential("pisecond", $password)
            $startAsSecond = {
                Start-Process -FilePath $tray -ArgumentList "--autostart" -Credential $credential -WorkingDirectory $env:WINDIR
                Start-Sleep -Seconds 5
                $found = Get-CimInstance Win32_Process -Filter "Name = 'PredictiveInputTray.exe'" | Select-Object -First 1
                if ($found) { (Invoke-CimMethod -InputObject $found -MethodName GetOwner).User } else { "" }
            }
            $owner = & $startAsSecond
            Report "for whom: starts for another user" ($owner -eq "pisecond") "$owner"
            Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
            Start-Process reg.exe -ArgumentList "add HKCU\Software\PredictiveInput /v AutoStartOff /t REG_DWORD /d 1 /f" -Credential $credential -WorkingDirectory $env:WINDIR -Wait -WindowStyle Hidden
            $owner = & $startAsSecond
            Report "for whom: not once they switched it off" (-not $owner) "$owner"
            Start-Process -FilePath $tray -ArgumentList "--autostart"
            Start-Sleep -Seconds 3
            $running = @(Get-Process PredictiveInputTray -ErrorAction SilentlyContinue).Count
            Report "for whom: still for the others" ($running -eq 1) "$running running"
        }

        # The uninstaller deletes the data folder with administrator rights:
        # a link in it must be removed, never followed.
        $canary = "C:\pi-canary"
        New-Item -ItemType Directory -Force -Path $canary | Out-Null
        Set-Content -Path (Join-Path $canary "keep.txt") -Value "keep"
        $dataFolder = Join-Path $env:LOCALAPPDATA "PredictiveInput"
        New-Item -ItemType Directory -Force -Path $dataFolder | Out-Null
        cmd /c mklink /J "$dataFolder\link" "$canary" | Out-Null

        $uninstaller = Join-Path $install "unins000.exe"
        $process = Start-Process -FilePath $uninstaller -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait -PassThru
        Report "uninstall: exit code" ($process.ExitCode -eq 0) "$($process.ExitCode)"
        # The uninstaller hands off to a copy of itself and returns at once.
        for ($i = 0; $i -lt 60 -and (Test-Path $uninstaller); $i++) { Start-Sleep -Milliseconds 500 }
        Report "uninstall: text service unregistered" (-not (Test-Path $clsidKey))
        Report "uninstall: update task removed" (-not (Get-ScheduledTask -TaskName "TapCorrect Update" -ErrorAction SilentlyContinue))
        Report "uninstall: tray stopped" (-not (Get-Process PredictiveInputTray -ErrorAction SilentlyContinue))
        Report "uninstall: not started with Windows" (-not (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue))
        Report "uninstall: not started for all users" (-not (Get-ItemProperty -Path "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" -Name PredictiveInputTray -ErrorAction SilentlyContinue))
        Report "uninstall: settings removed" (-not (Test-Path "HKCU:\Software\PredictiveInput"))
        Report "uninstall: learned words removed" (-not (Test-Path "$env:LOCALAPPDATA\PredictiveInput"))
        Report "uninstall: a link in the data folder isn't followed" (Test-Path (Join-Path $canary "keep.txt"))
        # Files still loaded by running apps go at the next restart.
        $left = @(Get-ChildItem $install -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
        $pending = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager" -Name PendingFileRenameOperations -ErrorAction SilentlyContinue).PendingFileRenameOperations -join " "
        $unscheduled = @($left | Where-Object { $pending -notlike "*$_*" })
        Report "uninstall: files removed or removed at restart" ($unscheduled.Count -eq 0) "left: $($left -join ', ')"

        # The wizard shown (the run above was silent): "Who is it for?", then
        # the setup window of the tray it starts: ticked like this PC (display
        # language, keyboard layouts, else English); Spanish clicked, a design
        # picked, the guide left out.
        # Not with -UpdateFiles: the installer tested there is the older one.
        if (-not $PreviousSetup -and -not $UpdateFiles) {
            Add-Type -AssemblyName System.Drawing
            Add-Type -AssemblyName System.Windows.Forms
            Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class SetupPageShot {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, string title);
    [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr parent, EnumProc proc, IntPtr l);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, System.Text.StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool PostMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    // A click as messages to the window, never the pointer (e2e_sandbox.ps1).
    public static void Click(IntPtr h, int x, int y) {
        IntPtr at = (IntPtr)((y << 16) | (x & 0xFFFF));
        PostMessageW(h, 0x0201, (IntPtr)1, at);
        PostMessageW(h, 0x0202, IntPtr.Zero, at);
    }
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    public static IntPtr FindChild(IntPtr parent, string cls) {
        IntPtr found = IntPtr.Zero;
        EnumChildWindows(parent, (h, l) => {
            var s = new System.Text.StringBuilder(64);
            GetClassNameW(h, s, 64);
            if (s.ToString() == cls && IsWindowVisible(h)) { found = h; return false; }
            return true;
        }, IntPtr.Zero);
        return found;
    }
    public static IntPtr[] FindChildren(IntPtr parent, string cls) {
        var all = new System.Collections.Generic.List<IntPtr>();
        EnumChildWindows(parent, (h, l) => {
            var s = new System.Text.StringBuilder(64);
            GetClassNameW(h, s, 64);
            if (s.ToString() == cls && IsWindowVisible(h)) all.Add(h);
            return true;
        }, IntPtr.Zero);
        all.Sort((a, b) => { RECT x, y; GetWindowRect(a, out x); GetWindowRect(b, out y); return x.Left.CompareTo(y.Left); });
        return all.ToArray();
    }
    public static string ChildClasses(IntPtr parent) {
        var all = new System.Collections.Generic.List<string>();
        EnumChildWindows(parent, (h, l) => {
            var s = new System.Text.StringBuilder(64);
            GetClassNameW(h, s, 64);
            if (IsWindowVisible(h) && !all.Contains(s.ToString())) all.Add(s.ToString());
            return true;
        }, IntPtr.Zero);
        return string.Join(",", all.ToArray());
    }
    public static void Shot(IntPtr h, string file) {
        RECT r; GetWindowRect(h, out r);
        using (var b = new System.Drawing.Bitmap(Math.Max(1, r.Right - r.Left), Math.Max(1, r.Bottom - r.Top)))
        using (var g = System.Drawing.Graphics.FromImage(b)) {
            g.CopyFromScreen(r.Left, r.Top, 0, 0, b.Size);
            b.Save(file);
        }
    }
}
"@ -ReferencedAssemblies System.Drawing
            # What the window should tick (the app's table; no other languages here).
            $table = @(@{ Bit = 1; Id = 0x09 }, @{ Bit = 2; Id = 0x07 }, @{ Bit = 4; Id = 0x0A })
            $display = [Globalization.CultureInfo]::CurrentUICulture.LCID -band 0x3FF
            $keyboards = @((Get-ItemProperty "HKCU:\Keyboard Layout\Preload" -ErrorAction SilentlyContinue).PSObject.Properties |
                Where-Object { $_.Name -match '^\d+$' } | ForEach-Object { [Convert]::ToInt32($_.Value, 16) -band 0x3FF })
            $expected = 0
            foreach ($l in $table) { if ($l.Id -eq $display -or $keyboards -contains $l.Id) { $expected = $expected -bor $l.Bit } }
            if ($expected -eq 0) { $expected = 1 }

            # Windows the checks before left open (the star's page): a browser
            # later on is then the guide's.
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            $setupRun = Start-Process -FilePath $Setup -ArgumentList "/LANG=de", "/NORESTART", "/LOG=`"$results\setup-page.log`"" -PassThru
            $wizard = [IntPtr]::Zero
            $list = [IntPtr]::Zero
            for ($i = 0; $i -lt 60 -and $list -eq [IntPtr]::Zero; $i++) {
                Start-Sleep -Milliseconds 500
                # The wizard runs in Setup's second process (*.tmp).
                $wizardProcess = Get-Process | Where-Object { $_.ProcessName -like "TapCorrect-Setup-*" -and $_.MainWindowTitle } | Select-Object -First 1
                $wizard = if ($wizardProcess) { $wizardProcess.MainWindowHandle } else { [IntPtr]::Zero }
                if ($wizard -ne [IntPtr]::Zero) { $list = [SetupPageShot]::FindChild($wizard, "TNewCheckListBox") }
            }
            # The "Who is it for?" page comes first: its second row, "For all
            # users of this PC", clicked, then Next.
            Report "for whom page: shown on a first install" ($list -ne [IntPtr]::Zero) "wizard $wizard"
            if ($list -ne [IntPtr]::Zero) {
                Start-Sleep -Milliseconds 800
                try { [SetupPageShot]::Shot($wizard, (Join-Path $results "installer-for-whom.png")) } catch { Write-Host "page picture: $_" }
                $rowHeight = [int][SetupPageShot]::SendMessageW($list, 0x01A1, [IntPtr]::Zero, [IntPtr]::Zero)
                $r = New-Object SetupPageShot+RECT
                [SetupPageShot]::GetWindowRect($list, [ref]$r) | Out-Null
                [SetupPageShot]::SetForegroundWindow($wizard) | Out-Null
                Start-Sleep -Milliseconds 200
                [SetupPageShot]::Click($list, 60, 2 + $rowHeight + [int]($rowHeight / 2))
                Start-Sleep -Milliseconds 500
                try { [SetupPageShot]::Shot($wizard, (Join-Path $results "installer-for-whom-clicked.png")) } catch { }
                # Next (this page), Next (tasks), Install (ready page).
                foreach ($step in 1..3) {
                    [SetupPageShot]::SetForegroundWindow($wizard) | Out-Null
                    [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
                    Start-Sleep -Seconds 2
                }
                # The finished page once the files are in (the log says so; Enter
                # any earlier is the "Cancel" button); Finish.
                $installed = $false
                for ($i = 0; $i -lt 180 -and -not $installed; $i++) {
                    Start-Sleep -Milliseconds 500
                    $installed = [bool](Select-String -Path "$results\setup-page.log" -Pattern "Installation process succeeded" -Quiet -ErrorAction SilentlyContinue)
                }
                Report "installed through the wizard" $installed
                Start-Sleep -Seconds 3
                [SetupPageShot]::SetForegroundWindow($wizard) | Out-Null
                [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
                $setupRun.WaitForExit(30000) | Out-Null
                Report "setup window: opens after the installation" (WaitForSetup $true)
                Start-Sleep -Seconds 1
                Report "setup window: in front" ([SetupUi]::InFront())
                ScreenShot "setup-1.png"
                $written = SetupSetting "Languages"
                Report "setup window: ticked like this PC" ($written -eq $expected) "expected $expected, got $written (display $display, keyboards $($keyboards -join ','))"
                $mine = (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
                $all = (Get-ItemProperty -Path "HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run" -Name PredictiveInputTray -ErrorAction SilentlyContinue).PredictiveInputTray
                Report "for whom page: the choice is the entry" ($all -like "*--autostart" -and -not $mine) "mine '$mine', all '$all'"
                # Spanish, then "Next" (140), the third design (202) and "Done"
                # without the guide (141).
                $spanish = [SetupUi]::Language("Spanish", "Spanisch")
                [SetupUi]::Click($spanish)
                Start-Sleep -Milliseconds 500
                $expected = $expected -bxor 4
                Report "setup window: a click ticks a language" ($spanish -gt 0 -and (SetupSetting "Languages") -eq $expected) "control $spanish, $(SetupSetting "Languages")"
                [SetupUi]::Click(140)
                Start-Sleep -Milliseconds 700
                Report "setup window: Next shows the look" ([SetupUi]::Shows(202) -and -not [SetupUi]::Shows($spanish))
                [SetupUi]::Click(202)
                Start-Sleep -Milliseconds 500
                ScreenShot "setup-2.png"
                Report "setup window: a click picks a design" ((SetupSetting "BarDesign") -eq 2) "$(SetupSetting "BarDesign")"
                [SetupUi]::Click(141)
                Start-Sleep -Milliseconds 300
                [SetupUi]::Click(140)
                Report "setup window: Done closes it" (WaitForSetup $false)
                Report "setup window: no browser without the guide" (-not (Get-Process msedge -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 }))
                # Once only: the next start of the tray has no setup window.
                Get-Process PredictiveInputTray -ErrorAction SilentlyContinue | Stop-Process -Force
                Start-Sleep -Seconds 1
                Start-Process -FilePath (Join-Path $install "PredictiveInputTray.exe")
                Start-Sleep -Seconds 4
                Report "setup window: not at the next start" ([SetupUi]::Window() -eq [IntPtr]::Zero -and (Get-Process PredictiveInputTray -ErrorAction SilentlyContinue))
                # Asked for again in the settings (kIdSetupAgain 142): what was
                # chosen is still there.
                [SetupUi]::OpenAgain()
                Report "setup window: opens again from the settings" (WaitForSetup $true)
                Start-Sleep -Milliseconds 700
                ScreenShot "setup-again.png"
                [SetupUi]::Click(139)
                Report "setup window: Skip keeps what was chosen" ((WaitForSetup $false) -and (SetupSetting "Languages") -eq $expected -and (SetupSetting "BarDesign") -eq 2)
                # The tray selects one of the ticked languages.
                $selected = $null
                for ($i = 0; $i -lt 20 -and $null -eq $selected; $i++) {
                    Start-Sleep -Milliseconds 500
                    $selected = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).Language
                }
                Report "setup window: the selected language is a ticked one" ($null -ne $selected -and ($expected -band (1 -shl $selected)) -ne 0) "selected $selected"
            }
            if (-not $setupRun.HasExited) { Stop-Process -Id $setupRun.Id -Force -ErrorAction SilentlyContinue }
            Get-Process msedge -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
            if (Test-Path (Join-Path $install "unins000.exe")) {
                Start-Process -FilePath (Join-Path $install "unins000.exe") -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART" -Wait | Out-Null
                Start-Sleep -Seconds 3
            }
        }
    }
}
catch {
    Write-Host "FAILED: $($_.Exception.Message)"
    if ($Setup) { Report "installer test" $false $_.Exception.Message }
}
finally {
    Stop-Transcript | Out-Null
    Set-Content -Path (Join-Path $results "done") -Value "done"
    # Closes the sandbox window - and throws it away (not the kept one).
    if (-not $NoShutdown) { shutdown /s /t 5 }
}
