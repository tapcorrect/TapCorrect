<#
.SYNOPSIS
    Sums up the diagnostics file (common/diagnostics.h): what was changed,
    what was taken back, what Space left gray and why.

.DESCRIPTION
    Reads %LOCALAPPDATA%\PredictiveInput\diagnostics.log (or -Path) and
    prints a report: per kind and per rule how often a change was applied
    and how often it was taken back right away (Backspace), the same per
    version (with how many changes were made in German and in English) and
    per app, the pairs taken back most, the words Space left gray with the
    reason, Esc on a blue word, language switches, the words learned (and
    those kept but not learned yet, and forgotten ones), apps where the
    text was behind or the brake engaged, and the waits: the text service's
    own (slow) against the app's (a key taken late, typed keys shown late,
    words decided late). Lines from before a rule's name was recorded still
    count per kind.

    Every taken-back change is a candidate for tests\suggestion_cases.txt;
    -Cases prints them in that file's format, to check by hand before
    adding (some were taken back on purpose for that one place).

.PARAMETER Path
    The diagnostics file. Default: the user's own.

.PARAMETER Since
    Only lines from this day on (yyyy-MM-dd), e.g. since an update.

.PARAMETER MinVersion
    Only lines written by this version or a newer one (e.g. 2026.12.5.2103),
    to see what's left after a release.

.PARAMETER Top
    How many entries each list shows (default 25).

.PARAMETER Cases
    Also print the taken-back changes as test-case lines.

    An undo whose word then became our own suggestion anyway isn't a
    rejection: Space one letter early, Backspace by reflex (which undid our
    completion), the last letter, on ("waru" -> "warum", undone, "warum"
    within a second). Those are counted apart and left off the lists.

.EXAMPLE
    .\scripts\diagnostics_report.ps1 -Since (Get-Date).AddDays(-7).ToString("yyyy-MM-dd")
    .\scripts\diagnostics_report.ps1 diagnostics\laptop\diagnostics.log -Cases
    .\scripts\diagnostics_report.ps1 -MinVersion 2026.12.5.2103
#>
param(
    [string]$Path = (Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log"),
    [string]$Since = "",
    [string]$MinVersion = "",
    [int]$Top = 25,
    [switch]$Cases
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Path)) { throw "No diagnostics file at $Path." }

$applied = @("correct", "casing", "complete", "right")
function VersionOf([string]$text) { $v = $null; if ([version]::TryParse($text, [ref]$v)) { $v } else { [version]"0.0" } }
$minVersion = if ($MinVersion) { VersionOf $MinVersion } else { $null }
$lines = New-Object System.Collections.Generic.List[object]
foreach ($raw in [System.IO.File]::ReadAllLines($Path, [System.Text.Encoding]::UTF8)) {
    $f = $raw.Split("`t")
    if ($f.Count -lt 5) { continue }
    if ($Since -and $f[0] -lt $Since) { continue }
    if ($minVersion -and (VersionOf $f[1]) -lt $minVersion) { continue }
    $lines.Add([pscustomobject]@{ Time = $f[0]; Version = $f[1]; App = $f[2]; Lang = $f[3]; Event = $f[4]; Fields = @($f | Select-Object -Skip 5) })
}
# Older builds of the unit tests wrote into the file
# (Diagnostics::OffInThisProcess keeps them out now).
$lines = @($lines | Where-Object { $_.App -ne "prediction_tests.exe" })
if ($lines.Count -eq 0) { Write-Host "Nothing recorded$(if ($Since) { " since $Since" })$(if ($MinVersion) { " by $MinVersion or newer" })."; exit 0 }

function Section([string]$title) { Write-Host ""; Write-Host "== $title" }
function Percent([int]$part, [int]$whole) { if ($whole -eq 0) { "-" } else { "{0:N1}%" -f (100.0 * $part / $whole) } }
function TopOf($table, [string]$label) {
    $table.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First $Top |
        ForEach-Object { "  {0,5}  {1}" -f $_.Value, $_.Key } | Write-Host
    if ($table.Count -eq 0) { Write-Host "  (none)" }
}
function Add($table, [string]$key) { if ($table.ContainsKey($key)) { $table[$key]++ } else { $table[$key] = 1 } }

Write-Host "Diagnostics $Path"
Write-Host "From $($lines[0].Time) to $($lines[$lines.Count - 1].Time), $($lines.Count) lines"
$versions = $lines | Group-Object Version | Sort-Object Count -Descending | ForEach-Object { "$($_.Name) ($($_.Count))" }
Write-Host "Versions: $($versions -join ', ')"
$apps = $lines | Where-Object { $_.Lang -ne "-" } | Group-Object App | Sort-Object Count -Descending | Select-Object -First 8 |
    ForEach-Object { "$($_.Name) ($($_.Count))" }
Write-Host "Apps: $($apps -join ', ')"

# Reflex undos: an "undo" whose "undone" says the word was edited into the
# very correction it had taken back. An "undo" is [kind,] typed, result;
# an "undone" is how, typed, correction[, final].
$reflex = New-Object 'System.Collections.Generic.HashSet[object]'
$pendingUndo = @{}
foreach ($l in $lines) {
    if ($l.Event -eq "undo") { $pendingUndo[$l.App] = $l }
    elseif ($l.Event -eq "undone" -and $pendingUndo.ContainsKey($l.App)) {
        $u = $pendingUndo[$l.App]
        $pendingUndo.Remove($l.App)
        $typed = $u.Fields[$u.Fields.Count - 2]
        if ($l.Fields[0] -eq "edited" -and $l.Fields.Count -ge 4 -and $l.Fields[1] -ceq $typed -and $l.Fields[3] -ceq $l.Fields[2]) {
            [void]$reflex.Add($u)
            [void]$reflex.Add($l)
        }
    }
}

# Applied changes and what was taken back. An "undo" names its kind since
# the rule names are recorded; before that it belongs to the last change in
# the same app.
$byKind = @{}; $undoneByKind = @{}; $byRule = @{}; $undoneByRule = @{}
$undonePairs = @{}; $caseLines = @{}
$appliedByVersion = @{}; $undoneByVersion = @{}; $appliedByApp = @{}; $undoneByApp = @{}
$lastApplied = @{}
foreach ($l in $lines) {
    if ($applied -contains $l.Event -and $l.Fields.Count -ge 3) {
        $rule = if ($l.Fields.Count -ge 4) { $l.Fields[3] } else { "(not recorded)" }
        $how = $l.Fields[0]
        Add $byKind "$($l.Event)"
        Add $byRule "$($l.Event) / $rule"
        Add $appliedByVersion "$($l.Version)|$($l.Lang)"
        Add $appliedByApp $l.App
        $lastApplied[$l.App] = [pscustomobject]@{ Kind = $l.Event; Rule = $rule; Typed = $l.Fields[1]; Chosen = $l.Fields[2]; How = $how; Lang = $l.Lang }
    }
    elseif ($l.Event -eq "undo" -and $reflex.Contains($l)) {
        $lastApplied.Remove($l.App)
    }
    elseif ($l.Event -eq "undo") {
        $last = $lastApplied[$l.App]
        $typed = $l.Fields[$l.Fields.Count - 2]; $result = $l.Fields[$l.Fields.Count - 1]
        $kind = if ($l.Fields.Count -ge 3) { $l.Fields[0] } elseif ($last) { $last.Kind } else { "?" }
        $rule = if ($last -and $last.Typed -eq $typed) { $last.Rule } else { "?" }
        Add $undoneByKind $kind
        Add $undoneByRule "$kind / $rule"
        Add $undoneByVersion $l.Version
        Add $undoneByApp $l.App
        Add $undonePairs "$($l.Lang)  $typed -> $result  ($kind, $rule)"
        $caseLines["$($l.Lang) | 1 $typed | 1 $typed"] = 1
        $lastApplied.Remove($l.App)
    }
}

Section "Applied and taken back right away, per kind"
foreach ($k in $byKind.Keys | Sort-Object) {
    $u = [int]$undoneByKind[$k]
    "  {0,-10} {1,6} applied  {2,5} undone  {3,6}" -f $k, $byKind[$k], $u, (Percent $u $byKind[$k]) | Write-Host
}
Section "Per rule (lines with the rule's name)"
foreach ($k in $byRule.Keys | Sort-Object) {
    $u = [int]$undoneByRule[$k]
    "  {0,-34} {1,6} applied  {2,5} undone  {3,6}" -f $k, $byRule[$k], $u, (Percent $u $byRule[$k]) | Write-Host
}
# Per version: whether a release changed how often changes are taken back,
# and in which language the changes were made (many English ones in German
# writing mean the language detection or the tray's language was off).
Section "Per version (applied in German / English, taken back right away)"
$versionNames = @($appliedByVersion.Keys | ForEach-Object { $_.Split("|")[0] } | Sort-Object -Unique | Sort-Object { VersionOf $_ })
foreach ($v in $versionNames) {
    $de = [int]$appliedByVersion["$v|de"]; $en = [int]$appliedByVersion["$v|en"]
    $all = @($appliedByVersion.Keys | Where-Object { $_.StartsWith("$v|") } | ForEach-Object { [int]$appliedByVersion[$_] } | Measure-Object -Sum).Sum
    $u = [int]$undoneByVersion[$v]
    "  {0,-18} {1,6} applied (de {2,5}, en {3,5})  {4,5} undone  {5,6}" -f $v, $all, $de, $en, $u, (Percent $u $all) | Write-Host
}
Section "Per app (most changes first)"
$appliedByApp.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 10 | ForEach-Object {
    $u = [int]$undoneByApp[$_.Key]
    "  {0,-30} {1,6} applied  {2,5} undone  {3,6}" -f $_.Key, $_.Value, $u, (Percent $u $_.Value) | Write-Host
}

Section "Taken back most"
TopOf $undonePairs
if ($reflex.Count -gt 0) {
    Write-Host ("  Not counted: {0} undos that ended in our own word anyway (Backspace by reflex)" -f ($reflex.Count / 2))
}

# What happened after an undo: kept, left, or edited into something else.
$afterUndo = @{}; $editedInto = @{}
foreach ($l in $lines | Where-Object { $_.Event -eq "undone" -and -not $reflex.Contains($_) }) {
    Add $afterUndo $l.Fields[0]
    if ($l.Fields[0] -eq "edited" -and $l.Fields.Count -ge 4) { Add $editedInto "$($l.Lang)  $($l.Fields[1]) (not $($l.Fields[2])) -> $($l.Fields[3])" }
}
Section "After an undo"
TopOf $afterUndo
Section "Undone, then edited into (what was meant)"
TopOf $editedInto

# Space with a gray middle: the word the bar offered, and why Space left it.
$passive = @{}; $passiveWhy = @{}
foreach ($l in $lines | Where-Object { $_.Event -eq "passive" }) {
    $why = $l.Fields[0]
    Add $passiveWhy ($why -replace " [0-9]+<[0-9]+$", "")
    $offered = if ($l.Fields.Count -ge 3) { $l.Fields[2] } else { "" }
    Add $passive "$($l.Lang)  $($l.Fields[1]) (gray: $offered)  $why"
}
Section "Space left a gray word, why"
TopOf $passiveWhy
Section "Space left a gray word, most often"
TopOf $passive

$esc = @{}
foreach ($l in $lines | Where-Object { $_.Event -eq "esc" -and $_.Fields[0] -eq "active" }) { Add $esc "$($l.Lang)  $($l.Fields[1]) (blue: $($l.Fields[2]))" }
Section "Esc on a blue word"
TopOf $esc

$keeps = @{}
foreach ($l in $lines | Where-Object { $_.Event -eq "keep" }) { Add $keeps "$($l.Lang)  $($l.Fields[1]) (offered: $($l.Fields[2]))" }
Section "Typed word clicked to keep it"
TopOf $keeps

$clicks = @{}
foreach ($l in $lines | Where-Object { $_.Fields.Count -ge 1 -and $_.Fields[0] -like "click*" }) { Add $clicks "$($l.Event) $($l.Fields[0])" }
Section "Clicks on the bar"
TopOf $clicks

$lang = @{}
foreach ($l in $lines | Where-Object { $_.Event -eq "lang" }) { Add $lang "to $($l.Lang) by '$($l.Fields[1])' ($($l.Fields[0]), $($l.App))" }
Section "Language switches (the word that tipped it)"
TopOf $lang

# A "learn" line is written on every keep ("kept N", N keeps so far) and
# when a word typed unchanged often enough is learned at once ("typed N").
# Only a "typed" line, or a "kept" line that reached the version's number
# of keeps, means the word is learned; the rest are on their way. Versions
# before the one named below learned on the second keep, later ones on the
# third (the tray raised words kept twice to three, so those stay learned).
$learnedNow = [ordered]@{}; $onTheWay = @{}; $forgotten = [ordered]@{}
foreach ($l in $lines | Where-Object { $_.Event -in @("learn", "unlearn") }) {
    $word = if ($l.Fields.Count -ge 2) { $l.Fields[1] } else { "" }
    if (-not $word) { continue }
    if ($l.Event -eq "unlearn") {
        if ($learnedNow.Contains($word)) { $learnedNow.Remove($word) }
        $onTheWay.Remove($word)
        $forgotten[$word] = $l.Time
        continue
    }
    $parts = $l.Fields[0].Split(" ")
    $n = 0; [void][int]::TryParse($parts[-1], [ref]$n)
    $needed = if ((VersionOf $l.Version) -ge [version]"2026.12.5.2103") { 3 } else { 2 }
    if ($parts[0] -eq "typed" -or $n -ge $needed) {
        if ($learnedNow.Contains($word)) { $learnedNow.Remove($word) }
        $learnedNow[$word] = "$($parts[0])"
        $onTheWay.Remove($word)
        $forgotten.Remove($word)
    }
    elseif (-not $learnedNow.Contains($word)) { $onTheWay[$word] = $n }
}
Section "Learned ($($learnedNow.Count); newest last; typed = learned from typing it unchanged)"
$shown = @($learnedNow.Keys | Select-Object -Last $Top | ForEach-Object { if ($learnedNow[$_] -eq "typed") { "$_ (typed)" } else { $_ } })
Write-Host ("  " + $(if ($shown.Count) { $shown -join ", " } else { "(none)" }))
Section "Kept, not learned yet ($($onTheWay.Count); learned on the third keep)"
$twice = @($onTheWay.Keys | Where-Object { $onTheWay[$_] -ge 2 } | Sort-Object)
$once = @($onTheWay.Keys | Where-Object { $onTheWay[$_] -lt 2 } | Sort-Object)
Write-Host ("  kept twice ({0}): {1}" -f $twice.Count, $(if ($twice.Count) { ($twice | Select-Object -First $Top) -join ", " } else { "-" }))
Write-Host ("  kept once ({0}): {1}" -f $once.Count, $(if ($once.Count) { ($once | Select-Object -First $Top) -join ", " } else { "-" }))
if ($forgotten.Count -gt 0) {
    Section "Forgotten ($($forgotten.Count))"
    Write-Host ("  " + (@($forgotten.Keys | Select-Object -Last $Top) -join ", "))
}

$trouble = @{}
foreach ($l in $lines | Where-Object { $_.Event -in @("behind", "brake") }) { Add $trouble "$($l.Event) in $($l.App)" }
Section "Text behind the keys, emergency brake"
TopOf $trouble

# Whose doing a missed correction was. slow: a key or a text change took the
# text service that long (its own work and the app's answers to it).
# keywait: the app took a key out of its queue that long after it was typed.
# textwait: it showed typed keys that late. late: words decided after such a
# wait (changed, of those with a correction).
$waits = @{}
foreach ($l in $lines | Where-Object { $_.Event -in @("slow", "keywait", "textwait", "late") }) {
    $ms = 0
    foreach ($field in $l.Fields) { if ($field -match '^(\d+) ms$') { $ms = [int]$matches[1] } }
    $key = "$($l.Event) in $($l.App)"
    if (-not $waits.ContainsKey($key)) { $waits[$key] = [pscustomobject]@{ Count = 0; Longest = -1; At = "" } }
    $waits[$key].Count++
    if ($ms -gt $waits[$key].Longest) { $waits[$key].Longest = $ms; $waits[$key].At = $l.Time }
}
Section "Waits (slow: the text service; keywait, textwait, late: the app)"
foreach ($key in $waits.Keys | Sort-Object) {
    Write-Host ("  {0,5}  {1}, longest {2} ms ({3})" -f $waits[$key].Count, $key, $waits[$key].Longest, $waits[$key].At)
}
if ($waits.Count -eq 0) { Write-Host "  (none)" }
$leftLate = @($lines | Where-Object { $_.Event -eq "late" -and $_.Fields.Count -ge 2 -and $_.Fields[0] -ne $_.Fields[1] })
if ($leftLate.Count -gt 0) { Write-Host "  $($leftLate.Count) time(s) a word decided late stayed as typed though it had a correction" }

if ($Cases) {
    Section "Taken back, as test cases (check each before adding to tests\suggestion_cases.txt)"
    $caseLines.Keys | Sort-Object | ForEach-Object { "  $_" } | Write-Host
}
