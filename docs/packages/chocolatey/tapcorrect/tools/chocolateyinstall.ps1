$ErrorActionPreference = 'Stop'

$packageArgs = @{
  packageName    = $env:ChocolateyPackageName
  fileType       = 'exe'
  url64bit       = 'https://github.com/tapcorrect/PredictiveInput-Releases/releases/download/v2026.12.31.1314/TapCorrect-Setup-2026.12.31.1314.exe'
  checksum64     = '10880CF97BF60FBB6CDCAA802689D12B5C6E8732FE0EBE4115876B85DA0805B8'
  checksumType64 = 'sha256'
  silentArgs     = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-'
  validExitCodes = @(0)
}

Install-ChocolateyPackage @packageArgs
