$ErrorActionPreference = 'Stop'

$packageArgs = @{
  packageName    = $env:ChocolateyPackageName
  fileType       = 'exe'
  url64bit       = 'https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/v2026.12.30.2254/TapCorrect-Setup-2026.12.30.2254.exe'
  checksum64     = 'EC2C4D419EB5411DB4BE77E5792D7BA9CB79BE292964DEC491B69F5F5CF8662C'
  checksumType64 = 'sha256'
  silentArgs     = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-'
  validExitCodes = @(0)
}

Install-ChocolateyPackage @packageArgs
