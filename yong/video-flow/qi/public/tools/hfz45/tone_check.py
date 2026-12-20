# 查某几个字的声调走向：转写拿到字时间 → Praat 基频，比较字前 30% 与后 30% 的音高（半音）。用法：python tone_check.py <字> <wav...>
import sys, re, subprocess, numpy as np, parselmouth
from funasr import AutoModel
CH = sys.argv[1]; HAN = re.compile(r'[一-鿿0-9A-Za-z]')
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
for f in sys.argv[2:]:
    w16 = f + '.16k.wav'; subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', f, '-ac', '1', '-ar', '16000', w16], check=True)
    g = m.generate(input=w16)[0]; txt = ''.join(HAN.findall(g['text'])); ts = g['timestamp']
    snd = parselmouth.Sound(f); pit = snd.to_pitch(time_step=0.005, pitch_floor=70, pitch_ceiling=400)
    out = []
    for i, c in enumerate(txt[:len(ts)]):
        if c not in CH: continue
        a, b = ts[i][0] / 1000, ts[i][1] / 1000; tt = np.arange(a, b, 0.005); f0 = np.array([pit.get_value_at_time(t) for t in tt]); f0 = f0[~np.isnan(f0)]
        if len(f0) < 6: out.append(f'{c}@{a:.2f} 无基频'); continue
        st = 12 * np.log2(f0 / 100); k = max(2, len(st) * 3 // 10)
        out.append(f'{c}@{a:.2f} 前{st[:k].mean():.1f} 后{st[-k:].mean():.1f} 降{st[:k].mean() - st[-k:].mean():+.1f}半音')
    print(f.split('\\')[-1], ' | '.join(out), flush=True)
