<#
.SYNOPSIS
    Uploads the .nupkg that choco_test.ps1 packed to Chocolatey. Asks for the
    API key (https://community.chocolatey.org/account, "API Keys") without
    showing it, and keeps it nowhere: not on a command line, not in a file.
    201 means the package waits for moderation.
#>
param([switch]$Check)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Net.Http
$out = Join-Path (Split-Path $PSScriptRoot) 'build\choco-test\out'
$package = Get-ChildItem $out -Filter 'tapcorrect.*.nupkg'
if (@($package).Count -ne 1) { throw "Expected one package in $out. Run choco_test.ps1 first." }
if ((Select-String "$out\results.txt" -Pattern '^FAIL' -Quiet) -or -not (Test-Path "$out\done.txt")) { throw 'The package test did not pass.' }
Write-Host "Package: $($package.Name)"
if ($Check) { return }

$secure = Read-Host 'Chocolatey API key' -AsSecureString
$key = [System.Net.NetworkCredential]::new('', $secure).Password.Trim()
if (-not $key) { throw 'No key entered, nothing uploaded.' }
$client = [System.Net.Http.HttpClient]::new()
$file = [System.IO.File]::OpenRead($package.FullName)
try {
    $form = [System.Net.Http.MultipartFormDataContent]::new()
    $form.Add([System.Net.Http.StreamContent]::new($file), 'package', $package.Name)
    $client.DefaultRequestHeaders.Add('X-NuGet-ApiKey', $key)
    $answer = $client.PutAsync('https://push.chocolatey.org/api/v2/package/', $form).GetAwaiter().GetResult()
    Write-Host "Chocolatey answered: $([int]$answer.StatusCode) $($answer.ReasonPhrase)"
    if (-not $answer.IsSuccessStatusCode) { Write-Host $answer.Content.ReadAsStringAsync().Result; exit 1 }
    Write-Host 'Uploaded: https://community.chocolatey.org/packages/tapcorrect'
} finally {
    $file.Dispose(); $client.Dispose(); $key = $null
}
