param(
    [string]$PluginDir = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
)

$ErrorActionPreference = 'Stop'

$pluginDir = (Resolve-Path -LiteralPath $PluginDir).Path
$auxPath = Join-Path $pluginDir 'AviUtl1Compat.aux2'
$brokerPath = Join-Path $pluginDir 'CompatBroker32.exe'
$legacyScriptDir = Join-Path $pluginDir 'Legacy\Script'
$logsDir = Join-Path $pluginDir 'Logs'
$syncPath = Join-Path $logsDir 'script_sync.json'

if (-not (Test-Path -LiteralPath $auxPath)) { throw "AviUtl1Compat.aux2 was not found: $auxPath" }
if (-not (Test-Path -LiteralPath $brokerPath)) { throw "CompatBroker32.exe was not found: $brokerPath" }
if (-not (Test-Path -LiteralPath $legacyScriptDir)) { throw "Legacy script dir was not found: $legacyScriptDir" }

if (-not ([System.Management.Automation.PSTypeName]'NativePlugin').Type) {
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class NativePlugin {
    [DllImport("kernel32.dll", SetLastError=true, CharSet=CharSet.Unicode)]
    public static extern IntPtr LoadLibraryW(string lpFileName);

    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern IntPtr GetProcAddress(IntPtr hModule, string lpProcName);

    [DllImport("kernel32.dll", SetLastError=true)]
    public static extern bool FreeLibrary(IntPtr hModule);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate UInt32 RequiredVersionDelegate();

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    [return: MarshalAs(UnmanagedType.I1)]
    public delegate bool InitializePluginDelegate(UInt32 version);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void RegisterPluginDelegate(IntPtr host);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    public delegate void UninitializePluginDelegate();
}
'@
}

function Get-ExportDelegate {
    param(
        [IntPtr]$Module,
        [string]$Name,
        [Type]$DelegateType
    )
    $proc = [NativePlugin]::GetProcAddress($Module, $Name)
    if ($proc -eq [IntPtr]::Zero) {
        throw "Export '$Name' was not found."
    }
    [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer($proc, $DelegateType)
}

$module = [NativePlugin]::LoadLibraryW($auxPath)
if ($module -eq [IntPtr]::Zero) {
    throw "LoadLibraryW failed for $auxPath"
}

try {
    $requiredVersion = Get-ExportDelegate $module 'RequiredVersion' ([NativePlugin+RequiredVersionDelegate])
    $initialize = Get-ExportDelegate $module 'InitializePlugin' ([NativePlugin+InitializePluginDelegate])
    $register = Get-ExportDelegate $module 'RegisterPlugin' ([NativePlugin+RegisterPluginDelegate])
    $uninitialize = Get-ExportDelegate $module 'UninitializePlugin' ([NativePlugin+UninitializePluginDelegate])

    $version = $requiredVersion.Invoke()
    if (-not $initialize.Invoke($version)) {
        throw "InitializePlugin returned false."
    }
    $register.Invoke([IntPtr]::Zero)
    $uninitialize.Invoke()
} finally {
    [void][NativePlugin]::FreeLibrary($module)
}

if (-not (Test-Path -LiteralPath $syncPath)) {
    throw "script_sync.json was not generated: $syncPath"
}

$sync = Get-Content -LiteralPath $syncPath -Raw -Encoding UTF8 | ConvertFrom-Json
$definitionExt = @('.anm', '.obj', '.cam', '.scn', '.tra', '.anm2', '.obj2', '.cam2', '.scn2', '.tra2')
$sourceDefinitions = Get-ChildItem -LiteralPath (Join-Path $legacyScriptDir 'ティム'), (Join-Path $legacyScriptDir 'リッキー') -Recurse -File |
    Where-Object { $definitionExt -contains $_.Extension.ToLowerInvariant() }
$sourceDlls = Get-ChildItem -LiteralPath (Join-Path $legacyScriptDir 'ティム'), (Join-Path $legacyScriptDir 'リッキー') -Recurse -File -Filter '*.dll' |
    Where-Object { $_.Name -notin @('lua51.dll', 'VCOMP90.DLL') }

$failed = @($sync.files | Where-Object { -not $_.ok })
if ($failed.Count -ne 0) {
    throw "Script sync contains failed entries: $($failed.Count)"
}

$syncedDefinitions = @($sync.files | Where-Object {
    $_.type -eq 'definition' -and
    ($_.source.IndexOf('\ティム\', [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
     $_.source.IndexOf('\リッキー\', [StringComparison]::OrdinalIgnoreCase) -ge 0)
})
if ($syncedDefinitions.Count -ne $sourceDefinitions.Count) {
    throw "Definition sync count mismatch. expected=$($sourceDefinitions.Count) actual=$($syncedDefinitions.Count)"
}

$dllWrappers = @($sync.files | Where-Object { $_.type -eq 'lua_module_dll_wrapper' })
$sourceDllStems = @($sourceDlls | ForEach-Object { [System.IO.Path]::GetFileNameWithoutExtension($_.Name) } | Sort-Object -Unique)
$wrapperTargets = @($dllWrappers | ForEach-Object { [System.IO.Path]::GetFileNameWithoutExtension($_.target) } | Sort-Object -Unique)
$missingWrappers = @($sourceDllStems | Where-Object { $wrapperTargets -notcontains $_ })
if ($missingWrappers.Count -ne 0) {
    throw "Missing DLL Lua wrappers: $($missingWrappers -join ', ')"
}

$scriptRoot = Split-Path -Parent (Split-Path -Parent $pluginDir)
$targetDir = Join-Path $scriptRoot 'Script\AviUtl1Compat'
if (-not (Test-Path -LiteralPath $targetDir)) {
    throw "Synced script target dir was not found: $targetDir"
}

$generatedDefinitions = Get-ChildItem -LiteralPath $targetDir -Recurse -File |
    Where-Object { @('.anm2', '.obj2', '.cam2', '.scn2', '.tra2') -contains $_.Extension.ToLowerInvariant() }
if ($generatedDefinitions.Count -lt $sourceDefinitions.Count) {
    throw "Generated definition file count is too small. expected>=$($sourceDefinitions.Count) actual=$($generatedDefinitions.Count)"
}

$effectKeys = New-Object System.Collections.Generic.List[string]
foreach ($definition in $generatedDefinitions) {
    $text = Get-Content -LiteralPath $definition.FullName -Raw -Encoding UTF8
    $sectionMatches = [regex]::Matches($text, '(?m)^@([^\r\n]+)')
    if ($sectionMatches.Count -gt 0) {
        foreach ($match in $sectionMatches) {
            [void]$effectKeys.Add($match.Groups[1].Value)
        }
    } else {
        $stem = [System.IO.Path]::GetFileNameWithoutExtension($definition.Name)
        if ($stem.StartsWith('@')) {
            $stem = $stem.Substring(1)
        }
        [void]$effectKeys.Add($stem)
    }
}
$duplicateKeys = @($effectKeys | Group-Object | Where-Object { $_.Count -gt 1 } | Select-Object -ExpandProperty Name)
if ($duplicateKeys.Count -ne 0) {
    throw "Duplicate generated effect keys: $($duplicateKeys -join ', ')"
}

$requires = @($generatedDefinitions | ForEach-Object {
    $text = Get-Content -LiteralPath $_.FullName -Raw -Encoding UTF8
    foreach ($match in [regex]::Matches($text, 'require\("([^"]+)"\)')) {
        $match.Groups[1].Value
    }
} | Sort-Object -Unique)
$generatedModules = @(Get-ChildItem -LiteralPath $targetDir -File -Filter '*.lua' |
    ForEach-Object { [System.IO.Path]::GetFileNameWithoutExtension($_.Name) } |
    Sort-Object -Unique)
$allowedMissingRequires = @('extbuffer', 'rikky_module')
$missingRequires = @($requires | Where-Object { $generatedModules -notcontains $_ })
$unexpectedMissingRequires = @($missingRequires | Where-Object { $allowedMissingRequires -notcontains $_ })
if ($unexpectedMissingRequires.Count -ne 0) {
    throw "Generated scripts require missing modules: $($unexpectedMissingRequires -join ', ')"
}

$brokerVersion = & $brokerPath --version
if ($LASTEXITCODE -ne 0) {
    throw "CompatBroker32 --version failed."
}

[pscustomobject]@{
    PluginDir = $pluginDir
    SourceDefinitions = $sourceDefinitions.Count
    SourceDlls = $sourceDlls.Count
    UniqueDllWrappers = $wrapperTargets.Count
    SyncedDefinitions = $syncedDefinitions.Count
    GeneratedDefinitions = $generatedDefinitions.Count
    GeneratedEffectKeys = $effectKeys.Count
    RequiredModules = $requires.Count
    MissingRequiresAllowed = ($missingRequires -join ', ')
    FailedEntries = $failed.Count
    BrokerVersion = ($brokerVersion -join "`n").Trim()
} | ConvertTo-Json -Depth 3
