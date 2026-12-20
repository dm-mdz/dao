param([string]$P = '', [switch]$Resolve, [switch]$Tts)
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# 开工自检（10-27 提效 C6 的「开工自检」）：一条命令看清这些在不在：磁盘、显卡占用、配音服务、CutBuddy、达芬奇。
# 用法：powershell -File preflight.ps1 [-P <工程根>] [-Resolve] [-Tts]    任何一项 FAIL 都发通知，退出码 1
[Console]::OutputEncoding = [Text.Encoding]::UTF8; $env:PYTHONUTF8 = '1'; $env:PYTHONIOENCODING = 'utf-8'
$gp = VW3 gpu_python; $here = $PSScriptRoot; $rows = @(); $bad = 0
function Row($k, $ok, $v) { $script:rows += [pscustomobject]@{项 = $k; 结果 = $(if ($ok) { 'OK' } else { 'FAIL' }); 说明 = $v }; if (-not $ok) { $script:bad++ } }
foreach ($d in 'D') { $f = [math]::Round((Get-PSDrive $d).Free / 1GB, 1); Row "磁盘 ${d}:" ($f -gt 60) "剩 $f GB（出一期约要 40 GB）" }
Row "制作库 $(VW3 library_root)" (Test-Path (VW3 library_root)) ''
$g = (& nvidia-smi --query-gpu=memory.used,memory.total --format=csv,noheader,nounits) -split ','; $apps = (& nvidia-smi --query-compute-apps=process_name,used_memory --format=csv,noheader) -join '；'
Row '显卡显存' ([int]$g[0] -lt 5000) "已用 $($g[0].Trim())/$($g[1].Trim()) MB；占用：$apps"
try { $c = Invoke-RestMethod "$(VW3Url cutbuddy_review)/api/projects" -Headers @{'X-CutBuddy-Client' = 'cutbuddy-mcp'} -TimeoutSec 5; Row 'CutBuddy 审片' $true "$(@($c).Count) 个工程" } catch { Row 'CutBuddy 审片' $false '没起来：按本机配置拉起（cutbuddy.exe --config <3.0>\qi\private\config\<电脑名>-cutbuddy-review.json）' }
if ($Tts) { try { Invoke-WebRequest "$(VW3Url tts)/" -UseBasicParsing -TimeoutSec 5 | Out-Null; Row '配音服务 7860' $true '' } catch { Row '配音服务 7860' $false '没开：用 indextts_remote.py start 启动（会占显卡，单独跑）' } }
if ($Resolve) { $o = & "$here\resolve_guard.ps1" 2>&1; Row '达芬奇' ($LASTEXITCODE -eq 0) ($o -join ' ') }
# 2026-11-09：去掉「本期总表 0.0」门禁行（用户 11-09 定；0.0 已退役）
$rows | Format-Table -AutoSize | Out-String -Width 220
if ($bad) { & "$here\notify.ps1" -Title '开工自检' -Msg "$bad 项没过：$(($rows | ? 结果 -eq 'FAIL' | % 项) -join '、')" -Level 'error'; exit 1 }
