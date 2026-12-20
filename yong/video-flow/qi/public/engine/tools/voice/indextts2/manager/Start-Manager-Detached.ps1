$ErrorActionPreference = 'Stop'
# WMI starts the helper outside the invoking terminal's process tree / job.
# There is no schedule, auto-start trigger, or additional system privilege.
$IndexTtsStartup = New-CimInstance -ClassName Win32_ProcessStartup -ClientOnly -Property @{ShowWindow=[uint16]0}
$IndexTtsCommand = 'powershell.exe -NoProfile -ExecutionPolicy Bypass -File "'+(Join-Path $PSScriptRoot 'Start-Manager.ps1')+'"'
$IndexTtsCreated = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{CommandLine=$IndexTtsCommand;CurrentDirectory=$PSScriptRoot;ProcessStartupInformation=$IndexTtsStartup}
if ($IndexTtsCreated.ReturnValue -ne 0) { throw ('Independent launch failed with Windows code '+$IndexTtsCreated.ReturnValue) }
Write-Host ('Independent launch helper PID: '+$IndexTtsCreated.ProcessId)
