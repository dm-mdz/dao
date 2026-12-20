param([string]$P, [string]$VER, [string]$OUTN, [string]$STEMS, [string]$DELIV)
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
# 渲染后：ProRes 母版 → 交付 mp4（x264 crf17 + AAC 320k）+ 无声画面 mp4（qa 用）→ qa 四项（运动、帧节奏、切点连续、混音电平）
$py=VW3 gpu_python; $L="$P\tmp\post_$VER.log"; "start $(Get-Date)" | Out-File $L -Encoding utf8
# 2026-11-09：去掉 3.0 的本期总表 0.0 门禁（用户 11-09 定；0.0 已退役，开小任务、选卡、回填由 dao 工具管）
$M="$P\tmp\$OUTN.mov"; if(-not (Test-Path $M)){ Add-Content $L "FAIL 没有母版 $M"; exit 1 }
$Rv="$P\review\$VER"; New-Item -ItemType Directory -Force $Rv | Out-Null
& ffmpeg -v error -y -i $M -map 0:v:0 -map 0:a:0 -c:v libx264 -preset medium -crf 17 -pix_fmt yuv420p -c:a aac -b:a 320k -movflags +faststart -map_metadata -1 "$P\deliver\$DELIV"
Add-Content $L "mp4 $LASTEXITCODE"; if($LASTEXITCODE -ne 0 -or -not (Test-Path "$P\deliver\$DELIV")){ Add-Content $L "FAIL 转交付 mp4 失败"; exit 1 }
& ffmpeg -v error -y -i $M -an -c:v libx264 -preset medium -crf 20 -pix_fmt yuv420p -movflags +faststart "$Rv\picture.mp4"
Add-Content $L "picture $LASTEXITCODE"; if($LASTEXITCODE -ne 0){ Add-Content $L "FAIL 转无声画面失败"; exit 1 }
Copy-Item "$P\review\v1\$STEMS\*.wav" $Rv -Force   # 3.0：5 条分轨时 qa 用 qa_sfx_sum.wav
$tool=(VW3 engine_root)+'\tools\qa'; $W="$P\tmp\qa_$VER"; New-Item -ItemType Directory -Force $W | Out-Null; Set-Location $W
# 2026-11-10（项目审核 D16）：混音电平检查的目标响度读本期决定 channel.lufs，读不到就停下；原来没传，检查按脚本默认的 −14 判，和用户定的 −13 不一致
$lufs=$null; try { $lufs=(Get-Content "$P\production\本期决定.json" -Raw -Encoding UTF8 | ConvertFrom-Json).channel.lufs } catch {}
if($null -eq $lufs){ Add-Content $L "FAIL 读不到目标响度：请在 production\本期决定.json 写 channel.lufs"; exit 1 }
# qa 四项：退出码 0 = 没有候选；1 = 有候选要逐条判断（不是失败）；其他 = 工具出错。逐项记下，不合成一个「全部通过」
$qa = [ordered]@{}
$o = & {
  & $py "$tool\video_motion.py" "$Rv\picture.mp4" --json motion.json; $qa.motion = $LASTEXITCODE
  & $py "$tool\video_cadence.py" "$Rv\picture.mp4" --expect-fps 30 --json cadence.json; $qa.cadence = $LASTEXITCODE
  & $py "$tool\continuity.py" --video "$Rv\picture.mp4" --mix $M --json continuity.json --pairs-sheet "$W\cuts.jpg"; $qa.continuity = $LASTEXITCODE
  & $py "$tool\mix_levels.py" --narration "$Rv\narration.wav" --music "$Rv\music.wav" --sfx $(if(Test-Path "$Rv\qa_sfx_sum.wav"){"$Rv\qa_sfx_sum.wav"}else{"$Rv\sfx.wav"}) --mix $M --target-lufs $lufs --json levels.json; $qa.levels = $LASTEXITCODE
} 2>&1
$o | % { "$_" } | Out-File "$W\qa.log" -Encoding utf8
$qa | ConvertTo-Json | Out-File "$W\qa_exit.json" -Encoding utf8
# 2026-11-03：切点首尾帧对照（qa/frame_sheets.py cuts，见 qi-qa）：按本期剪辑表每刀出前镜末 3 帧 + 后镜首 3 帧，图和提示 json 放 tmp\qa_<ver>\切点首尾帧\。
# 只出图和提示给剪辑自审、质检看，不进 qa_exit.json、不改 post 的退出码、不拦交付；没剪辑表或工具出错只记一行日志
try { $edl = "$P\review\v1\edl_$VER.json"
  if (Test-Path $edl) { $oe = [Console]::OutputEncoding; $pe = $env:PYTHONIOENCODING; [Console]::OutputEncoding = [Text.Encoding]::UTF8; $env:PYTHONIOENCODING = 'utf-8'
    try { $fo = & $py "$tool\frame_sheets.py" cuts --video "$Rv\picture.mp4" --edl $edl --out "$W\切点首尾帧" 2>&1; $fc = $LASTEXITCODE } finally { [Console]::OutputEncoding = $oe; $env:PYTHONIOENCODING = $pe }
    $fo | % { "$_" } | Out-File "$W\frame_sheets.log" -Encoding utf8
    Add-Content $L "切点首尾帧 exit=$fc（图和提示在 $W\切点首尾帧；日志 frame_sheets.log；只供看图，不计入 qa 退出码）" }
  else { Add-Content $L "切点首尾帧 跳过：没有剪辑表 $edl" } }
catch { Add-Content $L "切点首尾帧 没跑成：$_（不影响交付）" }
$bad = @($qa.Keys | ? { $qa[$_] -notin 0, 1 -or -not (Test-Path "$W\$_.json") })
if($bad){ Add-Content $L "WARN qa 工具出错或没出报告：$($bad -join ', ')（交付 mp4 已出；要补跑这几项，看 $W\qa.log）"; exit 2 }   # 2 = 记下接着做（不拦交付），1 = 阻断
$cand = @($qa.Keys | ? { $qa[$_] -eq 1 })
Add-Content $L ("DONE $(Get-Date)；交付 mp4 已出；qa 有候选要逐条判断：" + $(if($cand){ $cand -join ', ' } else { '无' }))
exit 0   # 2026-10-29：qa 有候选（退出码 1）不是失败；不写这句，脚本退出码会沿用最后一个 qa 工具的 1，被 run_episode 当成 post 失败（008 v1 实遇）
