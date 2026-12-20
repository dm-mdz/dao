"""Download the original IndexTTS 2.0 weights and only required auxiliary files."""
from pathlib import Path
from huggingface_hub import snapshot_download, hf_hub_download

root = Path(__file__).resolve().parent
ckpt = root / 'trainer' / 'checkpoints'
jobs = [
    ('IndexTeam/IndexTTS-2', ['*.json', '*.yaml', '*.model', '*.vocab', '*.txt', '*.pth', '*.pt', '*.npy', 'qwen0.6bemo4-merge/*'], ckpt),
    ('facebook/w2v-bert-2.0', ['config.json', 'preprocessor_config.json', 'model.safetensors'], None),
    ('amphion/MaskGCT', ['semantic_codec/model.safetensors'], None),
    ('funasr/campplus', ['campplus_cn_common.bin'], None),
    ('nvidia/bigvgan_v2_22khz_80band_256x', ['config.json', 'bigvgan_generator.pt'], None),
]
for repo, patterns, local_dir in jobs:
    print(f'\nDownloading {repo}', flush=True)
    snapshot_download(repo, allow_patterns=patterns, local_dir=local_dir, max_workers=4)
    print(f'Completed {repo}', flush=True)
print('ALL MODEL DOWNLOADS COMPLETE', flush=True)
