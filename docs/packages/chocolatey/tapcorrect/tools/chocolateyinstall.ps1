$ErrorActionPreference = 'Stop'

$packageArgs = @{
  packageName    = $env:ChocolateyPackageName
  fileType       = 'exe'
  url64bit       = 'https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/v2026.12.30.2050/TapCorrect-Setup-2026.12.30.2050.exe'
  checksum64     = '8EBAABAD7E64E33E6358D3867EC427AF07CE8BF769B355180629506688919A4E'
  checksumType64 = 'sha256'
  silentArgs     = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-'
  validExitCodes = @(0)
}

Install-ChocolateyPackage @packageArgs
