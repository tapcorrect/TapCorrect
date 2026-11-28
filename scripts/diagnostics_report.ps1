<#
.SYNOPSIS
    Sums up a diagnostics.log (the diagnostics build's local record of what
    the text service did): which
    corrections were taken back, how often, and what the word became.

.DESCRIPTION
    Reads the local diagnostics file by default. One table per question:
    - events and apps, as counts
    - every typed word whose correction was undone, with how often, what it
      was corrected to, and what became of it afterwards (the "undone"
      lines: kept as typed, edited into another word, left behind)
    - corrections dismissed with Esc, and clicks on the typed word (softer
      signals of the same kind)
    - learned words
    The first table of undone words is the work list: each line is a
    candidate for tests/suggestion_cases.txt, and prediction_tests.exe
    --suggest shows why the engine chose as it did. Words other than plain
    words are already "*" in the file (never a password); nothing here reads
    anything else.

.EXAMPLE
    .\scripts\diagnostics_report.ps1
    .\scripts\diagnostics_report.ps1 diagnostics\laptop\diagnostics.log
#>
param(
    [string]$Path = (Join-Path $env:LOCALAPPDATA "PredictiveInput\diagnostics.log")
)
$ErrorActionPreference = "Stop"
if (-not (Test-Path $Path)) { throw "No file at $Path" }

$rows = foreach ($line in [IO.File]::ReadAllLines($Path, [Text.Encoding]::UTF8)) {
    if ($line.Trim().Length -eq 0) { continue }
    $f = $line.Split("`t")
    if ($f.Count -lt 5) { continue }
    [pscustomobject]@{
        Time = $f[0]; Version = $f[1]; App = $f[2]; Language = $f[3]; Event = $f[4]
        A = $(if ($f.Count -gt 5) { $f[5] } else { "" })
        B = $(if ($f.Count -gt 6) { $f[6] } else { "" })
        C = $(if ($f.Count -gt 7) { $f[7] } else { "" })
        D = $(if ($f.Count -gt 8) { $f[8] } else { "" })
    }
}
# Older builds of the unit tests wrote "brake" lines into the file
# (Diagnostics::OffInThisProcess now keeps them out).
$rows = @($rows | Where-Object { $_.App -ne "prediction_tests.exe" })
if ($rows.Count -eq 0) { Write-Host "Empty file: $Path"; exit 0 }

Write-Host ("{0}: {1} lines, {2} to {3}" -f $Path, $rows.Count, $rows[0].Time, $rows[-1].Time) -ForegroundColor Cyan

Write-Host "`nEvents" -ForegroundColor Cyan
$rows | Group-Object Event | Sort-Object Count -Descending |
    Format-Table @{ n = "Count"; e = { $_.Count } }, @{ n = "Event"; e = { $_.Name } } -AutoSize | Out-Host
Write-Host "Apps" -ForegroundColor Cyan
$rows | Group-Object App | Sort-Object Count -Descending |
    Format-Table @{ n = "Count"; e = { $_.Count } }, @{ n = "App"; e = { $_.Name } } -AutoSize | Out-Host

# Undone corrections: "undo" has typed (A) and the correction (B); "undone"
# has how (A), typed (B), the correction (C) and, when edited, the final
# word (D).
#
# An undo whose word then became our own suggestion anyway isn't a
# rejection: the user hit Space one letter early, Backspace by reflex (which
# undid our completion), typed the last letter and went on - "waru" ->
# "warum", undone, "warum" within a second. They are counted apart and left
# off the work list.
$retyped = New-Object 'System.Collections.Generic.HashSet[object]'
$pending = @{}
foreach ($r in $rows) {
    if ($r.Event -eq "undo") { $pending[$r.App] = $r }
    elseif ($r.Event -eq "undone" -and $pending.ContainsKey($r.App)) {
        $u = $pending[$r.App]
        $pending.Remove($r.App)
        if ($r.A -eq "edited" -and $r.B -ceq $u.A -and $r.D -ceq $r.C) {
            [void]$retyped.Add($u)
            [void]$retyped.Add($r)
        }
    }
}
$allUndos = @($rows | Where-Object Event -eq "undo")
$undos = @($allUndos | Where-Object { -not $retyped.Contains($_) })
$outcomes = @($rows | Where-Object { $_.Event -eq "undone" -and -not $retyped.Contains($_) })
$retypedUndos = @($allUndos | Where-Object { $retyped.Contains($_) })
Write-Host ("Corrections taken back: {0} ({1} distinct words)" -f $undos.Count, @($undos | Group-Object A).Count) -ForegroundColor Cyan
if ($retypedUndos.Count -gt 0) {
    $words = ($retypedUndos | ForEach-Object { "$($_.A)->$($_.B)" } | Sort-Object -Unique) -join ", "
    Write-Host ("  Not counted: {0} undos that ended in our own word anyway (Backspace by reflex, last letter typed): {1}" -f $retypedUndos.Count, $words)
}
$undos | Group-Object A | Sort-Object @{ e = "Count"; Descending = $true }, Name | ForEach-Object {
    $typed = $_.Name
    $corrections = ($_.Group | Group-Object B | Sort-Object Count -Descending | ForEach-Object { $_.Name }) -join ", "
    $became = @($outcomes | Where-Object B -eq $typed | ForEach-Object {
        if ($_.A -eq "edited") { "edited -> " + $_.D } else { $_.A }
    })
    $becameText = if ($became.Count -gt 0) { ($became | Group-Object | Sort-Object Count -Descending | ForEach-Object { if ($_.Count -gt 1) { "$($_.Name) x$($_.Count)" } else { $_.Name } }) -join ", " } else { "?" }
    $learned = if (@($rows | Where-Object { $_.Event -eq "learn" -and $_.B -eq $typed }).Count -gt 0) { "learned" } else { "" }
    [pscustomobject]@{ Undone = $_.Count; Typed = $typed; CorrectedTo = $corrections; Became = $becameText; Learned = $learned }
} | Format-Table -AutoSize -Wrap | Out-Host
Write-Host "  Became: what the word was after the undo - kept as typed, edited -> the word it became, left (caret moved away),"
Write-Host "  ? for undos before the build that records it. Learned: the word is in the learned-words list by now."

$escs = @($rows | Where-Object { $_.Event -eq "esc" -and $_.A -eq "active" })
$keeps = @($rows | Where-Object Event -eq "keep")
if ($escs.Count -gt 0 -or $keeps.Count -gt 0) {
    Write-Host ("`nDismissed with Esc while a correction was on offer: {0}; typed word clicked: {1}" -f $escs.Count, $keeps.Count) -ForegroundColor Cyan
    @($escs | ForEach-Object { [pscustomobject]@{ How = "esc"; Typed = $_.B; Offered = $_.C } }) +
    @($keeps | ForEach-Object { [pscustomobject]@{ How = $_.A; Typed = $_.B; Offered = $_.C } }) |
        Group-Object Typed, Offered | Sort-Object Count -Descending |
        Format-Table @{ n = "Count"; e = { $_.Count } }, @{ n = "Typed"; e = { $_.Group[0].Typed } }, @{ n = "Offered"; e = { $_.Group[0].Offered } }, @{ n = "How"; e = { ($_.Group | ForEach-Object { $_.How } | Sort-Object -Unique) -join ", " } } -AutoSize | Out-Host
}

$learns = @($rows | Where-Object Event -eq "learn")
if ($learns.Count -gt 0) {
    Write-Host ("`nLearned: {0}" -f $learns.Count) -ForegroundColor Cyan
    $learns | Format-Table @{ n = "Time"; e = { $_.Time } }, @{ n = "Word"; e = { $_.B } }, @{ n = "How"; e = { $_.A } } -AutoSize | Out-Host
}
