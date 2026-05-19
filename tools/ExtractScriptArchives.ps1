param(
    [string[]]$SourceDirs = @(
        'E:\AviUtl2\test\AviUtl1\Script\ティム',
        'E:\AviUtl2\test\AviUtl1\Script\リッキー'
    ),
    [string]$PluginDir = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
try {
    Add-Type -AssemblyName System.Text.Encoding.CodePages
    [System.Text.Encoding]::RegisterProvider([System.Text.CodePagesEncodingProvider]::Instance)
} catch {
}

$encoding = [System.Text.Encoding]::GetEncoding(932)
$legacyRoot = Join-Path $PluginDir 'Legacy\Script'
New-Item -ItemType Directory -Force -Path $legacyRoot | Out-Null

$expandedArchives = 0
$expandedFiles = 0

foreach ($sourceDir in $SourceDirs) {
    $sourcePath = (Resolve-Path -LiteralPath $sourceDir).Path
    $leaf = Split-Path -Leaf $sourcePath
    $targetRoot = Join-Path $legacyRoot $leaf

    if ($Clean -and (Test-Path -LiteralPath $targetRoot)) {
        $resolvedLegacy = (Resolve-Path -LiteralPath $legacyRoot).Path
        $resolvedTarget = (Resolve-Path -LiteralPath $targetRoot).Path
        if (-not $resolvedTarget.StartsWith($resolvedLegacy, [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Refusing to clean outside Legacy\Script: $resolvedTarget"
        }
        Remove-Item -LiteralPath $targetRoot -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $targetRoot | Out-Null

    $archives = Get-ChildItem -LiteralPath $sourcePath -Filter '*.zip' -File | Sort-Object Name
    foreach ($archive in $archives) {
        $archiveTarget = Join-Path $targetRoot ([System.IO.Path]::GetFileNameWithoutExtension($archive.Name))
        New-Item -ItemType Directory -Force -Path $archiveTarget | Out-Null

        $zip = [System.IO.Compression.ZipFile]::Open($archive.FullName, [System.IO.Compression.ZipArchiveMode]::Read, $encoding)
        try {
            foreach ($entry in $zip.Entries) {
                if ([string]::IsNullOrEmpty($entry.Name)) {
                    continue
                }
                $relative = $entry.FullName -replace '/', '\'
                $destination = Join-Path $archiveTarget $relative
                $directory = Split-Path -Parent $destination
                if ($directory) {
                    New-Item -ItemType Directory -Force -Path $directory | Out-Null
                }
                [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination, $true)
                ++$expandedFiles
            }
        } finally {
            $zip.Dispose()
        }
        ++$expandedArchives
    }
}

$definitionExt = @('.anm', '.obj', '.cam', '.scn', '.tra')
$definitionCount = (Get-ChildItem -LiteralPath $legacyRoot -Recurse -File |
    Where-Object { $definitionExt -contains $_.Extension.ToLowerInvariant() }).Count
$dllCount = (Get-ChildItem -LiteralPath $legacyRoot -Recurse -File -Filter '*.dll').Count

[pscustomobject]@{
    PluginDir = $PluginDir
    LegacyScriptDir = $legacyRoot
    Archives = $expandedArchives
    Files = $expandedFiles
    ScriptDefinitions = $definitionCount
    Dlls = $dllCount
} | ConvertTo-Json -Depth 3
