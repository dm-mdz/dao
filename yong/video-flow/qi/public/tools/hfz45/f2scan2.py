# “得”：韵母 F2 走向（ei 往上滑）+ 音高走向（dé 第二声上扬，děi 第三声低）（pron venv）
import os, sys, json, numpy as np, parselmouth
from parselmouth.praat import call
R = sys.argv[1].rstrip('\\/'); VER = sys.argv[2]; CH = sys.argv[3]
W = json.load(open(os.path.join(R, 'review', 'v1', f'words_{VER}.json'), encoding='utf-8'))
snd = parselmouth.Sound(os.path.join(R, 'review', 'v1', f'narration_{VER}.wav')); pit = snd.to_pitch(0.005, 60, 400)
def f2at(t0, t1, q):
    fm = snd.extract_part(t0, t1, preserve_times=True).to_formant_burg(0.005, 5, 5000, 0.025, 50)
    t = t0 + (t1 - t0) * q; v = [call(fm, 'Get value at time', 2, x, 'hertz', 'Linear') for x in np.linspace(t - 0.01, t + 0.01, 5)]
    v = [x for x in v if x == x]; return int(np.median(v)) if v else -1
def f0(t0, t1):
    v = [pit.get_value_at_time(x) for x in np.linspace(t0, t1, 12)]; v = [x for x in v if x == x and x > 0]
    return (int(v[0]), int(v[-1]), int(min(v))) if len(v) > 2 else None
for k, ws in W.items():
    for i, (t0, t1, c) in enumerate(ws):
        if c == CH:
            nb = [w for w in ws[max(0, i - 2):i + 3] if w is not ws[i]]
            fn = [pit.get_value_at_time((a + b) / 2) for a, b, _ in nb]; fn = [x for x in fn if x == x and x > 0]
            print(k, f'{int(t0 // 60)}:{t0 % 60:04.1f}', ''.join(w[2] for w in ws[max(0, i - 3):i + 4]), 'F2 40/90%', f2at(t0, t1, 0.4), f2at(t0, t1, 0.9), 'F0 start/end/min', f0(t0, t1), 'nbF0', int(np.median(fn)) if fn else -1)
