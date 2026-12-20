param([string]$Title = '出片流水线', [string]$Msg = '', [string]$Level = 'info')
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# 通知（10-27 提效 C2）：① 写一行到 notify_dir（本机配置）里的 events.txt（AI 读这个文件，不用隔几分钟去翻日志）② 弹 Windows 通知（只在出错或整条链跑完时）
$d = VW3 notify_dir; New-Item -ItemType Directory -Force $d | Out-Null
"$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')`t$Level`t$Title`t$Msg" | Add-Content "$d\events.txt" -Encoding utf8
try {
  [Windows.UI.Notifications.ToastNotificationManager, Windows.UI.Notifications, ContentType = WindowsRuntime] | Out-Null
  $x = [Windows.UI.Notifications.ToastNotificationManager]::GetTemplateContent([Windows.UI.Notifications.ToastTemplateType]::ToastText02)
  $t = $x.GetElementsByTagName('text'); $t.Item(0).AppendChild($x.CreateTextNode($Title)) | Out-Null; $t.Item(1).AppendChild($x.CreateTextNode($Msg)) | Out-Null
  $app = '{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\WindowsPowerShell\v1.0\powershell.exe'
  [Windows.UI.Notifications.ToastNotificationManager]::CreateToastNotifier($app).Show([Windows.UI.Notifications.ToastNotification]::new($x))
} catch { }
