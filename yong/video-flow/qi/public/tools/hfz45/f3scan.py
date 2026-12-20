# 指定字的 F3（字后 60% 的 15 分位），和同韵母参照字比（pron venv）：python f3scan.py <工程根> <ver> <字> <参照字们>
import os, sys, json, numpy as np, parselmouth
from parselmouth.praat import call
R = sys.argv[1].rstrip('\\/'); VER = sys.argv[2]; CH = sys.argv[3]; REF = set(sys.argv[4])
W = json.load(open(os.path.join(R, 'review', 'v1', f'words_{VER}.json'), encoding='utf-8'))
snd = parselmouth.Sound(os.path.join(R, 'review', 'v1', f'narration_{VER}.wav'))
def f3(t0, t1):
    part = snd.extract_part(t0 + (t1 - t0) * 0.4, t1, preserve_times=True)
    fm = part.to_formant_burg(0.005, 5, 5000, 0.025, 50)
    v = [call(fm, 'Get value at time', 3, tt, 'hertz', 'Linear') for tt in np.arange(part.xmin + 0.01, part.xmax, 0.005)]
    v = [x for x in v if x == x]; return float(np.percentile(v, 15)) if v else float('nan')
ref, tgt = [], []
for k, ws in W.items():
    for i, (t0, t1, c) in enumerate(ws):
        if t1 - t0 < 0.08: continue
        if c == CH: tgt.append((k, t0, ''.join(w[2] for w in ws[max(0, i - 3):i + 4]), f3(t0, t1)))
        elif c in REF: ref.append(f3(t0, t1))
ref = np.array([x for x in ref if x == x]); print('ref', len(ref), 'median', int(np.median(ref)), 'p10', int(np.percentile(ref, 10)))
for k, t0, ctx, x in tgt: print(k, f'{int(t0 // 60)}:{t0 % 60:04.1f}', ctx, int(x), 'LOW' if x < np.percentile(ref, 10) else '')
