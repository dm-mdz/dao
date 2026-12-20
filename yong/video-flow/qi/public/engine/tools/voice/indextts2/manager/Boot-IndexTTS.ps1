$ErrorActionPreference='Stop'
$ttsRoot=Split-Path -Parent $PSScriptRoot
$env:PYTHONUTF8='1'
$env:PYTHONUNBUFFERED='1'
& (Join-Path $ttsRoot 'trainer\.venv\Scripts\python.exe') (Join-Path $PSScriptRoot 'boot_start.py')
exit $LASTEXITCODE
