param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw "vswhere.exe was not found."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
if (-not $vsPath) {
    throw "Visual Studio with MSBuild was not found."
}

$msbuild = Join-Path $vsPath 'MSBuild\Current\Bin\amd64\MSBuild.exe'
if (-not (Test-Path -LiteralPath $msbuild)) {
    $msbuild = Join-Path $vsPath 'MSBuild\Current\Bin\MSBuild.exe'
}
if (-not (Test-Path -LiteralPath $msbuild)) {
    throw "MSBuild.exe was not found under $vsPath."
}

$auxProject = Join-Path $root 'AviUtl1Compat.aux2.vcxproj'
$brokerProject = Join-Path $root 'CompatBroker32.vcxproj'

& $msbuild $auxProject /m /t:Build "/p:Configuration=$Configuration;Platform=x64"
if ($LASTEXITCODE -ne 0) {
    throw "AviUtl1Compat.aux2 build failed."
}

& $msbuild $brokerProject /m /t:Build "/p:Configuration=$Configuration;Platform=Win32"
if ($LASTEXITCODE -ne 0) {
    throw "CompatBroker32 build failed."
}

$packageRoot = Join-Path $root 'package\Plugin\AviUtl1Compat'
$directories = @(
    $packageRoot,
    (Join-Path $packageRoot 'Legacy'),
    (Join-Path $packageRoot 'Legacy\Plugins'),
    (Join-Path $packageRoot 'Legacy\Script'),
    (Join-Path $packageRoot 'Legacy\Config'),
    (Join-Path $packageRoot 'Legacy\Cache'),
    (Join-Path $packageRoot 'Shim'),
    (Join-Path $packageRoot 'Tools'),
    (Join-Path $packageRoot 'Logs')
)
foreach ($dir in $directories) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
}

Copy-Item -Force -LiteralPath (Join-Path $root "bin\x64\$Configuration\AviUtl1Compat.aux2") -Destination (Join-Path $packageRoot 'AviUtl1Compat.aux2')
Copy-Item -Force -LiteralPath (Join-Path $root "bin\Win32\$Configuration\CompatBroker32.exe") -Destination (Join-Path $packageRoot 'CompatBroker32.exe')
Copy-Item -Force -LiteralPath (Join-Path $root 'config\AviUtl1Compat.ini') -Destination (Join-Path $packageRoot 'AviUtl1Compat.ini')
Copy-Item -Force -LiteralPath (Join-Path $root 'README.md') -Destination (Join-Path $packageRoot 'README.md')
Copy-Item -Force -Path (Join-Path $root 'tools\*.ps1') -Destination (Join-Path $packageRoot 'Tools')

Write-Host "Built package:"
Write-Host "  $packageRoot"
