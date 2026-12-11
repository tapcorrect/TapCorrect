$ErrorActionPreference = 'Stop'

$packageArgs = @{
  packageName    = $env:ChocolateyPackageName
  fileType       = 'exe'
  url64bit       = 'https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/v2026.12.11.1544/TapCorrect-Setup-2026.12.11.1544.exe'
  checksum64     = 'ED23317E7770C5557285A27B85895173128C7A315AA8C64D224275BFF6FB131B'
  checksumType64 = 'sha256'
  silentArgs     = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-'
  validExitCodes = @(0)
}

Install-ChocolateyPackage @packageArgs
