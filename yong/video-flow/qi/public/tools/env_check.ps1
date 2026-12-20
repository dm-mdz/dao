# 3.0 环境自检：新电脑配好本机配置后跑一次，看这台电脑的环境搭到什么程度。用法：powershell -File env_check.ps1
# 只读检查，不安装、不改任何东西。每台电脑是独立的完整环境，按自己需要搭；
# 分级以 qi/public/config/machine.example.json 里的「必备 / 用于」为准：必备缺了报错（退出码 1），可选缺了只告警并说明影响哪个环节。
$ErrorActionPreference = 'Continue'
try { . "$PSScriptRoot\paths.ps1" } catch { Write-Output "缺  本机配置：$($_.Exception.Message)"; exit 1 }
$example = Get-Content (Join-Path (Split-Path $PSScriptRoot -Parent) 'config\machine.example.json') -Raw -Encoding utf8 | ConvertFrom-Json
$rows = @(); $script:need = 0; $script:warn = 0
function Row($item, [bool]$ok, [bool]$required, $use, $note = '') {
  $r = if ($ok) { 'OK' } elseif ($required) { $script:need++; '缺（必备）' } else { $script:warn++; '告警（可选）' }
  $script:rows += [pscustomobject]@{ 结果 = $r; 项 = $item; 用于 = $use; 说明 = $note }
}
Row "本机配置 $($script:VW3Config | Split-Path -Leaf)" $true $true '所有工具读路径'
Row 'Git' ([bool](Get-Command git -ErrorAction SilentlyContinue)) $true '拉取、提交 dao 仓库' '装 Git for Windows'
# 路径：以样例为准逐项查（本机配置里没写的也算缺）
foreach ($p in $example.paths.PSObject.Properties) {
  $k = $p.Name; $m = $p.Value; $req = [bool]$m.'必备'; $use = $m.'用于'
  $e = $script:VW3Cfg.paths.$k
  if (-not $e) { Row $k $false $req $use '本机配置里没有这一项'; continue }
  $v = $e.'值'; $vals = if ($v -is [string]) { @($v) } else { @($v.PSObject.Properties | % Value) }
  foreach ($x in $vals) {
    if (-not $x -or $x -like '<*') { Row $k $false $req $use '还没填'; continue }
    Row $k (Test-Path ($x -replace '/', '\')) $req $use $x
  }
}
# 服务：只查本机配置写的地址（不自动去连别的电脑）；都是可选，没开只提示
foreach ($s in $script:VW3Cfg.services.PSObject.Properties) {
  $u = if ($s.Value.'地址') { $s.Value.'地址' } else { $s.Value.'本机' }
  $use = $example.services.($s.Name).'用于'
  if (-not $u -or $u -like '<*') { Row "服务 $($s.Name)" $false $false $use '本机没配'; continue }
  $hp = [uri]$u; $ok = $false; try { $c = New-Object Net.Sockets.TcpClient; $ok = $c.ConnectAsync($hp.Host, $hp.Port).Wait(1500); $c.Close() } catch {}
  Row "服务 $($s.Name) $u" $ok $false $use $(if ($ok) { '' } else { '没开：用到时再启动' })
}
# 各 Python 环境的依赖（只查本机配了的）
$py = @{ gpu_python = 'torch, cv2, PIL, numpy, soundfile'; pron_python = 'funasr, parselmouth, jieba, soundfile'; msys_python = 'numpy, PIL' }
foreach ($k in $py.Keys) { $exe = try { VW3 $k } catch { '' }; if (-not $exe -or $exe -like '<*' -or -not (Test-Path $exe)) { continue }
  $r = & $exe -c "import $($py[$k]); print('ok')" 2>&1; Row "$k 依赖（$($py[$k])）" ($r -match '^ok') $false $example.paths.$k.'用于' ($r | Select-Object -Last 1) }
$ffd = try { VW3 ffmpeg_dir } catch { '' }
if ($ffd -and $ffd -notlike '<*') { $ff = Join-Path $ffd 'ffmpeg.exe'; Row 'ffmpeg.exe' (Test-Path $ff) $true '几乎所有音视频处理' $ff }
$fd = try { VW3 fonts_dir } catch { '' }
if ($fd -and $fd -notlike '<*') { foreach ($f in 'msyh.ttc', 'STZHONGS.TTF', 'Noto Sans SC Bold (TrueType).otf') { Row "字体 $f" (Test-Path (Join-Path $fd $f)) $false '字幕、关键词（默认常用中文字体）' } }
$rows | Format-Table -AutoSize -Wrap | Out-String -Width 240 | Write-Output
Write-Output ("必备缺 {0} 项，可选缺 {1} 项。" -f $script:need, $script:warn)
if ($script:need) { Write-Output '先补上「缺（必备）」的项（见 qi/public/reference/环境搭建说明.md）。' }
else { Write-Output '必备齐了，可以按 dao 走流程；「告警（可选）」的环节，这台电脑上换做法或以后再搭。' }
exit $(if ($script:need) { 1 } else { 0 })
