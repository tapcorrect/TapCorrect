<#
.SYNOPSIS
    Builds the "atlaskit" typing-test page: Atlassian's comment editor (the
    one in Jira and Confluence comments) bundled into build\atlaskit\
    atlaskit.js and atlaskit.css, so the test needs no network.

.DESCRIPTION
    Installs the pinned packages of package-lock.json into build\atlaskit-src
    (install scripts off) and bundles entry.js with esbuild (bundle.js). Two packages the
    editor names are private to Atlassian and not on the public registry;
    package.json points them at empty stand-ins (stub\, relay-stub\).
    Needs Node.js with npm. Used by: scripts\e2e_typing.ps1 -Field atlaskit.
#>
$ErrorActionPreference = "Stop"
$here = $PSScriptRoot
$repoRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))
$work = Join-Path $repoRoot "build\atlaskit-src"
$out = Join-Path $repoRoot "build\atlaskit"

New-Item -ItemType Directory -Force -Path $work, $out | Out-Null
foreach ($item in @("package.json", "package-lock.json", "entry.js", "bundle.js", "stub", "relay-stub")) {
    Copy-Item -LiteralPath (Join-Path $here $item) -Destination $work -Recurse -Force
}

Push-Location $work
try {
    # "install", not "ci": one optional package of the editor is private
    # too, and "ci" refuses a lock file without it. The lock still pins
    # every version.
    & npm install --ignore-scripts --no-audit --no-fund --loglevel=error
    if ($LASTEXITCODE -ne 0) { throw "npm install failed." }
    & node bundle.js $out
    if ($LASTEXITCODE -ne 0) { throw "esbuild failed." }
} finally {
    Pop-Location
}
Get-ChildItem $out -Filter "atlaskit.*" | ForEach-Object { "{0}  {1:N0} bytes" -f $_.FullName, $_.Length }
