param(
    [string]$PluginDir = (Split-Path -Parent $PSScriptRoot),
    [string]$Aui = 'lwinput.aui',
    [string]$MediaPath = ''
)

$ErrorActionPreference = 'Stop'

function Convert-ToUtf8Hex([string]$Text) {
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($Text)
    -join ($bytes | ForEach-Object { $_.ToString('x2') })
}

function Read-BrokerLine($Process, [int]$TimeoutMs) {
    $task = $Process.StandardOutput.ReadLineAsync()
    if (-not $task.Wait($TimeoutMs)) {
        throw "broker response timed out"
    }
    $task.Result
}

$broker = Join-Path $PluginDir 'CompatBroker32.exe'
$plugin = Join-Path (Join-Path $PluginDir 'Legacy\Plugins') $Aui

if (-not (Test-Path -LiteralPath $broker)) {
    throw "CompatBroker32.exe was not found: $broker"
}
if (-not (Test-Path -LiteralPath $plugin)) {
    throw "legacy input plugin was not found: $plugin"
}

Write-Host "[smoke] broker version"
& $broker --version
if ($LASTEXITCODE -ne 0) {
    throw "broker --version failed"
}

Write-Host "[smoke] probe $Aui"
$probe = & $broker --probe-input $plugin
if ($LASTEXITCODE -ne 0) {
    throw "probe failed with exit code $LASTEXITCODE"
}
$probeJson = $probe | ConvertFrom-Json
if (-not $probeJson.ok) {
    throw "probe returned ok=false"
}
Write-Host ("[smoke] registered metadata: {0}, flag={1}, config={2}" -f $probeJson.name, $probeJson.flag, $probeJson.callbacks.func_config)

if ($MediaPath -eq '') {
    Write-Host "[smoke] media path omitted; open/info smoke skipped"
    exit 0
}
if (-not (Test-Path -LiteralPath $MediaPath)) {
    throw "media file was not found: $MediaPath"
}

Write-Host "[smoke] open/info $MediaPath"
$startInfo = [System.Diagnostics.ProcessStartInfo]::new()
$startInfo.FileName = $broker
$startInfo.Arguments = '--session-input "' + ($plugin -replace '"', '\"') + '"'
$startInfo.WorkingDirectory = Split-Path -Parent $plugin
$startInfo.UseShellExecute = $false
$startInfo.RedirectStandardInput = $true
$startInfo.RedirectStandardOutput = $true
$startInfo.RedirectStandardError = $true
$startInfo.CreateNoWindow = $true

$process = [System.Diagnostics.Process]::Start($startInfo)
try {
    $ready = Read-BrokerLine $process 30000
    if (-not (($ready | ConvertFrom-Json).ok)) {
        throw "broker was not ready: $ready"
    }

    $process.StandardInput.WriteLine('OPEN ' + (Convert-ToUtf8Hex $MediaPath))
    $open = Read-BrokerLine $process 30000
    if (-not (($open | ConvertFrom-Json).ok)) {
        throw "open failed: $open"
    }

    $process.StandardInput.WriteLine('INFO')
    $info = Read-BrokerLine $process 30000
    $infoJson = $info | ConvertFrom-Json
    if (-not $infoJson.ok) {
        throw "info failed: $info"
    }
    Write-Host ("[smoke] info: flag={0}, rate={1}/{2}, frames={3}, audio_samples={4}" -f $infoJson.flag, $infoJson.rate, $infoJson.scale, $infoJson.n, $infoJson.audio_n)

    $process.StandardInput.WriteLine('CLOSE')
    $null = Read-BrokerLine $process 30000
    $process.StandardInput.WriteLine('SHUTDOWN')
    $null = Read-BrokerLine $process 30000
    if (-not $process.WaitForExit(5000)) {
        throw "broker did not exit after SHUTDOWN"
    }
} finally {
    if (-not $process.HasExited) {
        $process.Kill()
    }
    $process.Dispose()
}

Write-Host "[smoke] ok"
