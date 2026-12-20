param([string]$R, [string]$VER)
. "$PSScriptRoot\..\paths.ps1"   # 本机路径只从 qi/private/config/<电脑名>.json 读
$py=VW3 pron_python; $env:PYTHONUTF8='1'
& $py -X utf8 "$PSScriptRoot\asr.py" "$R\review\v1" $VER "$R\drafts\读音\tts_lines.json" *> "$R\review\v1\asr_$VER.log"
"DONE" | Add-Content "$R\review\v1\asr_$VER.log"
