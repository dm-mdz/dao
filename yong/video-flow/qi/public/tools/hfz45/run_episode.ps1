param(
  [Parameter(Mandatory)][string]$P,          # 工程根，如 <video_root>/视频制作库/<频道>/各期工程/<期次目录>
  [string]$Ver = 'v3',                       # 内部版本
  [string]$Deliv = '',                       # 交付文件名，如 EP006_整片_v1.2.mp4（不给就不出交付 mp4）
  [string]$From = 'narr', [string]$To = 'sheets',   # 从哪步跑到哪步（见下面 $STEPS）
  [string]$C1 = '',                          # 对拍用的 c1 音乐文件（不给就在本期和 005 的 source\music 里找 jy_c1_*）
  [switch]$NoBeat,                           # 不对拍（只跑旁白，不挪停顿）
  [string]$Base = '',                        # audfast 用：上一版交付 mp4（取它的画面）
  [string]$Board = '',                       # 本轮评审台看板（关口会核对本阶段条目的证据）；不给就不核评审台
  [switch]$WarnOnly,                         # 关口只提示不拦：只能由用户决定开，开了会写进关口报告和本次问题清单
  [string]$Project = ''                      # 达芬奇工程名。不给就读本期 production\resolve_project.txt；还没有就用工程文件夹名，并写进这个文件（同编号的另一个文件夹不会撞名）
)
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# 通用出片链（10-27 提效 C1）：一期一条命令，按步骤开关、断点续跑；每步写开始/结束时间；整条跑完通知。
# 出错按严重程度分（用户 10-28：不要一刀切）：后面步骤离不开的（旁白、剪辑表、图形、取源、补帧、关键词字幕、混音、分轨、时间线、渲染、转交付）失败就停；
#   不影响出片的（对拍、读音转写检查、画面带字检查、字幕检查查出错、二级调色、qa 某项没跑成、漏光桥接、抽帧）记下接着做，跑完写 tmp\run_issues_<ver>.md，逐条判断后再定能不能送审。
# 步骤：narr beat asr events edl gfxrender gfxpad fetch conform ocr kwsub subcheck aud stems xml sec dv post bridges pass2 sheets
#   events = 跑本期 production\scripts\events*.py 生成图形事件；gfxrender = aerender 渲图形（AE 工程要先在交互 AE 里建好，见 qi-cards-and-charts；没有就停下，建好后 -From gfxrender 续跑）
#   pass2 = 桥接后重跑 aud → stems → xml → sec → dv → post（第二次出片）
#   audfast = 只改了声音（读音、音量、音效）的快速返工：重跑 aud → stems，5 条分轨直接相加，套回上一版成片的画面（画面不重编码），约 3 分钟。
#             先核对旁白每段起止、总长、句间停顿挪动和上次整片出片时一样（容差 1 帧），不一样就停下，改走整片重出。
#             依据：007 v1.2 实测达芬奇母版声音 = 5 条分轨相加（残差 −89 dB）。用法：-From audfast -To audfast -Deliv <新文件名> -Base <上一版 mp4>
# 阶段关口（2026-10-29 质量门禁 v2）：步骤按势的阶段分——S5 = narr beat asr events；S6 = edl；S7 = gfxrender … pass2；S8 = sheets 之后在 CutBuddy。
#   跑到阶段末尾调 stage_gate.py 审本阶段产出（期望来自 production\本期决定.json），不通过就停：查原因 → 在出问题的地方改 → 整个关口重查。
#   从后面的阶段开跑（-From gfxrender 等），先确认前面阶段的关口已通过。报告在 production\核对\关口_<阶段>_<版本>.md。
# 用法：powershell -File run_episode.ps1 -P <工程根> -Ver v3 -Deliv EP006_整片_v1.2.mp4 [-From kwsub] [-To post]
$ErrorActionPreference = 'Continue'; $env:PYTHONUTF8 = '1'; $env:PYTHONIOENCODING = 'utf-8'; $env:OPENCV_LOG_LEVEL = 'ERROR'; $env:VW3_TOOLS = Split-Path $PSScriptRoot -Parent  # cv2 5.0 的 dnn 提示会被 PowerShell 当成错误刷屏
$T = $PSScriptRoot; $gp = VW3 gpu_python; $mp = VW3 msys_python; $pp = VW3 pron_python
$R = $P.TrimEnd('\'); $V = "$R\review\v1"; $log = "$R\tmp\run_episode_$Ver.txt"; New-Item -ItemType Directory -Force "$R\tmp", "$R\tmp\_to_delete", "$R\deliver\_to_delete" | Out-Null
$num = [int](([regex]'_(\d{3})_').Match((Split-Path $R -Leaf)).Groups[1].Value); $tag = '{0:000}' -f $num
$RP = "$R\production\resolve_project.txt"   # 2026-10-28：工程名不再按编号拼（Codex 测试 F02：同编号的另一个文件夹会打开原工程）
if ($Project) { $NAME = $Project } elseif (Test-Path $RP) { $NAME = (Get-Content $RP -Raw -Encoding utf8).Trim() } else { $NAME = Split-Path $R -Leaf }
if (-not (Test-Path $RP)) { Set-Content $RP $NAME -Encoding utf8 } elseif ((Get-Content $RP -Raw -Encoding utf8).Trim() -ne $NAME) { throw "本期记录的达芬奇工程是 $((Get-Content $RP -Raw).Trim())，和 -Project $NAME 不一致：确认后改 $RP 再跑" }
$TLN = "${NAME}_$Ver"; $OUTN = "FULL$num${Ver}_mix"; $STEMS = "stems_final_$Ver"
$AUD = (Get-ChildItem "$R\production\scripts\aud*.py" | Select-Object -First 1).FullName
$PICKS = (Get-ChildItem "$R\production\picks*.json" | ? Name -notmatch '_v1|原' | Select-Object -First 1).FullName
$colKey = if ($env:DAO_COLUMN_KEY) { $env:DAO_COLUMN_KEY } elseif ($script:VW3Cfg.paths.column_assets.'值'.PSObject.Properties) { ($script:VW3Cfg.paths.column_assets.'值'.PSObject.Properties | Select-Object -First 1).Name } else { 'example-column' }
if (-not $C1) { $C1 = (Get-ChildItem "$R\source\music\jy_c1_*", "$(VW3 column_assets $colKey)\配乐\jy_c1_*" -ErrorAction SilentlyContinue | Select-Object -First 1).FullName }
$STEPS = 'narr', 'beat', 'asr', 'events', 'edl', 'gfxrender', 'gfxpad', 'fetch', 'conform', 'ocr', 'kwsub', 'subcheck', 'hints', 'aud', 'stems', 'xml', 'sec', 'dv', 'post', 'bridges', 'pass2', 'sheets', 'audfast'
$i0 = $STEPS.IndexOf($From); $i1 = $STEPS.IndexOf($To); if ($i0 -lt 0 -or $i1 -lt 0) { throw "步骤名不对：$From / $To" }
function L($m) { "$m $(Get-Date)" | Add-Content $log -Encoding utf8 }
function Fail($m) { L "FAIL $m"; & "$T\notify.ps1" -Title "出片链停了：$tag $Ver" -Msg $m -Level 'error'; exit 1 }
function Py($exe, [string[]]$a, $what) { & $exe @a *>> $log; if ($LASTEXITCODE -ne 0) { Fail "$what 退出码 $LASTEXITCODE（看 $log）" } }
$script:issues = @(); function Warn($m) { L "WARN $m"; $script:issues += $m }
function Gate($st) {   # 阶段关口：审本阶段产出，不是查表格在不在
  $ga = @("$T\..\stage_gate.py", $R, $st, $Ver, '--tag', $tag); if ($Board) { $ga += @('--board', $Board) }; if ($WarnOnly) { $ga += '--warn-only' }
  & $gp @ga *>> $log; $gc = $LASTEXITCODE
  if ($WarnOnly) { Warn "关口 $st 用了 -WarnOnly（只提示不拦，用户决定）：看 production\核对\关口_${st}_$Ver.md" }
  elseif ($gc) { Fail "关口 $st 不通过：看 production\核对\关口_${st}_$Ver.md，查原因、改、整关口重查后再从下一阶段续跑" }
  L "关口 $st 通过" }
function PyW($exe, [string[]]$a, $what) { & $exe @a *>> $log; if ($LASTEXITCODE -ne 0) { Warn "$what 退出码 $LASTEXITCODE（记下接着做）"; return $false }; return $true }
$script:noBridge = $false
function Stash($f, $why) { if (Test-Path $f) { $d = if ($f -like "$R\deliver\*") { "$R\deliver\_to_delete" } else { "$R\tmp\_to_delete" }; Move-Item $f "$d\$([IO.Path]::GetFileNameWithoutExtension($f))_$(Get-Date -Format MMdd_HHmm)$([IO.Path]::GetExtension($f))" -Force } }
function Render($deliv) {
  & "$T\resolve_guard.ps1" *>> $log; if ($LASTEXITCODE -ne 0) { Fail '达芬奇没准备好（见通知）' }
  Stash "$R\tmp\$OUTN.mov"; if ($deliv) { Stash "$R\deliver\$deliv" }
  Py $mp @("$T\dv_build.py", $R, $Ver, $NAME, $TLN, $OUTN, $STEMS) 'dv_build'
  if (-not (Test-Path "$R\tmp\$OUTN.mov")) { Fail '达芬奇没出母版' }
  $sl = "$R\tmp\sec_lost_$Ver.txt"; if ((Test-Path $sl) -and (Get-Content $sl -Raw -Encoding utf8)) { Warn "有镜头的二级 LUT 没套上、退回了 look_v2（见 $sl）" }
  if ($deliv) { & "$T\post.ps1" -P $R -VER $Ver -OUTN $OUTN -STEMS $STEMS -DELIV $deliv; $pc = $LASTEXITCODE
                if ($pc -eq 2) { Warn "qa 有工具没跑成（交付 mp4 已出，补跑见 tmp\post_$Ver.log）" } elseif ($pc -ne 0 -or -not (Test-Path "$R\deliver\$deliv")) { Fail "post 失败（转码，看 tmp\post_$Ver.log）" }
                Copy-Item "$V\narr_timing_$Ver.json" "$V\narr_timing_${Ver}_出片时.json" -Force }   # audfast 用它核对旁白时间没变
}
"start $(Get-Date)  steps $From..$To  $NAME $TLN $OUTN  aud=$(Split-Path $AUD -Leaf) picks=$(Split-Path $PICKS -Leaf)" | Add-Content $log -Encoding utf8
& "$T\preflight.ps1" -P $R *>> $log; $pf = $LASTEXITCODE
# 2026-11-09：去掉开跑前的本期总表 0.0 门禁（用户 11-09 定；0.0 已退役）。自检其他项照旧只记下接着做
if ($pf) { Warn '开工自检有项没过（显存占用、CutBuddy 没开等，见本次日志开头的表）：不影响后面步骤就接着做' }
$GATES = [ordered]@{ 'events' = 'S5'; 'edl' = 'S6'; 'pass2' = 'S7' }   # 这一步跑完就到阶段末尾
foreach ($k in $GATES.Keys) { if ($i0 -gt $STEPS.IndexOf($k) -and $From -ne 'audfast') { Gate $GATES[$k] } }   # 从后面阶段开跑：前面的关口先得是通过的
$script:brCleared = $false
# 2026-11-03（008 v1.3）：第一次出片（桥接之前的 aud/stems/xml）不带桥接。原来从中间步骤重跑时 aud、xmlgrade 会读上一次留下的 pkg_<ver>\bridges.json，
#   片子带着旧闪白去量切点亮度跳 → bridges 判 0 处、桥接全丢。现在第一次走到 aud/stems/xml 时，把旧清单挪进 tmp\_to_delete、写空清单；pass2 和 audfast 照常读 bridges 步新写的清单。
function ClearBridges { if ($script:brCleared) { return }; $script:brCleared = $true; $bj = "$R\pkg_$Ver\bridges.json"
  if (Test-Path $bj) { $old = Get-Content $bj -Raw -Encoding utf8; if ($old.Trim() -notin '[]', '') { Stash $bj; L "旧 bridges.json 已挪进 tmp\_to_delete（第一次出片不带桥接）" } }
  New-Item -ItemType Directory -Force "$R\pkg_$Ver" | Out-Null; [IO.File]::WriteAllText($bj, '[]', (New-Object Text.UTF8Encoding $false))
  $fj = "$R\pkg_$Ver\focus.json"; if (Test-Path $fj) { Stash $fj; L "旧 focus.json 已挪进 tmp\_to_delete（第一次出片不带焦点虚实衔接）" } }
for ($i = $i0; $i -le $i1; $i++) {
  $s = $STEPS[$i]; L "> $s"
  if ($s -in 'aud', 'stems', 'xml') { ClearBridges }
  switch ($s) {
    'narr'     { Py $gp @("$T\narr.py", "$V\narr_cfg_$Ver.json") 'narr' }
    'beat'     { if (-not $NoBeat -and $C1) { Py $gp @($AUD, $R, $Ver) 'aud(对拍前)'; Copy-Item "$V\narration_$Ver.wav" "$R\tmp\narration_${Ver}_对拍前.wav" -Force
                   Copy-Item "$V\narr_cfg_$Ver.json" "$R\tmp\narr_cfg_${Ver}_对拍前.json" -Force   # 对拍失败时恢复
                   & $pp -X utf8 "$T\asr.py" $V $Ver "$R\drafts\读音\tts_lines.json" *> "$V\asr_${Ver}_对拍前.log"   # 对拍前先转写一次，对拍后对比（Codex 测试 F16：对拍后转写异常变多）
                   if ($LASTEXITCODE -eq 0) { Copy-Item "$V\check_$Ver.json" "$V\check_${Ver}_对拍前.json" -Force } else { Warn '对拍前的转写没跑成，对拍后无法对比内容' }
                   $env:BEAT_CFG = "$V\narr_cfg_$Ver.json"; $ok = PyW $gp @("$T\beat.py", $R, $Ver, 'c1', $C1) 'beat'; Remove-Item Env:BEAT_CFG
                   if (-not $ok) { Copy-Item "$R\tmp\narr_cfg_${Ver}_对拍前.json" "$V\narr_cfg_$Ver.json" -Force; Warn '对拍没做成：已恢复对拍前的旁白配置，用不对拍的旁白接着做' }
                   Py $gp @("$T\narr.py", "$V\narr_cfg_$Ver.json") 'narr(对拍后)'
                   if ($ok) { $env:BEAT_DRY = '1'; if (PyW $gp @("$T\beat.py", $R, $Ver, 'c1', $C1) 'beat 实测') { Copy-Item "$V\beatplan_${Ver}_dry.json" "$V\beatplan_${Ver}_dry_对拍后实测.json" -Force }; Remove-Item Env:BEAT_DRY } } }
    'asr'      { & $pp -X utf8 "$T\asr.py" $V $Ver "$R\drafts\读音\tts_lines.json" *> "$V\asr_$Ver.log"; if ($LASTEXITCODE) { Warn "读音转写检查没跑成（看 review\v1\asr_$Ver.log），送审前要补" }
                 elseif (Test-Path "$V\check_${Ver}_对拍前.json") { $cmp = & $gp -c "import json,sys;a=json.load(open(sys.argv[1],encoding='utf-8'));b=json.load(open(sys.argv[2],encoding='utf-8'));print(len(a.get('P',[])),len(b.get('P',[])))" "$V\check_${Ver}_对拍前.json" "$V\check_$Ver.json"
                   $n0, $n1 = "$cmp".Split(' '); L "对拍前后转写异常 $n0 → $n1"; if ([int]$n1 -gt [int]$n0) { Warn "对拍后转写异常从 $n0 处增加到 $n1 处：先听新增的那几段，确认是对拍切坏了还是转写本身不稳；要撤回对拍，用 tmp\narr_cfg_${Ver}_对拍前.json 换回去后从 narr 重跑" } } }
    'events'   { $ev = Get-ChildItem "$R\production\scripts\events*.py" -ErrorAction SilentlyContinue | Select-Object -First 1; if (-not $ev) { Fail '本期没有 production\scripts\events*.py（从 templates\events_template.py 按本期设计改）' }; Py $gp @($ev.FullName, $R, $Ver) 'events' }
    'edl'      { Py $gp @("$T\edl.py", $R, $Ver, $PICKS, (VW3 videos_index)) 'edl' }
    'gfxrender' { if (-not (Test-Path "$R\fx\G_v1\图形_v1.aep")) { Fail '还没有 AE 图形工程 fx\G_v1\图形_v1.aep：先在交互 AE 里建（qi-cards-and-charts），再 -From gfxrender 续跑' }
                  & "$T\render_gfx.ps1" -R $R *>> $log; $bad = Select-String -Path "$R\fx\G_v1\render.log" -Pattern '^FAIL' -ErrorAction SilentlyContinue; if ($bad) { Fail "图形渲染失败：$(@($bad).Count) 个（看 fx\G_v1\render.log）" } }
    'gfxpad'   { Py $gp @("$T\gfxpad.py", $R) 'gfxpad' }
    'fetch'    { Py $mp @("$T\fetch_src.py", $R, $Ver) 'fetch_src' }
    'conform'  { & $gp "$T\conform.py" $R $Ver *>> "$R\tmp\conform_${Ver}_out.log"; if ($LASTEXITCODE) { Fail 'conform（看 tmp\conform_*_out.log）' } }
    'ocr'      { $new = Get-ChildItem "$R\source\conform\B_*.mov" | ? { $_.LastWriteTime -gt (Get-Date).AddHours(-6) } | % Name; if ($new) { & $gp "$T\ocr.py" $R @new *>> "$R\tmp\ocr_$Ver.log"; if ($LASTEXITCODE) { Warn "画面带字检查没跑成（看 tmp\ocr_$Ver.log）" } }; L "ocr 新镜头 $(@($new).Count) 个：要看 tmp\ocr_$Ver.log 的命中，逐条写结论" }
    'kwsub'    { $env:KW_LAYOUT = 'C'; $env:SUB_FORCE = '1'; Py $gp @("$T\kwsub.py", $R, $Ver) 'kwsub'; Remove-Item Env:KW_LAYOUT, Env:SUB_FORCE }
    'subcheck' { & $gp "$T\subcheck.py" $R $Ver *>> $log; if ($LASTEXITCODE) { Warn "字幕检查查出错（看 review\v1\subcheck_$Ver.json）：接着出片，送审前要改" } }
    'hints'    { [void](PyW $gp @("$T\refhints.py", $R, $Ver) 'refhints') }   # 参考提示：不停、不算问题，附在 run_issues 后面逐条写理由
    'aud'      { Py $gp @($AUD, $R, $Ver) 'aud' }
    'stems'    { Py $gp @("$T\stems_final.py", $R, "stems_$Ver", $STEMS) 'stems_final' }
    'xml'      { Py $gp @("$T\xmlgrade.py", $R, $Ver, $TLN) 'xmlgrade' }
    'sec'      { if (-not (PyW $gp @("$T\sec_shots.py", $R, $Ver, "sec_$tag") 'sec_shots')) { Stash "$V\sec_$Ver.json"; Warn '二级调色没做成：本次全片只用一级 + 风格 LUT' } }
    'dv'       { Render '' }
    'post'     { if ($Deliv) { $d1 = $Deliv -replace '\.mp4$', '_桥接前.mp4'; & "$T\post.ps1" -P $R -VER $Ver -OUTN $OUTN -STEMS $STEMS -DELIV $d1; $pc = $LASTEXITCODE; if ($pc -eq 2) { Warn "qa 有工具没跑成（桥接前版本），看 tmp\post_$Ver.log" } elseif ($pc -ne 0) { Fail "post 失败（看 tmp\post_$Ver.log）" }
                   if (Test-Path "$R\tmp\qa_$Ver\continuity.json") { Copy-Item "$R\tmp\qa_$Ver\continuity.json" "$R\tmp\continuity_${Ver}a.json" -Force } else { $script:noBridge = $true; Warn '没有切点检查结果，漏光桥接做不了' } } }
    'bridges'  { if (-not $script:noBridge) { if (-not (PyW $gp @("$T\bridges.py", $R, $Ver, "$R\tmp\continuity_${Ver}a.json") 'bridges')) { $script:noBridge = $true } } }
    'pass2'    { if ($script:noBridge -and $Deliv) { $d1 = "$R\deliver\" + ($Deliv -replace '\.mp4$', '_桥接前.mp4'); if (Test-Path $d1) { Copy-Item $d1 "$R\deliver\$Deliv" -Force }; Warn '没做漏光桥接：交付的是不带桥接的版本'; break }
                 Py $gp @($AUD, $R, $Ver) 'aud(2)'; Py $gp @("$T\stems_final.py", $R, "stems_$Ver", $STEMS) 'stems(2)'; Py $gp @("$T\xmlgrade.py", $R, $Ver, $TLN) 'xml(2)'; Py $gp @("$T\sec_shots.py", $R, $Ver, "sec_$tag") 'sec(2)'
                 Stash ("$R\deliver\" + ($Deliv -replace '\.mp4$', '_桥接前.mp4')); Render $Deliv }
    'audfast'  { if (-not $Deliv -or -not (Test-Path $Base)) { Fail 'audfast 要 -Deliv 新文件名和 -Base 上一版 mp4' }
                 Py $gp @("$T\timing_same.py", "$V\narr_timing_${Ver}_出片时.json", "$V\narr_timing_$Ver.json") '旁白时间变了，不能走快速通道（改走 -From aud 整片重出）'
                 Py $gp @($AUD, $R, $Ver) 'aud'; Py $gp @("$T\stems_final.py", $R, "stems_$Ver", $STEMS) 'stems_final'
                 # 2026-11-09：去掉 audfast 里的 0.0 门禁（用户 11-09 定）
                 $SD = "$V\$STEMS"; $out = "$R\deliver\$Deliv"; if ($out -eq $Base) { Fail 'audfast 的新文件名不能和 -Base 一样' }; Stash $out   # 分轨目录不能叫 $S：PowerShell 变量不分大小写，会盖掉循环里的步骤名 $s
                 & ffmpeg -v error -y -i $Base -i "$SD\narration.wav" -i "$SD\music.wav" -i "$SD\fx.wav" -i "$SD\bg.wav" -i "$SD\des.wav" -filter_complex '[1:a][2:a][3:a][4:a][5:a]amix=inputs=5:normalize=0:duration=longest[a]' -map 0:v:0 -map '[a]' -c:v copy -c:a aac -b:a 320k -shortest -movflags +faststart -map_metadata -1 $out *>> $log
                 if ($LASTEXITCODE -or -not (Test-Path $out)) { Fail 'audfast 合成失败' }
                 $fb = & ffprobe -v error -count_packets -select_streams v:0 -show_entries stream=nb_read_packets -of csv=p=0 $Base; $fo = & ffprobe -v error -count_packets -select_streams v:0 -show_entries stream=nb_read_packets -of csv=p=0 $out
                 L "audfast 帧数 上一版 $fb / 新 $fo"; if ($fb -ne $fo) { Fail "audfast 帧数对不上：$fb / $fo" } }
    'sheets'   { if ($Deliv) { New-Item -ItemType Directory -Force "$R\review\$Ver\抽帧" | Out-Null; PyW $gp @("$T\review_sheets.py", "$R\deliver\$Deliv", "$V\edl_$Ver.json", "$R\review\$Ver\抽帧\s$num$Ver") 'review_sheets' | Out-Null } }
  }
  L "< $s"
  if ($GATES.Contains($s)) { Gate $GATES[$s] }
  if ($s -eq 'post' -and $i1 -lt $STEPS.IndexOf('pass2')) { Gate 'S7' }   # 只跑到 post 时也要过 S7
  if ($s -eq 'audfast') { Gate 'S7' }   # 只改声音：重查 S7 的声音项
}
$iss = "$R\tmp\run_issues_$Ver.md"
@("# 本次出片记下的问题（$Ver，$(Get-Date -Format 'yyyy-MM-dd HH:mm')，$From → $To）", '', '逐条写判断和处理，进报警逐条结论；判断完再定能不能送审。qa 候选另见 tmp\qa_' + $Ver, '', '| # | 问题 | 判断 | 处理 |', '|---|---|---|---|') + @($script:issues | % -Begin { $n = 0 } -Process { $n++; "| $n | $_ |  |  |" }) | Set-Content $iss -Encoding utf8
$rh = "$V\refhints_$Ver.md"; if (Test-Path $rh) { Get-Content $rh -Encoding utf8 | Add-Content $iss -Encoding utf8 }
L "DONE；记下的问题 $(@($script:issues).Count) 条（$iss）"
& "$T\notify.ps1" -Title "出片链跑完：$tag $Ver" -Msg "$From → $To；记下的问题 $(@($script:issues).Count) 条（$iss）；qa 候选看 tmp\qa_$Ver" -Level $(if (@($script:issues).Count) { 'warn' } else { 'done' })
