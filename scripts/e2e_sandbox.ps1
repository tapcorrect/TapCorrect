<#
.SYNOPSIS
    Runs the typing tests (e2e_typing.ps1) inside Windows Sandbox, so the
    keyboard and mouse stay free: the tests type into a throwaway Windows
    in its own window, not into this desktop.

.DESCRIPTION
    Builds the Release package (package.ps1 - static runtime, so it runs in
    the bare sandbox), maps the repo read-only and a results folder
    read-write into a new sandbox, and has it run sandbox_inside.ps1:
    install, register, start the tray, run each suite. Waits for it to
    finish (the sandbox closes itself) and prints a summary; the full logs
    are in build\sandbox\<time>\.

    Needs the Windows feature "Windows-Sandbox" (Windows Pro; it has
    to be turned on once). Only one sandbox can run at a time. The sandbox
    window appears while it runs but is kept inactive: Windows Sandbox
    moves this PC's mouse pointer wherever the guest moves its own while
    its window is the active one, so the tests never move the pointer or
    click inside the guest: keys, and clicks as messages to a window.
    So while it starts, no program may bring a window to the front (the
    user's own clicks and Alt+Tab still work), and its window is marked so
    that Windows never activates it by itself or on a click; put in front
    by a program anyway, it is sent behind again within about 15 ms
    (sandbox_focus.ps1). To watch a run, look at the window. A kept
    sandbox's window keeps the mark between runs.

    The sandbox has Edge, not Chrome, and Windows 11's own Notepad (a Store
    app) isn't available there - so the default suites use Edge. The
    "prosemirror", "slate", "lexical" and "quill" fields load their editors from jsDelivr and esm.sh, so networking is on
    only when a suite needs it. "atlaskit" (Atlassian's comment editor) is a
    local bundle: build it once with tools\e2e\atlaskit\build.ps1.

    -Installer tests the real installer instead (installer.ps1): installed
    silently, the suites run against the installed copy, then uninstalled
    and checked for leftovers.

    -SilentUpdate (with -Installer) tests the update path itself: two
    installers of this build, the older installed first; then the newer one
    is served from a stand-in for tapcorrect.com inside the sandbox
    (sandbox_update_server.ps1) with a manifest signed here with the release
    key (-SigningKey), and the installed tray has to update itself through
    the update task - no prompt, no notification, the tray back on the new
    version. Nothing is published.

    -Keep leaves the sandbox running after the suites and gives the next
    -Keep run to it: no start, no waiting for Windows' first-minute
    console window - about two minutes less per run. Each run there
    registers a fresh copy of the build in a folder of its own (running
    apps keep the DLL they loaded; each suite starts a new Edge).
    -StopKept closes it. Not for -Installer (that needs a clean Windows
    every time) or -DebugBuild; a kept sandbox has networking on.

.EXAMPLE
    .\scripts\e2e_sandbox.ps1
    .\scripts\e2e_sandbox.ps1 -Suites edge:de:prosemirror -SkipBuild
    .\scripts\e2e_sandbox.ps1 -Installer
    .\scripts\e2e_sandbox.ps1 -Installer -SilentUpdate -Suites edge:de:textarea
    .\scripts\e2e_sandbox.ps1 -Keep -SkipBuild -Suites edge:de:textarea
    .\scripts\e2e_sandbox.ps1 -StopKept
#>
param(
    [string[]]$Suites = @("edge:en:textarea", "edge:de:textarea", "edge:de:prosemirror", "edge:en:slate", "edge:de:slate", "edge:de:lexical", "edge:en:quill", "edge:de:password"),
    # Use build-release\ (or with -Installer, the newest dist\ installer) as
    # it is, after an earlier run.
    [switch]$SkipBuild,
    [switch]$Installer,
    # The Debug build in build\bin instead (build.ps1 -Config Debug -LogText:
    # the typed text in the log, which a normal Debug build leaves out), with
    # its OutputDebugString log captured by dbgmon.exe inside the sandbox:
    # build\sandbox\<time>\dbgmon.txt. Debug binaries need the debug C
    # runtime, copied from Visual Studio and the Windows SDK on this PC.
    [switch]$DebugBuild,
    # The diagnostics build (package.ps1 -Diagnostics; with -Installer, the
    # newest diagnostics installer): the suites then also check the
    # diagnostics file. The default is the regular build.
    [switch]$Diagnostics,
    # With -Installer: install the newest PredictiveInput-Setup-* of this
    # kind first, then the new installer over it - an update, as an
    # existing install gets it.
    [switch]$Upgrade,
    # With -Upgrade: the older version goes into C:\TapCorrect (a folder at
    # the drive root, which every signed-in user can change), not Program
    # Files; the update must move to Program Files\TapCorrect.
    [switch]$FromCustomFolder,
    # With -Installer: the installed copy updates itself silently to a
    # second, newer installer (see above). Builds both unless -SkipBuild;
    # with -SkipBuild the two newest installers of this kind in dist\.
    [switch]$SilentUpdate,
    # With -SilentUpdate -SkipBuild: the version to update from, instead of the
    # second newest installer.
    [string]$From = "",
    # The release signing key (the private half), for the test manifest.
    [string]$SigningKey = (Join-Path $env:USERPROFILE ".predictiveinput\update_signing_key.bin"),
    # Run in a sandbox that stays open for the next -Keep run (see above).
    [switch]$Keep,
    # Close the kept sandbox.
    [switch]$StopKept,
    [int]$TimeoutMinutes = 20
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
# Called with -File, "a,b" arrives as one suite; it's two.
$Suites = @($Suites | ForEach-Object { $_ -split "," } | Where-Object { $_ })
# Firefox belongs to the default suites where there is one to copy.
if (-not $PSBoundParameters.ContainsKey("Suites") -and (Test-Path (Join-Path (Split-Path -Parent $PSScriptRoot) "build\firefox\firefox.exe"))) {
    $Suites += "firefox:en:slate", "firefox:en:lexical", "firefox:en:input"
}

# The kept sandbox (-Keep): build\sandbox\kept is mapped read-write at
# C:\kept; it touches "alive" every two seconds and takes each run from a
# folder with a job.json in it.
$keptDir = Join-Path $repo "build\sandbox\kept"
$keptAlive = {
    $alive = Join-Path $keptDir "alive"
    (Test-Path $alive) -and ((Get-Date) - (Get-Item $alive).LastWriteTime).TotalSeconds -lt 15 -and
        (Get-Process WindowsSandboxRemoteSession, WindowsSandboxClient, WindowsSandbox -ErrorAction SilentlyContinue)
}
if ($StopKept) {
    if (& $keptAlive) {
        Set-Content -Path (Join-Path $keptDir "stop") -Value "stop"
        Write-Host "The kept sandbox closes in a few seconds."
    }
    else { Write-Host "No kept sandbox is running." }
    exit 0
}
if ($Keep -and $Installer) { throw "-Keep and -Installer don't go together: the installer test needs a clean Windows every time." }
if ($Keep -and $DebugBuild) { throw "-Keep and -DebugBuild don't go together." }
$useKept = $Keep -and (& $keptAlive)
if (-not $Keep -and (& $keptAlive)) {
    throw "A kept sandbox is running (-Keep) - run with -Keep too, or close it first: .\scripts\e2e_sandbox.ps1 -StopKept"
}

# No test moves a mouse pointer (see the description).
& (Join-Path $PSScriptRoot "no_mouse.ps1")

$sandboxExe = Join-Path $env:WINDIR "System32\WindowsSandbox.exe"
if (-not (Test-Path $sandboxExe)) {
    throw "Windows Sandbox isn't installed - turn on the Windows feature 'Windows-Sandbox' (and restart) first."
}
# The previous run's sandbox shuts itself down a few seconds after its
# "done" marker (sandbox_inside.ps1): two runs back to back wait for it.
$waitedFor = 0
while (-not $useKept -and (Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue) -and $waitedFor -lt 90) {
    Start-Sleep -Seconds 3
    $waitedFor += 3
}
if (-not $useKept -and (Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue)) {
    throw "A Windows Sandbox is already running - only one can run at a time. Close it first."
}

if ($DebugBuild -and $Installer) { throw "-DebugBuild and -Installer don't go together." }
if ($DebugBuild -and $Diagnostics) { throw "-DebugBuild and -Diagnostics don't go together (build.ps1 has no diagnostics build)." }
$builder = if ($Installer) { "installer.ps1" } elseif ($DebugBuild) { "build.ps1" } else { "package.ps1" }
$suffix = if ($Diagnostics) { "-diagnostics" } else { "" }
if ($SilentUpdate -and -not $Installer) { throw "-SilentUpdate needs -Installer." }
if ($SilentUpdate -and $Upgrade) { throw "-SilentUpdate and -Upgrade are two tests: run them one after the other." }
if ($SilentUpdate -and -not (Test-Path $SigningKey)) { throw "No signing key at $SigningKey (needed for the test manifest)." }
if ($SilentUpdate -and -not $SkipBuild) {
    # Two versions a minute apart: the older is installed, the newer is the update.
    $older = Get-Date -Format "yyyy.M.d.Hmm"
    $parts = $older.Split(".")
    $newer = ($parts[0..2] -join ".") + "." + ([int]$parts[3] + 1)
    foreach ($version in @($older, $newer)) {
        Write-Host "Building installer $version$suffix..." -ForegroundColor Cyan
        $builderArgs = @("-Version", $version)
        if ($Diagnostics) { $builderArgs += "-Diagnostics" }
        & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo "scripts\installer.ps1") @builderArgs | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "installer.ps1 failed." }
    }
    $SkipBuild = $true
}
if (-not $SkipBuild) {
    Write-Host "Building ($builder$(if ($Diagnostics) { ' -Diagnostics' }))..." -ForegroundColor Cyan
    $builderArgs = @()
    # The text itself in the log: only in this throwaway sandbox.
    if ($DebugBuild) { $builderArgs = @("-Config", "Debug", "-LogText") }
    if ($Diagnostics) { $builderArgs += "-Diagnostics" }
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $repo "scripts\$builder") @builderArgs | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "$builder failed." }
}
$buildDir = if ($DebugBuild) { "build" } else { "build-release$suffix" }
if (-not (Test-Path (Join-Path $repo "$buildDir\bin\PredictiveInputTIP.dll"))) {
    throw "No build in $buildDir\bin - run without -SkipBuild."
}
$insideArgs = " -Build 'C:\pi\$buildDir'"
if ($DebugBuild) {
    # The debug C runtime for the sandbox: the newest of each on this PC.
    $crtDir = Join-Path $repo "build\sandbox\crt"
    New-Item -ItemType Directory -Force -Path $crtDir | Out-Null
    $vcCrt = Get-ChildItem "C:\Program Files\Microsoft Visual Studio" -Recurse -Directory -Filter "Microsoft.VC*.DebugCRT" -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -like "*\debug_nonredist\x64\*" -and $_.FullName -notlike "*\onecore\*" } |
        Sort-Object FullName -Descending | Select-Object -First 1
    $ucrt = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin" -Recurse -Filter "ucrtbased.dll" -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -like "*\x64\ucrt\*" } | Sort-Object FullName -Descending | Select-Object -First 1
    if (-not $vcCrt -or -not $ucrt) { throw "Debug C runtime not found (Visual Studio debug_nonredist x64, Windows SDK ucrtbased.dll)." }
    Copy-Item (Join-Path $vcCrt.FullName "*.dll") $crtDir -Force
    Copy-Item $ucrt.FullName $crtDir -Force
    $insideArgs += " -DebugLog"
}
$setupArg = ""
if ($Installer) {
    $newest = {
        param($prefix)
        Get-ChildItem (Join-Path $repo "dist") -Filter "$prefix-Setup-*.exe" -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match ('^' + $prefix + '-Setup-[0-9.]+' + $suffix + '\.exe$') } |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
    }
    $setup = & $newest "TapCorrect"
    if (-not $setup) { throw "No installer of this kind in dist\ - run without -SkipBuild." }
    if ($SilentUpdate) {
        # The newest is the update; the one before it is installed first.
        $update = $setup
        $setup = Get-ChildItem (Join-Path $repo "dist") -Filter "TapCorrect-Setup-*.exe" |
            Where-Object { $_.Name -match ('^TapCorrect-Setup-[0-9.]+' + $suffix + '\.exe$') -and $_.FullName -ne $update.FullName -and
                (-not $From -or $_.Name -eq "TapCorrect-Setup-$From$suffix.exe") } |
            Sort-Object LastWriteTime -Descending | Select-Object -First 1
        if (-not $setup) { throw "-SilentUpdate needs two installers of this kind in dist\." }
    }
    Write-Host "Testing $($setup.Name)" -ForegroundColor Cyan
    $setupArg = " -Setup 'C:\pi\dist\$($setup.Name)'"
    if ($Upgrade) {
        $previous = & $newest "PredictiveInput"
        if (-not $previous) { throw "No PredictiveInput-Setup-* of this kind in dist\ to update from." }
        Write-Host "  as an update of $($previous.Name)" -ForegroundColor Cyan
        $setupArg += " -PreviousSetup 'C:\pi\dist\$($previous.Name)'"
        if ($FromCustomFolder) {
            Write-Host "  installed in C:\TapCorrect" -ForegroundColor Cyan
            $setupArg += " -PreviousDir 'C:\TapCorrect'"
        }
    }
}

$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
$resultsDir = if ($Keep) { Join-Path $keptDir $stamp } else { Join-Path $repo "build\sandbox\$stamp" }
New-Item -ItemType Directory -Force -Path $resultsDir | Out-Null

if ($SilentUpdate) {
    # The update the sandbox's tapcorrect.com serves: the newer installer and
    # its manifest, signed exactly like a release (UpdateManifest::
    # VerifySignature), naming a URL on tapcorrect.com that exists only there.
    if ($update.Name -notmatch '^TapCorrect-Setup-(?<version>[0-9]+(\.[0-9]+)*)') { throw "Unexpected name: $($update.Name)" }
    $updateVersion = $Matches["version"]
    $updateDir = Join-Path $resultsDir "update"
    New-Item -ItemType Directory -Force -Path $updateDir | Out-Null
    Copy-Item $update.FullName $updateDir
    $sha = [Security.Cryptography.SHA256]::Create()
    $hash = ($sha.ComputeHash([IO.File]::ReadAllBytes($update.FullName)) | ForEach-Object { $_.ToString("x2") }) -join ""
    $signed = "$updateVersion`nhttps://tapcorrect.com/sandbox-test/$($update.Name)`n$hash"
    $key = [Security.Cryptography.CngKey]::Import([IO.File]::ReadAllBytes($SigningKey), [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
    $signer = New-Object Security.Cryptography.ECDsaCng($key)
    $signer.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
    $signature = ($signer.SignData([Text.Encoding]::UTF8.GetBytes($signed)) | ForEach-Object { $_.ToString("x2") }) -join ""
    $manifestName = if ($Diagnostics) { "update-diagnostics.txt" } else { "update.txt" }
    [IO.File]::WriteAllText((Join-Path $updateDir $manifestName), "$signed`n$signature`n")
    Set-Content -Path (Join-Path $updateDir "version.txt") -Value $updateVersion -Encoding ASCII
    Write-Host "  updating itself to $($update.Name)" -ForegroundColor Cyan
    $setupArg += " -UpdateFiles 'C:\results\update'"
}

if ($Keep) {
    # The run, as a job for the kept sandbox; started first if there's none.
    @{ Suites = @($Suites); Build = "C:\pi\$buildDir" } | ConvertTo-Json | Set-Content -Path (Join-Path $resultsDir "job.json") -Encoding ASCII
    $command = "powershell.exe -NoProfile -ExecutionPolicy Bypass -Command `"& 'C:\pi\scripts\sandbox_inside.ps1' -Kept`""
    $resultsMount = $keptDir
    $resultsAt = "C:\kept"
    $wsb = Join-Path $keptDir "run.wsb"
    $networking = "Enable"
    if ($useKept) { Write-Host "Running in the kept sandbox ($($Suites -join ', '))..." -ForegroundColor Cyan }
    else { Remove-Item (Join-Path $keptDir "alive"), (Join-Path $keptDir "stop") -ErrorAction SilentlyContinue }
}
else {
    $networking = if ($Suites | Where-Object { $_ -like "*:prosemirror" -or $_ -like "*:slate" -or $_ -like "*:lexical" -or $_ -like "*:quill" -or $_ -like "*:react" }) { "Enable" } else { "Disable" }
    $suiteArgs = ($Suites | ForEach-Object { "'$_'" }) -join ","
    $command = "powershell.exe -NoProfile -ExecutionPolicy Bypass -Command `"& 'C:\pi\scripts\sandbox_inside.ps1' -Suites $suiteArgs$setupArg$insideArgs`""
    $resultsMount = $resultsDir
    $resultsAt = "C:\results"
    $wsb = Join-Path $resultsDir "run.wsb"
}
# The sandbox window never becomes the active one (sandbox_focus.ps1).
# While it starts, no program may bring a window to the front either
# (LockSetForegroundWindow; the user's own clicks and Alt+Tab still work).
. (Join-Path $PSScriptRoot "sandbox_focus.ps1")
[SandboxFocus]::Start("WindowsSandbox")
if (-not $useKept) {
    $xml = @"
<Configuration>
  <MappedFolders>
    <MappedFolder>
      <HostFolder>$repo</HostFolder>
      <SandboxFolder>C:\pi</SandboxFolder>
      <ReadOnly>true</ReadOnly>
    </MappedFolder>
    <MappedFolder>
      <HostFolder>$resultsMount</HostFolder>
      <SandboxFolder>$resultsAt</SandboxFolder>
      <ReadOnly>false</ReadOnly>
    </MappedFolder>
  </MappedFolders>
  <Networking>$networking</Networking>
  <!-- The paste cases set the clipboard: the sandbox's own, not the user's. -->
  <ClipboardRedirection>Disable</ClipboardRedirection>
  <MemoryInMB>4096</MemoryInMB>
  <LogonCommand>
    <Command>$([System.Security.SecurityElement]::Escape($command))</Command>
  </LogonCommand>
</Configuration>
"@
    Set-Content -Path $wsb -Value $xml -Encoding UTF8
    Write-Host "Starting Windows Sandbox ($($Suites -join ', '))$(if ($Keep) { ', kept open afterwards' })..." -ForegroundColor Cyan
    $locked = [SandboxFocus]::Lock()
    try {
        Start-Process -FilePath $sandboxExe -ArgumentList "`"$wsb`""
        # Until its session window is there and has settled.
        $until = (Get-Date).AddSeconds(90)
        while (-not [SandboxFocus]::HasWindow() -and (Get-Date) -lt $until) {
            Start-Sleep -Milliseconds 100
        }
        Start-Sleep -Seconds 10
    }
    finally { if ($locked) { [SandboxFocus]::Unlock() } }
}

# Ends the sandbox from outside. wsb.exe (newer Windows 11) stops it cleanly;
# without it, ending the session window does.
function Stop-Sandbox {
    if (Get-Command wsb.exe -ErrorAction SilentlyContinue) {
        wsb list 2>$null | ForEach-Object { if ($_ -match '[0-9a-f]{8}-[0-9a-f-]{27}') { wsb stop --id $Matches[0] 2>$null | Out-Null } }
    }
    Stop-Process -Name WindowsSandboxClient, WindowsSandboxRemoteSession -Force -ErrorAction SilentlyContinue
}

# When a sandbox's window lost its connection after $since. Without it the
# sandbox has no desktop: no window comes to the front, no key arrives, no
# picture can be taken. Read from the Remote Desktop client's own log, only
# what the sandbox's processes ($ids) wrote there; $null while connected.
function Get-LostConnection([datetime]$since, [int[]]$ids) {
    $filter = @{ LogName = "Microsoft-Windows-TerminalServices-RDPClient/Operational"; Id = 1026; StartTime = $since }
    Get-WinEvent -FilterHashtable $filter -ErrorAction SilentlyContinue |
        Where-Object { $ids -contains $_.ProcessId } | Sort-Object TimeCreated | Select-Object -First 1 -ExpandProperty TimeCreated
}

$done = Join-Path $resultsDir "done"
$waitingSince = Get-Date
$sandboxIds = @()
$lookAgain = Get-Date
$deadline = (Get-Date).AddMinutes($TimeoutMinutes)
# A sandbox started while the one before is still closing can stay empty: its
# script then never writes its log. Said after minutes, not at the deadline.
$startedBy = (Get-Date).AddMinutes(6)
while (-not (Test-Path $done)) {
    if (-not $Keep -and (Get-Date) -gt $startedBy -and -not (Test-Path (Join-Path $resultsDir "inside.log"))) {
        Stop-Sandbox
        [SandboxFocus]::Stop()
        throw "The sandbox never started its script (no inside.log after 6 minutes) - run it again."
    }
    if (-not $Keep -and (Get-Date) -gt $lookAgain) {
        $lookAgain = (Get-Date).AddSeconds(5)
        $sandboxIds += @(Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue).Id
        $lost = Get-LostConnection $waitingSince ($sandboxIds | Select-Object -Unique)
        # The end of a run closes the connection too, right after "done".
        if ($lost -and -not (Test-Path $done)) {
            Start-Sleep -Seconds 5
            if (-not (Test-Path $done)) {
                Stop-Sandbox
                [SandboxFocus]::Stop()
                throw "The sandbox lost its screen at $($lost.ToString('HH:mm:ss')) - nothing after that says anything about the program. Run it again."
            }
        }
    }
    if ((Get-Date) -gt $deadline) {
        # Closed here, or the next run can't start ("only one at a time").
        Stop-Sandbox
        [SandboxFocus]::Stop()
        throw "Timed out after $TimeoutMinutes minutes - see $resultsDir"
    }
    Start-Sleep -Seconds 1
}
# It shuts itself down now, but Windows inside can hang doing that, and the
# next run couldn't start.
if (-not $Keep) {
    $until = (Get-Date).AddSeconds(60)
    while ((Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue) -and (Get-Date) -lt $until) {
        Start-Sleep -Seconds 1
    }
    if (Get-Process WindowsSandbox, WindowsSandboxClient, WindowsSandboxRemoteSession -ErrorAction SilentlyContinue) {
        Write-Host "The sandbox didn't shut down within 60 s - stopped from outside."
        Stop-Sandbox
    }
}
if ([SandboxFocus]::Restored -gt 0) { Write-Host "The sandbox window was minimized $([SandboxFocus]::Restored) time(s) and shown again without the focus (a minimized sandbox can't be typed in)." }
if ([SandboxFocus]::Times -gt 0) { Write-Host "The sandbox window came to the front $([SandboxFocus]::Times) time(s) and was sent behind again within $([SandboxFocus]::LongestMs) ms." }

Write-Host ""
Get-Content (Join-Path $resultsDir "inside.log") | Where-Object { $_ -match "regsvr32|===|exit code|FAILED" } | Out-Host
$failures = 0
$reports = @($Suites)
if ($Installer) { $reports += "installer" }
foreach ($suite in $reports) {
    $log = Join-Path $resultsDir ($suite.Replace(":", "_") + ".log")
    if (-not (Test-Path $log)) { Write-Host "$suite - no log" -ForegroundColor Red; $failures++; continue }
    # A demo recording (record_demo.ps1) has no checks: its last line says
    # how many frames it saved.
    if ($suite -like "demo:*") {
        $last = Get-Content $log -Tail 3 | Where-Object { $_ -match "frames|Exception|error" } | Select-Object -Last 1
        Write-Host "${suite}: $last"
        if ($last -notmatch "frames in") { $failures++ }
        continue
    }
    $pass = (Select-String -Path $log -Pattern " PASS ").Count
    $fail = @(Select-String -Path $log -Pattern " FAIL ") + @(Select-String -Path $log -Pattern "^ABORTED:")
    # sandbox_inside.ps1 runs a failed suite once more; passing only on the
    # second attempt hides a timing problem or a bug, so it counts as red.
    $retried = Test-Path (Join-Path $resultsDir ($suite.Replace(":", "_") + ".attempt1.log"))
    $color = if ($fail.Count -eq 0 -and $pass -gt 0 -and -not $retried) { "Green" } else { "Red" }
    $note = if ($retried) { " (second attempt - the first failed, see .attempt1.log)" } else { "" }
    Write-Host ("{0}: {1} PASS, {2} FAIL{3}" -f $suite, $pass, $fail.Count, $note) -ForegroundColor $color
    $fail | ForEach-Object { Write-Host ("    " + $_.Line.Trim()) }
    if ($fail.Count -gt 0 -or $pass -eq 0 -or $retried) { $failures++ }
}
Write-Host "Logs: $resultsDir"
# It closes a few seconds after "done": guarded until then.
if (-not $Keep) { for ($i = 0; $i -lt 40 -and [SandboxFocus]::HasWindow(); $i++) { Start-Sleep -Milliseconds 500 } }
[SandboxFocus]::Stop()
if ($DebugBuild) { Write-Host "Text service log (dbgmon): $resultsDir\dbgmon.txt" }
exit $failures
