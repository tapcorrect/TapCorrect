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
    running ("installer" in the summary).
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
    [switch]$NoShutdown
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
Add-Type -Namespace PI -Name Win32Focus -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);'

# An Edge window (Chromium), started and focused until
# its browser process has the text service loaded; that process, or $null
# after 20 s. Each call gets a fresh profile, so it's a new process. With
# -WindowOnly, done as soon as its window is there (before an install).
function StartWithTextService([switch]$WindowOnly) {
    $edge = Join-Path ${env:ProgramFiles(x86)} "Microsoft\Edge\Application\msedge.exe"
    $profileDir = Join-Path $env:TEMP ("stale-edge-" + [guid]::NewGuid().ToString("N"))
    $before = @(Get-Process msedge -ErrorAction SilentlyContinue | ForEach-Object { $_.Id })
    Start-Process -FilePath $edge -ArgumentList "--user-data-dir=`"$profileDir`"", "--no-first-run", "--no-default-browser-check",
        "--disable-features=msEdgeWelcomePage,msEdgeFRE", "--new-window", "about:blank"
    for ($i = 0; $i -lt 40; $i++) {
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
    if ($Setup) {
        # A new install goes to Program Files\TapCorrect; an update stays in
        # the folder the old version was installed to if that's directly
        # under Program Files, and moves to Program Files\TapCorrect from
        # anywhere else.
        $install = Join-Path $env:ProgramFiles $(if ($PreviousSetup -and -not $PreviousDir) { "PredictiveInput" } else { "TapCorrect" })
        if ($PreviousSetup) {
            $previousArgs = @("/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$results\setup-previous.log`"")
            if ($PreviousDir) { $previousArgs += "/DIR=`"$PreviousDir`"" }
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
        if ($PreviousDir) {
            # Left as it was: its files are no longer registered or started.
            Report "upgrade: the custom folder is left alone" (Test-Path (Join-Path $PreviousDir "PredictiveInputTray.exe"))
        }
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
            # Windows loads a newly installed text service into an app that
            # is already open once it has the focus again (Edge here): then
            # it's current and needs no restart. Only an app that really runs
            # without it is "notyet" and named in the notice - never one that
            # has it.
            $edgeState = @(StaleApps $tray | Where-Object { $_ -like "*msedge.exe*" }) -join "; "
            Report "install: the app open before it has it or is named" ($edgeState -match "^(current|notyet)") $edgeState
            # The notice is decided about 10 s after the tray's first start.
            $version = [regex]::Match((Split-Path -Leaf $Setup), '[0-9]+(\.[0-9]+)+').Value
            $noticeVersion = ""
            for ($i = 0; $i -lt 40 -and $noticeVersion -ne $version; $i++) {
                Start-Sleep -Milliseconds 500
                $noticeVersion = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeVersion
            }
            $noticeApps = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeApps
            $noticeRight = if ($edgeState -like "notyet*") { $noticeApps -like "*Edge*" } else { $noticeApps -notlike "*Edge*" }
            Report "install: the notice names exactly the apps without it" ($noticeVersion -eq $version -and $noticeRight) "$noticeVersion`: '$noticeApps' (Edge: $edgeState)"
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
            # The notice, once, about 10 s after the new tray's first start.
            $version = [regex]::Match((Split-Path -Leaf $Setup), '[0-9]+(\.[0-9]+)+').Value
            $noticeVersion = ""
            for ($i = 0; $i -lt 40 -and $noticeVersion -ne $version; $i++) {
                Start-Sleep -Milliseconds 500
                $noticeVersion = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeVersion
            }
            $noticeApps = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).RestartNoticeApps
            Report "upgrade: restart notice names it" ($noticeVersion -eq $version -and $noticeApps -like "*Edge*") "$noticeVersion`: $noticeApps"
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
        Copy-Item "$Build\bin\PredictiveInputTIP.dll", "$Build\bin\PredictiveInputTray.exe" $install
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
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
        $trayWindow = [TrayMenuShot]::FindWindowW("PredictiveInputTrayWindow", $null)
        [TrayMenuShot]::SetCursorPos(300, 120) | Out-Null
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

        # The same installer again with the shortcuts task checked: it turns
        # them on (the setting the tray starts from).
        $process = Start-Process -FilePath $Setup -ArgumentList "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART",
            "/TASKS=`"autostart,shortcuts`"", "/LOG=`"$results\setup-shortcuts.log`"" -PassThru
        $process.WaitForExit()
        $expand = (Get-ItemProperty "HKCU:\Software\PredictiveInput" -ErrorAction SilentlyContinue).ExpandShortcuts
        Report "install: the shortcuts task turns them on" ($process.ExitCode -eq 0 -and $expand -eq 1) "exit $($process.ExitCode), $expand"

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
        Report "uninstall: tray stopped" (-not (Get-Process PredictiveInputTray -ErrorAction SilentlyContinue))
        Report "uninstall: not started with Windows" (-not (Get-ItemProperty -Path $runKey -Name PredictiveInputTray -ErrorAction SilentlyContinue))
        Report "uninstall: settings removed" (-not (Test-Path "HKCU:\Software\PredictiveInput"))
        Report "uninstall: learned words removed" (-not (Test-Path "$env:LOCALAPPDATA\PredictiveInput"))
        Report "uninstall: a link in the data folder isn't followed" (Test-Path (Join-Path $canary "keep.txt"))
        # Files still loaded by running apps go at the next restart.
        $left = @(Get-ChildItem $install -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
        $pending = (Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager" -Name PendingFileRenameOperations -ErrorAction SilentlyContinue).PendingFileRenameOperations -join " "
        $unscheduled = @($left | Where-Object { $pending -notlike "*$_*" })
        Report "uninstall: files removed or removed at restart" ($unscheduled.Count -eq 0) "left: $($left -join ', ')"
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
