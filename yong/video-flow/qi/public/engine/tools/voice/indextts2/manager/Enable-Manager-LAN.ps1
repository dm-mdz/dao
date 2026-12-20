param([string]$InterfaceAlias = 'WLAN')   # 本机联网的网卡名（有线一般是「以太网」），按本机改
$ErrorActionPreference = 'Stop'
$IndexTtsResult = Join-Path $PSScriptRoot 'firewall-result.json'
try {
    $IndexTtsPrincipal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $IndexTtsPrincipal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Administrator rights are required for this one scoped firewall rule.' }
    $IndexTtsConfig = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'manager-config.json') -Raw | ConvertFrom-Json
    $IndexTtsProfile = Get-NetConnectionProfile -InterfaceAlias $InterfaceAlias
    if ($IndexTtsProfile.NetworkCategory -ne 'Private') { throw 'WLAN must already be a trusted Private network; this script will not change its category.' }
    $IndexTtsPython = (Get-ChildItem -Path (Join-Path $IndexTtsConfig.root 'runtime\python') -Filter python.exe -Recurse -Depth 2 | Select-Object -First 1).FullName   # uv 装的 Python，版本号每台可能不同
    $IndexTtsName = 'IndexTTS2-Manager-LAN-7861'
    $IndexTtsArguments = @{Name=$IndexTtsName;DisplayName='IndexTTS2 management - LAN TCP 7861';Description='Authenticated IndexTTS manager only; private WLAN and local subnet.';Enabled='True';Direction='Inbound';Action='Allow';Profile='Private';InterfaceAlias=$InterfaceAlias;RemoteAddress='LocalSubnet';LocalAddress=$IndexTtsConfig.host;Protocol='TCP';LocalPort=[int]$IndexTtsConfig.manager_port;Program=$IndexTtsPython;EdgeTraversalPolicy='Block'}
    if (Get-NetFirewallRule -Name $IndexTtsName -ErrorAction SilentlyContinue) {
        $IndexTtsArguments.NewDisplayName=$IndexTtsArguments.DisplayName
        $IndexTtsArguments.Remove('DisplayName')
        Set-NetFirewallRule @IndexTtsArguments | Out-Null
    } else { New-NetFirewallRule @IndexTtsArguments | Out-Null }
    @{success=$true;rule_name=$IndexTtsName;port=$IndexTtsConfig.manager_port;local_address=$IndexTtsConfig.host;remote_address='LocalSubnet';profile='Private';verified_at=(Get-Date -Format o)} | ConvertTo-Json | Set-Content -LiteralPath $IndexTtsResult -Encoding UTF8
} catch {
    @{success=$false;error=$_.Exception.Message;checked_at=(Get-Date -Format o)} | ConvertTo-Json | Set-Content -LiteralPath $IndexTtsResult -Encoding UTF8
    throw
}
