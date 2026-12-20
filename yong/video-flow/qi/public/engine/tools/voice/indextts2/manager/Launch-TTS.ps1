param([string]$ListenAddress = '127.0.0.1', [int]$Port = 7860)
$ErrorActionPreference = 'Stop'
$IndexTtsRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $IndexTtsRoot 'environment.ps1')
$env:HF_HUB_OFFLINE = '1'
$env:TRANSFORMERS_OFFLINE = '1'
$env:PYTHONUNBUFFERED = '1'
$env:INDEXTTS_REFERENCE_AUDIO = Join-Path $IndexTtsRoot 'data\recordings_v1\reference.wav'
Set-Location (Join-Path $IndexTtsRoot 'trainer')
& '.\.venv\Scripts\python.exe' '..\run_webui.py' --host $ListenAddress --port $Port --is_fp16 --gpt_checkpoint (Join-Path $IndexTtsRoot 'models\user_voice_v1\gpt.pth')
exit $LASTEXITCODE
