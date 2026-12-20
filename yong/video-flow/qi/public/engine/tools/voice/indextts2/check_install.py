import importlib
import json
from pathlib import Path
import platform
import faulthandler
faulthandler.dump_traceback_later(45, repeat=False)
import torch
import torchaudio
import psutil

root=Path(__file__).resolve().parent
report={'python':platform.python_version(),'torch':torch.__version__,'torchaudio':torchaudio.__version__,
        'cuda_runtime':torch.version.cuda,'cuda_available':torch.cuda.is_available(),
        'ram_gb':round(psutil.virtual_memory().total/2**30,1),'imports':{}}
for module in ['indextts.infer_v2_modded','trainers.train_gpt_v2','tools.preprocess_data','gradio','soundfile']:
    print(f'Checking import {module}',flush=True)
    try:
        importlib.import_module(module)
        report['imports'][module]='OK'
    except Exception as exc:
        report['imports'][module]=f'{type(exc).__name__}: {exc}'
if torch.cuda.is_available():
    report['gpu']=torch.cuda.get_device_name()
    report['vram_gb']=round(torch.cuda.get_device_properties(0).total_memory/2**30,2)
    a=torch.randn(128,128,device='cuda')
    report['cuda_matmul_finite']=bool(torch.isfinite(a@a).all())
report['model_files']={p: (root/'trainer'/'checkpoints'/p).stat().st_size if (root/'trainer'/'checkpoints'/p).exists() else 0
        for p in ['config.yaml','bpe.model','gpt.pth','s2mel.pth','wav2vec2bert_stats.pt','qwen0.6bemo4-merge/model.safetensors']}
print(json.dumps(report,ensure_ascii=False,indent=2))
faulthandler.cancel_dump_traceback_later()
(root/'installation_check.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
if not report['cuda_available'] or any(v!='OK' for v in report['imports'].values()): raise SystemExit(1)
