$ErrorActionPreference='Stop'
$ttsName='IndexTTS2-Original-Autostart'
$ttsEntry=Join-Path $PSScriptRoot 'Boot-IndexTTS.ps1'
$ttsReceipt=Join-Path $PSScriptRoot 'autostart-installation.json'
try {
    $ttsAdmin=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $ttsAdmin.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {throw 'Administrator rights are required to register a boot task.'}
    $ttsAccount="$env:COMPUTERNAME\$env:USERNAME"
    $ttsExisting=Get-ScheduledTask -TaskName $ttsName -ErrorAction SilentlyContinue
    if ($ttsExisting -and -not (($ttsExisting.Actions.Arguments -join ' ').Contains($ttsEntry))) {throw 'Task name is occupied by an unrelated action.'}
    $ttsAction=New-ScheduledTaskAction -Execute "$env:WINDIR\System32\WindowsPowerShell\v1.0\powershell.exe" -Argument ('-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "'+$ttsEntry+'"') -WorkingDirectory $PSScriptRoot
    $ttsTrigger=New-ScheduledTaskTrigger -AtStartup
    $ttsTrigger.Delay='PT30S'
    $ttsPrincipal=New-ScheduledTaskPrincipal -UserId $ttsAccount -LogonType S4U -RunLevel Limited
    $ttsSettings=New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Minutes 15) -RestartCount 2 -RestartInterval (New-TimeSpan -Minutes 1)
    Register-ScheduledTask -TaskName $ttsName -Action $ttsAction -Trigger $ttsTrigger -Principal $ttsPrincipal -Settings $ttsSettings -Description 'Start only the IndexTTS LAN manager after boot. Inference is started on demand. No Windows password is stored.' -Force | Out-Null
    Export-ScheduledTask -TaskName $ttsName | Set-Content -LiteralPath (Join-Path $PSScriptRoot 'autostart-task.xml') -Encoding Unicode
    Start-ScheduledTask -TaskName $ttsName
    [pscustomobject]@{installed_at=(Get-Date).ToString('o');success=$true;task_name=$ttsName;trigger='AtStartup + 30 seconds';account=$ttsAccount;logon_type='S4U';run_level='Limited';started_for_verification=$true} | ConvertTo-Json | Set-Content -LiteralPath $ttsReceipt -Encoding utf8
} catch {
    [pscustomobject]@{success=$false;error=$_.Exception.Message;checked_at=(Get-Date).ToString('o')} | ConvertTo-Json | Set-Content -LiteralPath $ttsReceipt -Encoding utf8
    exit 1
}
