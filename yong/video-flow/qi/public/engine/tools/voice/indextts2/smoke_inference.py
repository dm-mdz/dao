import argparse
import json
import time
import random
from pathlib import Path
import numpy as np
import soundfile as sf
import torch
from indextts.infer_v2_modded import IndexTTS2

root=Path(__file__).resolve().parent
parser=argparse.ArgumentParser()
parser.add_argument('--gpt-checkpoint')
parser.add_argument('--output',default='base_voice_test.wav')
parser.add_argument('--seed', type=int, default=1234)
parser.add_argument('--reference', default=str(root/'data/reference_archive/reference_8s.wav'))
args=parser.parse_args()
out=root/'outputs'
out.mkdir(exist_ok=True)
torch.set_num_threads(6)
random.seed(args.seed)
np.random.seed(args.seed)
torch.manual_seed(args.seed)
torch.cuda.reset_peak_memory_stats()
started=time.monotonic()
tts=IndexTTS2(model_dir='checkpoints',cfg_path='checkpoints/config.yaml',use_fp16=True,
    use_cuda_kernel=False,use_deepspeed=False,use_accel=False,gpt_checkpoint_path=args.gpt_checkpoint)
text='你好，这是在本地运行的语音测试。我们把事情一步一步做好，让每一次表达都更加自然。'
tts.infer(spk_audio_prompt=args.reference,text=text,
    output_path=str(out/args.output),verbose=True,max_text_tokens_per_sentence=80)
audio,sr=sf.read(out/args.output)
report={'output':str(out/args.output),'text':text,'gpt_checkpoint':args.gpt_checkpoint or 'official IndexTTS-2 base',
    'seed': args.seed,
    'reference': str(Path(args.reference).resolve()),
    'seconds':len(audio)/sr,'sample_rate':sr,'peak':float(np.abs(audio).max()),
    'rms':float(np.sqrt((audio**2).mean())),'finite':bool(np.isfinite(audio).all()),
    'wall_seconds':round(time.monotonic()-started,2),
    'peak_cuda_allocated_gb':round(torch.cuda.max_memory_allocated()/2**30,3),
    'listening_review':'pending_user'}
(out/(Path(args.output).stem+'.json')).write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
print(json.dumps(report,ensure_ascii=False,indent=2))
assert report['finite'] and report['rms']>0.001 and report['seconds']>1
