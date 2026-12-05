<#
.SYNOPSIS
    Sums up the diagnostics file (common/diagnostics.h): what was changed,
    what was taken back, what Space left gray and why.

.DESCRIPTION
    Reads %LOCALAPPDATA%\PredictiveInput\diagnostics.log (or -Path) and
    prints a report: per kind and per rule how often a change was applied
    and how often it was taken back right away (Backspace), the pairs taken
    back most, the words Space left gray with the reason, Esc on a blue
    word, language switches, learned words, and apps where the text was
    behind or the brake engaged. Lines from before a rule's name was
    recorded still count per kind.

    Every taken-back change is a candidate for tests\suggestion_cases.txt;
    -Cases prints them in that file's format, to check by hand before
    adding (some were taken back on purpose for that one place).

.PARAMETER Path
    The diagnostics file. Default: the user's own.

.PARAMETER Since
    Only lines from this day on (yyyy-MM-dd), e.g. since an update.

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
#>
param(
    [string]$Path = (Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log"),
    [string]$Since = "",
    [int]$Top = 25,
    [switch]$Cases
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Path)) { throw "No diagnostics file at $Path." }

$applied = @("correct", "casing", "complete", "right")
$lines = New-Object System.Collections.Generic.List[object]
foreach ($raw in [System.IO.File]::ReadAllLines($Path, [System.Text.Encoding]::UTF8)) {
    $f = $raw.Split("`t")
    if ($f.Count -lt 5) { continue }
    if ($Since -and $f[0] -lt $Since) { continue }
    $lines.Add([pscustomobject]@{ Time = $f[0]; Version = $f[1]; App = $f[2]; Lang = $f[3]; Event = $f[4]; Fields = @($f | Select-Object -Skip 5) })
}
# Older builds of the unit tests wrote into the file
# (Diagnostics::OffInThisProcess keeps them out now).
$lines = @($lines | Where-Object { $_.App -ne "prediction_tests.exe" })
if ($lines.Count -eq 0) { Write-Host "Nothing recorded$(if ($Since) { " since $Since" })."; exit 0 }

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
$lastApplied = @{}
foreach ($l in $lines) {
    if ($applied -contains $l.Event -and $l.Fields.Count -ge 3) {
        $rule = if ($l.Fields.Count -ge 4) { $l.Fields[3] } else { "(not recorded)" }
        $how = $l.Fields[0]
        Add $byKind "$($l.Event)"
        Add $byRule "$($l.Event) / $rule"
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

$learned = $lines | Where-Object { $_.Event -eq "learn" } | ForEach-Object { "$($_.Fields[1]) ($($_.Fields[0]))" }
Section "Learned ($(@($learned).Count))"
Write-Host ("  " + ((@($learned) | Select-Object -Last $Top) -join ", "))

$trouble = @{}
foreach ($l in $lines | Where-Object { $_.Event -in @("behind", "brake") }) { Add $trouble "$($l.Event) in $($l.App)" }
Section "Text behind the keys, emergency brake"
TopOf $trouble

if ($Cases) {
    Section "Taken back, as test cases (check each before adding to tests\suggestion_cases.txt)"
    $caseLines.Keys | Sort-Object | ForEach-Object { "  $_" } | Write-Host
}
