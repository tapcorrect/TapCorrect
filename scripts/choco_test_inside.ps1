# Runs inside Windows Sandbox, started by choco_test.ps1.
$ErrorActionPreference = 'Continue'
$out = 'C:\out'
Start-Transcript -Path "$out\transcript.txt" | Out-Null
function Report($name, $ok, $detail) {
    "$(if ($ok) {'PASS'} else {'FAIL'})  $name  $detail" | Tee-Object -FilePath "$out\results.txt" -Append
}
function Get-Listed {
    Get-ChildItem 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall' | Get-ItemProperty |
        Where-Object { $_.DisplayName -like 'TapCorrect*' }
}
$version = ([xml](Get-Content C:\pkg\tapcorrect.nuspec)).package.metadata.version
$tray = 'C:\Program Files\TapCorrect\PredictiveInputTray.exe'

# The bare sandbox would block an unsigned installer (Smart App Control).
Set-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy' VerifiedAndReputablePolicyState 0 -Type DWord -ErrorAction SilentlyContinue
CiTool.exe -r 2>$null | Out-Null

# The sandbox runs this before its network is up.
$until = (Get-Date).AddMinutes(3)
while (-not (Resolve-DnsName community.chocolatey.org -ErrorAction SilentlyContinue) -and (Get-Date) -lt $until) { Start-Sleep 2 }

[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor 3072
Set-ExecutionPolicy Bypass -Scope Process -Force
Invoke-Expression ((New-Object Net.WebClient).DownloadString('https://community.chocolatey.org/install.ps1'))
$choco = 'C:\ProgramData\chocolatey\bin\choco.exe'
Report 'chocolatey installed' (Test-Path $choco) ''
if (-not (Test-Path $choco)) {
    # Nothing after this can say anything about the package.
    Stop-Transcript | Out-Null
    'done' | Set-Content "$out\done.txt"
    shutdown /s /t 3
    exit
}

Copy-Item C:\pkg C:\work -Recurse
Set-Location C:\work
& $choco pack 2>&1 | Tee-Object "$out\pack.txt"
$package = "C:\work\tapcorrect.$version.nupkg"
Report 'pack' (Test-Path $package) $package
Copy-Item $package $out

# From the version people have now, out of the public repository. This comes
# first: after an uninstall, Windows wants a restart before the next install.
& $choco install tapcorrect -y --no-progress 2>&1 | Tee-Object "$out\install_published.txt"
Report 'published version installs' ($LASTEXITCODE -eq 0) "$((Get-Listed).DisplayVersion)"
& $choco upgrade tapcorrect -s C:\work -y --no-progress 2>&1 | Tee-Object "$out\upgrade.txt"
Report 'upgrade: exit code' ($LASTEXITCODE -eq 0) "$LASTEXITCODE"
$listed = @(Get-Listed)
Report 'upgrade: listed once, with this version' ($listed.Count -eq 1 -and $listed[0].DisplayVersion -eq $version) "$($listed.DisplayVersion)"
Report 'upgrade: program is there' (Test-Path $tray) $tray

& $choco uninstall tapcorrect -y --no-progress 2>&1 | Tee-Object "$out\uninstall.txt"
Report 'uninstall: exit code' ($LASTEXITCODE -eq 0) "$LASTEXITCODE"
Start-Sleep 5
Report 'uninstall: not listed any more' ($null -eq (Get-Listed)) ''
Report 'uninstall: program is gone' (-not (Test-Path $tray)) ''

Stop-Transcript | Out-Null
'done' | Set-Content "$out\done.txt"
shutdown /s /t 3
