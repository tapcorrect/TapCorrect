$ErrorActionPreference = 'Stop'

# Inno Setup registers itself under its AppId plus "_is1".
$key = Get-UninstallRegistryKey -SoftwareName 'TapCorrect*' | Select-Object -First 1

if ($key) {
  $packageArgs = @{
    packageName    = $env:ChocolateyPackageName
    fileType       = 'exe'
    silentArgs     = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART'
    file           = ($key.UninstallString -replace '^"([^"]+)".*$', '$1')
    validExitCodes = @(0)
  }
  Uninstall-ChocolateyPackage @packageArgs
} else {
  Write-Warning "$env:ChocolateyPackageName was not found in the installed programs list. Nothing to uninstall."
}
