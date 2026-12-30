<#
.SYNOPSIS
    Measures what the suggestion rules do, before and after a change: typos
    fixed (every kind, at every position), false corrections on correct text
    and on real words the lists lack, completions two letters early, and the
    time a word costs. One table, saved under build\measure\.
.DESCRIPTION
    Uses prediction_tests.exe from build-release\bin (Release: the timings
    mean something there), or -Exe. The words come from the repository's own
    lists (the 20,000 most frequent of each language, written to
    build\measure\) and tests\audit\*_sample.txt; build\dict\added.txt (real
    German words the list lacks, from Wikipedia - not in the repository) is
    used when present, and so are the Wikipedia counts in
    build\downloads\<language>wiki (the short unknown words: the commonest
    real words of four to seven letters the lists lack). Compare two runs by
    their saved files.

    The 30 measurements run side by side, one process each (about a minute
    instead of several). The "us per word" figures are then inflated by the
    shared CPU: compare them only between runs made the same way, or use
    -Serial when the time per word is the question.
.PARAMETER Exe
    The prediction_tests.exe to measure (default build-release\bin).
.PARAMETER Label
    A word for the saved file's name (default: the time).
.PARAMETER Written
    The languages the typist writes, e.g. "en,de" (default: only the one
    measured): how much a word of another written language, left as typed,
    costs in typos, and how many of the other list's 2,000 most frequent
    words would still be changed.
.PARAMETER Main
    The language picked in the tray, e.g. "de": the others are only detected,
    and a word near to one of its words is corrected to that.
.PARAMETER Quick
    The 2,000 most frequent words instead of 20,000: a first look in seconds,
    not numbers to keep (saved as <label>-quick).
.PARAMETER Serial
    One measurement after another, as before: slower, but honest timings.
#>
param(
    [string]$Exe = "",
    [string]$Label = "",
    [string]$Written = "",
    [string]$Main = "",
    [switch]$Quick,
    [switch]$Serial
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
if ($Exe -eq "") { $Exe = Join-Path $repoRoot "build-release\bin\prediction_tests.exe" }
if (-not (Test-Path $Exe)) { throw "No $Exe - run scripts\package.ps1 first." }
$Exe = (Resolve-Path $Exe).Path
$measureDir = Join-Path $repoRoot "build\measure"
New-Item -ItemType Directory -Force -Path $measureDir | Out-Null
if ($Label -eq "") { $Label = Get-Date -Format "yyyyMMdd-HHmm" }
if ($Quick) { $Label += "-quick" }
$outFile = Join-Path $measureDir "$Label.txt"

$lines = New-Object System.Collections.Generic.List[string]
function Say([string]$text) { Write-Host $text; $lines.Add($text) }

# The most frequent words of each list, as the typo and prefix texts.
$count = if ($Quick) { 2000 } else { 20000 }
$top = @{}
foreach ($language in "de", "en") {
    $list = Join-Path $repoRoot "resources\dictionaries\$(if ($language -eq 'de') { 'de_DE' } else { 'en_US' }).txt"
    $file = Join-Path $measureDir "${language}_top$($count / 1000)k.txt"
    Get-Content -LiteralPath $list -Encoding UTF8 -TotalCount $count | Set-Content -LiteralPath $file -Encoding UTF8
    $top[$language] = $file
}
# The other list's most frequent words, without their counts.
$otherWords = @{}
if ($Written -ne "") {
    foreach ($pair in @("de", "en"), @("en", "de")) {
        $otherWords[$pair[0]] = Join-Path $measureDir "$($pair[1])_words_2k.txt"
        $words = [IO.File]::ReadLines($top[$pair[1]]) | Select-Object -First 2000 | ForEach-Object { ($_ -split ' ')[0] }
        [IO.File]::WriteAllLines($otherWords[$pair[0]], [string[]]$words, (New-Object Text.UTF8Encoding $false))
    }
}
$samples = @{ de = (Join-Path $repoRoot "tests\audit\de_sample.txt"); en = (Join-Path $repoRoot "tests\audit\en_sample.txt") }
$added = Join-Path $repoRoot "build\dict\added.txt"

# Real words of four to seven letters the lists lack: the commonest of the
# Wikipedia counts (build\downloads\<language>wiki, not in the repository),
# lower case as there. Short words are where a real word sits one slip from
# a commoner one; the unknown-words sample above is mostly long words.
# Written once to build\measure\, used when the download is there.
function Get-ShortSample([string]$language) {
    $file = Join-Path $measureDir "${language}_short_unknown_$($count / 1000)k.txt"
    if (Test-Path $file) { return $file }
    $wiki = Get-ChildItem (Join-Path $repoRoot "build\downloads\${language}wiki") -Filter "*.txt" -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if (-not $wiki) { return $null }
    $known = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    $name = if ($language -eq 'de') { 'de_DE' } else { 'en_US' }
    foreach ($list in "$name.txt", "${name}_names.txt") {
        $path = Join-Path $repoRoot "resources\dictionaries\$list"
        if (-not (Test-Path $path)) { continue }
        foreach ($line in [IO.File]::ReadLines($path)) { [void]$known.Add(($line -split ' ')[0]) }
    }
    $words = New-Object System.Collections.Generic.List[string]
    foreach ($line in [IO.File]::ReadLines($wiki.FullName)) {
        $word = ($line -split ' ')[0]
        if ($word -cmatch '^\p{Ll}{4,7}$' -and -not $known.Contains($word)) { $words.Add($word) }
        if ($words.Count -ge $count) { break }
    }
    [IO.File]::WriteAllLines($file, $words, (New-Object Text.UTF8Encoding($false)))
    return $file
}
$short = @{}
foreach ($language in "de", "en") { $short[$language] = Get-ShortSample $language }

# Every measurement is a process of its own, started with its own
# environment (PI_TYPO_AT / PI_TYPO_KIND) and its output in a file; the
# table is written in a fixed order once all are done.
$runDir = Join-Path $measureDir "runs-$Label"
New-Item -ItemType Directory -Force -Path $runDir | Out-Null
$runs = New-Object System.Collections.Generic.List[object]
function Start-Measure([string]$key, [string[]]$arguments, [hashtable]$environment = @{}) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $Exe
    $info.Arguments = ($arguments | ForEach-Object { '"' + $_ + '"' }) -join " "
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.WorkingDirectory = $repoRoot
    if ($Written -ne "") { $info.EnvironmentVariables["PI_WRITTEN_LANGUAGES"] = $Written }
    if ($Main -ne "") { $info.EnvironmentVariables["PI_MAIN_LANGUAGE"] = $Main }
    foreach ($name in $environment.Keys) { $info.EnvironmentVariables[$name] = $environment[$name] }
    $process = [System.Diagnostics.Process]::Start($info)
    # Read both streams asynchronously, or a full pipe stalls the process.
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    $run = [pscustomobject]@{ Key = $key; Process = $process; Out = $stdout; Err = $stderr; Lines = $null }
    $runs.Add($run)
    if ($Serial) { Complete-Measure $run }
}
function Complete-Measure($run) {
    if ($null -ne $run.Lines) { return }
    $run.Process.WaitForExit()
    $text = $run.Out.Result + $run.Err.Result
    $run.Lines = @($text -split "`r?`n" | Where-Object { $_ -ne "" })
}
function Result([string]$key) {
    $run = $runs | Where-Object Key -eq $key | Select-Object -First 1
    Complete-Measure $run
    return $run.Lines
}

$started = Get-Date
Start-Measure "unit" @()
foreach ($language in "de", "en") {
    Start-Measure "$language-audit" @("--audit", $language, $samples[$language])
    if ($language -eq "de" -and (Test-Path $added)) { Start-Measure "de-added" @("--audit", "de", $added) }
    if ($Written -ne "") { Start-Measure "$language-other" @("--audit", $language, $otherWords[$language]) }
    if ($short[$language]) { Start-Measure "$language-short" @("--audit", $language, $short[$language]) }
    foreach ($at in "middle", "last", "first") {
        foreach ($kind in "adjacent", "swap", "drop", "double") {
            if ($at -eq "last" -and $kind -ne "adjacent") { continue }
            Start-Measure "$language-$at-$kind" @("--typos", $language, $top[$language]) @{ PI_TYPO_AT = $at; PI_TYPO_KIND = $kind }
        }
    }
    Start-Measure "$language-prefixes-top" @("--prefixes", $language, $top[$language])
    Start-Measure "$language-prefixes-sample" @("--prefixes", $language, $samples[$language])
}

Say "measure_rules: $Exe$(if ($Quick) { ' (quick: top 2k)' })$(if ($Serial) { ' (serial)' })"
if ($Written -ne "") { Say "languages written: $Written" }
if ($Main -ne "") { Say "picked in the tray: $Main" }
Say "unit tests: $((Result 'unit') | Select-Object -Last 1)"
foreach ($language in "de", "en") {
    Say ""
    Say "--- $language ---"
    Say ("false corrections, own sample:  " + ((Result "$language-audit") | Where-Object { $_ -match "would be changed" }))
    if ($Written -ne "") {
        Say ("false corrections, common words of the other language: " + ((Result "$language-other") | Where-Object { $_ -match "would be changed" }))
    }
    if ($language -eq "de" -and (Test-Path $added)) {
        $audit = Result "de-added"
        Say ("false corrections, unknown words: " + ($audit | Where-Object { $_ -match "would be changed" }))
        $audit | Where-Object { $_ -match " -> " } | Set-Content -LiteralPath (Join-Path $measureDir "$Label-added-changed.txt") -Encoding UTF8
    }
    if ($short[$language]) {
        # A capital alone is right for German nouns and names typed small
        # here, so it is counted apart.
        $audit = Result "$language-short"
        $changed = @($audit | Where-Object { $_ -match " -> " })
        $casingOnly = @($changed | Where-Object { $pair = $_.Trim() -split ' -> '; $pair.Count -eq 2 -and $pair[0] -cne $pair[1] -and $pair[0].ToLowerInvariant() -ceq $pair[1].ToLowerInvariant() }).Count
        Say ("false corrections, short unknown words: " + ($audit | Where-Object { $_ -match "would be changed" }) + "; $($changed.Count - $casingOnly) not only the casing")
        $changed | Set-Content -LiteralPath (Join-Path $measureDir "$Label-short-changed.txt") -Encoding UTF8
    }
    foreach ($at in "middle", "last", "first") {
        foreach ($kind in "adjacent", "swap", "drop", "double") {
            if ($at -eq "last" -and $kind -ne "adjacent") { continue }
            Say ("typos {0,-6} {1,-8}: {2}" -f $at, $kind, ((Result "$language-$at-$kind") | Select-Object -Last 1))
        }
    }
    Say ("prefixes, top $($count / 1000)k: " + ((Result "$language-prefixes-top") | Select-Object -Last 1))
    Say ("prefixes, sample:  " + ((Result "$language-prefixes-sample") | Select-Object -Last 1))
}

Remove-Item -Recurse -Force -LiteralPath $runDir -ErrorAction SilentlyContinue
$lines | Set-Content -LiteralPath $outFile -Encoding ASCII
Write-Host ""
Write-Host ("Saved: $outFile ({0:N0} s)" -f ((Get-Date) - $started).TotalSeconds) -ForegroundColor Green
