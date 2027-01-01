<#
.SYNOPSIS
    What a blind person hears while typing with TapCorrect: types with the
    screen reader NVDA running and compares what it says with and without
    corrections. Only on a throwaway Windows of a build service
    (.github/workflows/screen-readers.yml).

.DESCRIPTION
    NVDA writes what it says into its log instead of speaking it. Logs:
    C:\results.
#>
param([string[]]$Apps = @("edge", "firefox"))
$ErrorActionPreference = "Stop"
if ($env:GITHUB_ACTIONS -ne "true" -or $env:RUNNER_ENVIRONMENT -ne "github-hosted") { throw "Only for a throwaway machine of the build service." }

$version = "2026.3.3"
$hash = "30825468FF67AFA161C7BE0BA28560FAA5A93A16A99F7E374A0F966612AEEB8E"
$setup = "C:\nvda-setup.exe"
Invoke-WebRequest "https://github.com/nvaccess/nvda/releases/download/release-$version/nvda_$version.exe" -OutFile $setup -UseBasicParsing
if ((Get-FileHash $setup -Algorithm SHA256).Hash -ne $hash) { throw "NVDA's checksum differs." }
Start-Process $setup -ArgumentList "--create-portable-silent", "--portable-path=C:\nvda" -Wait
if (-not (Test-Path "C:\nvda\nvda.exe")) { throw "No portable NVDA." }
New-Item -ItemType Directory -Force "C:\nvda\userConfig", "C:\results" | Out-Null
Set-Content "C:\nvda\userConfig\nvda.ini" -Encoding ASCII -Value @"
schemaVersion = 13
[general]
	showWelcomeDialogAtStartup = False
	playStartAndExitSounds = False
[update]
	autoCheck = False
	askedAllowUsageStats = True
[speech]
	synth = silence
[keyboard]
	speakTypedCharacters = 1
	speakTypedWords = 1
[debugLog]
	events = True
"@
$nvdaLog = "C:\results\nvda.log"
Start-Process "C:\nvda\nvda.exe" -ArgumentList "--minimal", "--log-level=10", "--log-file=$nvdaLog"
Start-Sleep -Seconds 15
if (-not (Get-Process nvda -ErrorAction SilentlyContinue)) { Get-Content $nvdaLog -Tail 40; throw "NVDA isn't running." }

$code = 0
foreach ($app in $Apps) {
    & (Join-Path $PSScriptRoot "typing_on_ci.ps1") -Suites "${app}:en:speech"
    if ($LASTEXITCODE -ne 0) { $code = 1 }
    if (Test-Path "C:\e2e\speech-marks.txt") { Move-Item "C:\e2e\speech-marks.txt" "C:\results\marks-$app.txt" -Force }
}
Get-Process nvda -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 1

# The log's entries: "LEVEL - where (time) - thread:" and the text below.
$entries = New-Object System.Collections.Generic.List[object]
foreach ($line in [IO.File]::ReadAllLines($nvdaLog)) {
    if ($line -match '^(\w+) - (\S+) \((\d\d:\d\d:\d\d\.\d+)\)') { $entries.Add([pscustomobject]@{ Where = $matches[2]; Time = $matches[3]; Text = "" }) }
    elseif ($entries.Count) { $entries[$entries.Count - 1].Text += $line + " " }
}
foreach ($app in $Apps) {
    $marks = if (Test-Path "C:\results\marks-$app.txt") { @(Get-Content "C:\results\marks-$app.txt") } else { @() }
    Write-Host "== $app"
    for ($i = 0; $i -lt $marks.Count - 1; $i++) {
        $from, $what = $marks[$i].Split(" ", 2) # the time, the step
        $to = $marks[$i + 1].Split(" ", 2)[0]
        $said = @($entries | Where-Object { $_.Where -like "speech.speech.speak*" -and $_.Time -ge $from -and $_.Time -lt $to } | ForEach-Object { $_.Text -replace "LangChangeCommand \('[^']*'\),? ?", "" })
        # The word that stands there now is told, once.
        $wanted = @{ "on: Space" = "the"; "on: Backspace" = "teh" }[$what]
        if ($wanted) {
            $times = @($said | Where-Object { $_ -match "Speaking \['$wanted'" }).Count
            Write-Host "$(if ($times -eq 1) { 'PASS' } else { 'FAIL'; $code = 1 })  ${app}: '$wanted' is heard at '$what' ($times times)"
        }
        if ($what -notlike "*: end") { Write-Host "$what`n      $($said -join "`n      ")" }
    }
}
$ours = @($entries | Where-Object { $_.Text -match "PredictiveInput|TapCorrect" -and $_.Text -notmatch "nvda.ini" })
Write-Host "== NVDA's entries that name one of our windows: $($ours.Count)"
$ours | Select-Object -First 25 | ForEach-Object { Write-Host "$($_.Time) $($_.Where): $($_.Text.Substring(0, [Math]::Min(300, $_.Text.Length)))" }
exit $code
