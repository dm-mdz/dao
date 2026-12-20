# 单文件转写（核对候选用）：python hear.py a.wav b.wav ...
import sys, subprocess, os
from funasr import AutoModel
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
for f in sys.argv[1:]:
    t = os.path.splitext(f)[0] + '_16k.wav'; subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', f, '-ac', '1', '-ar', '16000', t], check=True)
    print(os.path.basename(f), ''.join(r.get('text', '') for r in m.generate(input=t)).replace(' ', ''), flush=True); os.remove(t)
