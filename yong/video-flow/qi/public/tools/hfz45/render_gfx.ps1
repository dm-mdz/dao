param([string]$R, [string]$list = "")
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# aerender 逐个合成渲染：<R>\fx\G_v1\图形_v1.aep 里的 G_* → <R>\fx\G_v1\G_<id>_v1.mov（ProRes，30p），已存在跳过；日志 render.log
$ae = VW3 aerender
$G = "$R\fx\G_v1"; $log = "$G\render.log"; "start $(Get-Date)" | Out-File $log -Encoding utf8
# 11-03：渲之前体检本期 AE 脚本（行尾注释吞代码、括号、语法；jsx_check.py），报告 ae\jsx_check.txt，只记进 render.log 不拦渲染。改过脚本要和留底对比：jsx_check.py diff（见 qi-cards-and-charts）
try { $env:PYTHONIOENCODING = "utf-8"; & (VW3 msys_python) "$PSScriptRoot\jsx_check.py" lint "$G\ae" --out "$G\ae\jsx_check.txt" *> $null
  if ($LASTEXITCODE -eq 1) { "WARN jsx_check: AE script errors, see $G\ae\jsx_check.txt (render continues)" | Add-Content $log } else { "jsx_check exit=$LASTEXITCODE" | Add-Content $log } }
catch { "jsx_check not run: $_" | Add-Content $log }
$ev = Get-Content "$G\ae\events.json" -Raw -Encoding utf8 | ConvertFrom-Json
$ids = if ($list) { $list.Split(',') } else { $ev.PSObject.Properties.Name }
foreach ($id in $ids) { $out = "$G\G_${id}_v1.mov"; if (Test-Path $out) { "skip $id" | Add-Content $log; continue }
  & $ae -project "$G\图形_v1.aep" -comp "G_$id" -output $out -OMtemplate "高品质" -RStemplate "最佳设置" *> "$G\_aer_$id.txt"
  if (Test-Path $out) { "ok $id $(Get-Date -Format HH:mm:ss)" | Add-Content $log } else { "FAIL $id" | Add-Content $log } }
"DONE $(Get-Date)" | Add-Content $log
