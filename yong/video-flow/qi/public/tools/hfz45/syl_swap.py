# 一个音节换成另一处同字的读法（配音几遍都读不对时用；10-27 007“得 děi 到”）（pron venv）
# 用法：python syl_swap.py <遍.wav> <输出.wav> <原稿整段> <目标短语> <目标字序号> <供体短语> <供体字序号> [<供体遍.wav> <供体原稿整段>]
# 切点落在塞音闭塞段（能量最低处）；供体按目标时长变长短（PSOLA），音高换成目标原来的走势；整段时长不变。
import sys, re, difflib, subprocess, numpy as np, parselmouth
from parselmouth.praat import call
from funasr import AutoModel
A, OUT, S, TK, TI, DK, DI = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), sys.argv[6], int(sys.argv[7])
DA, DS = (sys.argv[8], sys.argv[9]) if len(sys.argv) > 9 else (A, S)
HAN = re.compile(r'[一-鿿]'); M = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
class Take:
    def __init__(s, path, script):
        s.src = HAN.findall(script); s.txt = ''.join(s.src); w16 = OUT + '.16k.wav'
        subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', path, '-ac', '1', '-ar', '16000', w16], check=True)
        s.heard, s.ts = [], []
        for g in M.generate(input=w16):
            t = HAN.findall(g.get('text', '')); tt = g.get('timestamp') or []; n = min(len(t), len(tt)); s.heard += t[:n]; s.ts += [(a / 1000, b / 1000) for a, b in tt[:n]]
        s.mp = {}
        for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, s.src, s.heard, autojunk=False).get_opcodes():
            if tag in ('equal', 'replace') and i2 - i1 == j2 - j1:
                for d in range(i2 - i1): s.mp[i1 + d] = j1 + d
        s.snd = parselmouth.Sound(path); s.sr = int(s.snd.sampling_frequency); s.x = s.snd.values[0].copy()
    def edge(s, t, lo, hi):   # [t-lo, t+hi] 里能量最低处（塞音闭塞）
        h = int(0.005 * s.sr); i0, i1 = max(0, int((t - lo) * s.sr)), min(len(s.x), int((t + hi) * s.sr))
        e = np.array([np.sqrt(np.mean(s.x[i:i + h] ** 2)) for i in range(i0, i1 - h, h)]); return (i0 + int(np.argmin(np.convolve(e, np.ones(3) / 3, 'same'))) * h) / s.sr
    def span(s, key, idx, lo0, hi0):   # 本字开头到下一个字开头
        k = s.txt.index(key) + idx; a = s.ts[s.mp[k]][0]; b = s.ts[s.mp[k + 1]][0] if k + 1 in s.mp else s.ts[s.mp[k]][1]
        e0, e1 = s.edge(a, lo0, hi0), s.edge(b, 0.03, 0.06)
        if e1 - e0 < 0.08: sys.exit(f'切点太近 {e0:.3f}-{e1:.3f}')
        return e0, e1
tg = Take(A, S); dn = tg if (DA, DS) == (A, S) else Take(DA, DS)
t0, t1 = tg.span(TK, TI, 0.09, 0.015); d0, d1 = dn.span(DK, DI, 0.01, 0.05)
print('target', round(t0, 3), round(t1, 3), 'donor', round(d0, 3), round(d1, 3), flush=True)
tgt = tg.snd.extract_part(t0, t1, preserve_times=False); don = dn.snd.extract_part(d0, d1, preserve_times=False)
if dn.sr != tg.sr: don = call(don, 'Resample', tg.sr, 50)
mt = call(tgt, 'To Manipulation', 0.005, 75, 400); md = call(don, 'To Manipulation', 0.005, 75, 400)
pt = call(mt, 'Extract pitch tier'); dur = call(md, 'Extract duration tier')
r = (t1 - t0) / (d1 - d0); call(dur, 'Add point', 0, r); call(dur, 'Add point', don.duration, r); call([md, dur], 'Replace duration tier')
pd = call(md, 'Extract pitch tier'); call(pd, 'Remove points between', 0, don.duration)
for i in range(1, call(pt, 'Get number of points') + 1):
    call(pd, 'Add point', call(pt, 'Get time from index', i) / r, call(pt, 'Get value at index', i))
call([md, pd], 'Replace pitch tier'); new = call(md, 'Get resynthesis (overlap-add)')
sr = tg.sr; y = new.values[0]; L = int(round((t1 - t0) * sr)); y = y[:L] if len(y) >= L else np.pad(y, (0, L - len(y)))
rms = lambda v: np.sqrt(np.mean(v ** 2)) + 1e-9; y = y * rms(tg.x[int(t0 * sr):int(t0 * sr) + L]) / rms(y)   # 响度对上原来的字
f = int(0.005 * sr); i0 = int(round(t0 * sr)); i1 = i0 + L
z = tg.x.copy(); seg = y.copy(); seg[:f] *= np.linspace(0, 1, f); seg[-f:] *= np.linspace(1, 0, f)
z[i0:i0 + f] *= np.linspace(1, 0, f); z[i1 - f:i1] *= np.linspace(0, 1, f); z[i0 + f:i1 - f] = 0; z[i0:i1] += seg
parselmouth.Sound(z, sr).save(OUT, 'WAV'); print('saved', OUT, 'len same', len(z) == len(tg.x), flush=True)
