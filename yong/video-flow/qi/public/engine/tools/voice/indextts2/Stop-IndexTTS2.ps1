$ErrorActionPreference = 'Stop'
$IndexTtsPidFile = "$PSScriptRoot\webui_process.json"
if (-not (Test-Path -LiteralPath $IndexTtsPidFile)) { Write-Host 'No recorded IndexTTS process.'; return }
$IndexTtsRecord = Get-Content -LiteralPath $IndexTtsPidFile -Raw | ConvertFrom-Json
$IndexTtsProcess = Get-Process -Id $IndexTtsRecord.pid -ErrorAction SilentlyContinue
if (-not $IndexTtsProcess) { Write-Host 'IndexTTS is already stopped.'; return }
$IndexTtsStarted = ([DateTimeOffset]$IndexTtsProcess.StartTime.ToUniversalTime()).ToUnixTimeMilliseconds() / 1000.0
$IndexTtsRuntimePrefix = "$PSScriptRoot\runtime\python\"
# uv exposes a versionless directory alias; Windows and psutil may report
# different spellings of that path. PID + creation time identify this process.
$IndexTtsOwnedRuntime = $IndexTtsProcess.Path.StartsWith($IndexTtsRuntimePrefix, [StringComparison]::OrdinalIgnoreCase)
if ([Math]::Abs($IndexTtsStarted - $IndexTtsRecord.create_time) -gt 0.01 -or -not $IndexTtsOwnedRuntime) {
    throw 'Process identity changed; refusing to stop an unrelated process.'
}
# The identity guard above limits this to our recorded service. Avoid an
# interactive ownership prompt when this script runs from a hidden launcher.
Stop-Process -Id $IndexTtsProcess.Id -Force
Write-Host 'IndexTTS stopped. GPU memory will be released.'
