param([switch]$Base, [switch]$Lan)
. "$PSScriptRoot\environment.ps1"
$env:HF_HUB_OFFLINE = '1'
$env:TRANSFORMERS_OFFLINE = '1'
$env:PYTHONUNBUFFERED = '1'
try {
    $IndexTtsExisting = Invoke-WebRequest -Uri 'http://127.0.0.1:7860/config' -UseBasicParsing -TimeoutSec 2
    if ($IndexTtsExisting.StatusCode -eq 200 -and $IndexTtsExisting.Content -match 'IndexTTS Demo') {
        Write-Host 'IndexTTS is already running at http://127.0.0.1:7860 .'
        Write-Host 'To switch models or local/LAN mode, run Stop-IndexTTS2.cmd first.'
        return
    }
} catch { }
Set-Location "$PSScriptRoot\trainer"
$env:INDEXTTS_REFERENCE_AUDIO = "$PSScriptRoot\data\recordings_v1\reference.wav"
$IndexTtsListenAddress = if ($Lan) { '0.0.0.0' } else { '127.0.0.1' }
$IndexTtsLaunchArgs = @('..\run_webui.py', '--host', $IndexTtsListenAddress, '--port', '7860', '--is_fp16')
$IndexTtsSelection = "$PSScriptRoot\selected_model.json"
if (-not $Base -and (Test-Path -LiteralPath $IndexTtsSelection)) {
    $IndexTtsModel = Get-Content -LiteralPath $IndexTtsSelection -Raw | ConvertFrom-Json
    if (-not (Test-Path -LiteralPath $IndexTtsModel.checkpoint)) { throw 'Selected model is missing.' }
    $IndexTtsLaunchArgs += @('--gpt_checkpoint', $IndexTtsModel.checkpoint)
    Write-Host 'Loading your finetuned voice model.'
} else {
    Write-Host 'Loading the official IndexTTS 2.0 base model.'
}
Write-Host 'After startup, open http://127.0.0.1:7860 . Close this window to stop.'
if ($Lan) {
    Write-Host 'LAN mode: other devices use this computer Wi-Fi/Ethernet IPv4 address, port 7860.'
    try {
        Get-NetIPConfiguration -ErrorAction Stop | Where-Object {
            $_.NetAdapter.HardwareInterface -and $_.IPv4DefaultGateway
        } | ForEach-Object {
            foreach ($IndexTtsAddress in $_.IPv4Address) {
                Write-Host ('LAN address: http://{0}:7860' -f $IndexTtsAddress.IPAddress)
            }
        }
    } catch { Write-Host 'Run ipconfig to find the Wi-Fi/Ethernet IPv4 address.' }
}
& '.\.venv\Scripts\python.exe' @IndexTtsLaunchArgs
if ($LASTEXITCODE -ne 0) { throw "IndexTTS2 exited with code $LASTEXITCODE" }
