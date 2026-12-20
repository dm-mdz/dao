$ErrorActionPreference = 'Stop'
$IndexTtsManagerConfig = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'manager-config.json') -Raw | ConvertFrom-Json
$IndexTtsPort = [int]$IndexTtsManagerConfig.manager_port
$IndexTtsListeners = @(netstat -ano -p tcp | Select-String (':'+$IndexTtsPort+'\s+\S+\s+LISTENING\s+\d+'))
if ($IndexTtsListeners.Count -gt 0) {
    Write-Host ('Port '+$IndexTtsPort+' already has a listener; no second manager started.')
    return
}
$IndexTtsRoot = Split-Path -Parent $PSScriptRoot
$env:PYTHONUTF8='1'
$env:PYTHONUNBUFFERED='1'
$IndexTtsStamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$IndexTtsManagerProcess = Start-Process -FilePath (Join-Path $IndexTtsRoot 'trainer\.venv\Scripts\python.exe') -ArgumentList @('-B','-u',(Join-Path $PSScriptRoot 'indextts_manager.py')) -WorkingDirectory $PSScriptRoot -WindowStyle Hidden -RedirectStandardOutput (Join-Path $PSScriptRoot ('manager-'+$IndexTtsStamp+'.stdout.log')) -RedirectStandardError (Join-Path $PSScriptRoot ('manager-'+$IndexTtsStamp+'.stderr.log')) -PassThru
Write-Host ('Manager launcher PID: '+$IndexTtsManagerProcess.Id)
Write-Host ('Open http://'+$IndexTtsManagerConfig.host+':'+$IndexTtsPort+'/')
