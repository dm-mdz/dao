param([string]$RunName = ('raw_voice_' + (Get-Date -Format 'yyyyMMdd_HHmmss')))
. "$PSScriptRoot\environment.ps1"
$env:HF_HUB_OFFLINE = '1'
$env:TRANSFORMERS_OFFLINE = '1'
Set-Location "$PSScriptRoot\trainer"
if ($RunName -notmatch '^[A-Za-z0-9_-]+$') { throw 'Use a simple run name with letters, numbers, underscores or hyphens.' }
$IndexTtsRunDir = "$PSScriptRoot\runs\$RunName"
if (Test-Path -LiteralPath $IndexTtsRunDir) { throw 'Run directory already exists. Choose a new name.' }
& '.\.venv\Scripts\python.exe' -u '..\run_training.py' `
    --train-manifest '../data/recordings_v1/processed/train_pairs.jsonl' `
    --val-manifest '../data/recordings_v1/processed/val_pairs.jsonl' `
    --tokenizer checkpoints/bpe.model --output-dir $IndexTtsRunDir `
    --batch-size 1 --grad-accumulation 4 --epochs 3 `
    --warmup-steps 5 --learning-rate 1e-5 --log-interval 5 `
    --val-interval 38 --save-interval 38 --amp --low-vram `
    --optimizer adamw8bit --validate-first
if ($LASTEXITCODE -ne 0) { throw "Training failed with code $LASTEXITCODE" }
