param([string]$InterfaceAlias = 'WLAN')
$ErrorActionPreference = 'Stop'
$IndexTtsResultPath = Join-Path $PSScriptRoot 'lan_firewall_result.json'
try {
    $IndexTtsPrincipal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
    if (-not $IndexTtsPrincipal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'Run this script as administrator to create the scoped firewall rule.'
    }
    $IndexTtsProfile = Get-NetConnectionProfile -InterfaceAlias $InterfaceAlias
    if ($IndexTtsProfile.NetworkCategory -ne 'Private') {
        throw 'The selected interface must be a trusted Private network. No network category was changed.'
    }
    $IndexTtsPython = (Get-ChildItem -Path (Join-Path $PSScriptRoot 'runtime\python') -Filter python.exe -Recurse -Depth 2 | Select-Object -First 1).FullName   # uv 装的 Python，版本号每台可能不同
    if (-not (Test-Path -LiteralPath $IndexTtsPython -PathType Leaf)) { throw 'Python runtime missing.' }
    $IndexTtsRuleName = 'IndexTTS2-LocalVoice-LAN-7860'
    $IndexTtsRule = Get-NetFirewallRule -Name $IndexTtsRuleName -ErrorAction SilentlyContinue
    $IndexTtsRuleArgs = @{
        Name = $IndexTtsRuleName
        DisplayName = 'IndexTTS2 trained voice - LAN TCP 7860'
        Description = 'IndexTTS2 only; trusted Wi-Fi interface, Private profile, local subnet, TCP 7860.'
        Enabled = 'True'
        Direction = 'Inbound'
        Action = 'Allow'
        Profile = 'Private'
        InterfaceAlias = $InterfaceAlias
        RemoteAddress = 'LocalSubnet'
        Protocol = 'TCP'
        LocalPort = 7860
        Program = $IndexTtsPython
        EdgeTraversalPolicy = 'Block'
    }
    if ($IndexTtsRule) {
        $IndexTtsRuleArgs['NewDisplayName'] = $IndexTtsRuleArgs['DisplayName']
        $IndexTtsRuleArgs.Remove('DisplayName')
        Set-NetFirewallRule @IndexTtsRuleArgs | Out-Null
    }
    else { New-NetFirewallRule @IndexTtsRuleArgs | Out-Null }
    $IndexTtsResult = @{
        success = $true
        rule_name = $IndexTtsRuleName
        interface = $InterfaceAlias
        profile = 'Private'
        remote_address = 'LocalSubnet'
        protocol = 'TCP'
        local_port = 7860
        program = $IndexTtsPython
        completed_at = (Get-Date).ToString('o')
    }
    $IndexTtsResult | ConvertTo-Json | Set-Content -LiteralPath $IndexTtsResultPath -Encoding UTF8
    Write-Host 'IndexTTS LAN firewall rule is ready.'
} catch {
    @{ success = $false; error = $_.Exception.Message } | ConvertTo-Json | Set-Content -LiteralPath $IndexTtsResultPath -Encoding UTF8
    throw
}
