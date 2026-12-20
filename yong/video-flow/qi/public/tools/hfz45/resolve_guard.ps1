param([int]$WaitApi = 180)
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# 达芬奇出片前检查（10-27 提效 C3）：没开就打开；有“软件更新”等弹窗时只点“跳过 / 稍后 / Skip / Later / 以后再说”，认不出就停下发通知，不乱点；
# 最后用脚本接口确认达芬奇能接命令。退出码 0 = 可以出片；1 = 要人处理。
$ErrorActionPreference = 'Continue'
$mp = VW3 msys_python; $here = $PSScriptRoot
function Note($m, $lv = 'info') { & "$here\notify.ps1" -Title '达芬奇检查' -Msg $m -Level $lv; Write-Output $m }
if (-not (Get-Process Resolve -ErrorAction SilentlyContinue)) { Start-Process (VW3 resolve_exe); Start-Sleep 30 }
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$OK = @('跳过', '稍后', '稍后提醒我', '以后再说', '不再提醒', 'Skip', 'Later', 'Remind Me Later', 'Not Now')
$BAD = @('更新', '立即更新', '下载', 'Update', 'Download', 'Install')
$api = $false; $t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $WaitApi) {
  $p = Get-Process Resolve -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($p) {
    $root = [Windows.Automation.AutomationElement]::RootElement
    $cond = New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ProcessIdProperty, $p.Id)
    $wins = $root.FindAll([Windows.Automation.TreeScope]::Children, $cond)
    foreach ($w in $wins) {
      $title = $w.Current.Name
      if ($w.Current.NativeWindowHandle -eq [int]$p.MainWindowHandle -and $title -match ' - ') { continue }   # 主窗口（标题“DaVinci Resolve Studio - 工程名”）不翻按钮，太慢
      $btns = $w.FindAll([Windows.Automation.TreeScope]::Descendants, (New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::ControlTypeProperty, [Windows.Automation.ControlType]::Button)))
      $names = @($btns | ForEach-Object { $_.Current.Name })
      $hit = $btns | Where-Object { $OK -contains $_.Current.Name.Trim() } | Select-Object -First 1
      if ($hit) { try { $hit.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke(); Note "关掉弹窗「$title」：点了「$($hit.Current.Name)」" } catch { Note "弹窗「$title」点不动：$($_.Exception.Message)" 'error'; exit 1 } }
      elseif ($names | Where-Object { $BAD -contains $_ }) { Note "达芬奇弹窗「$title」只认出这些按钮：$($names -join '、')；没有“跳过/稍后”，停下等人处理" 'error'; exit 1 }
    }
  }
  $r = & $mp -c "import sys,os; sys.path.append(r'$(VW3 resolve_modules)'); os.environ['RESOLVE_SCRIPT_LIB']=r'$(VW3 resolve_dll)'; import DaVinciResolveScript as d; r=d.scriptapp('Resolve'); print('API_OK' if r and r.GetProjectManager() else 'API_NO')" 2>$null
  if ($r -match 'API_OK') { $api = $true; break }
  Start-Sleep 5
}
if ($api) { Write-Output 'resolve ready'; exit 0 } else { Note "达芬奇 $WaitApi 秒内没接上脚本接口（可能有弹窗挡着），停下等人处理" 'error'; exit 1 }
