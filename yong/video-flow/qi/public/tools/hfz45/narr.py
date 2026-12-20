# 旁白装配（006/007 共用，沿用 005 narr5_v13 的做法）：raw/<段>_<遍>.wav（IndexTTS 原始输出，不做降调起伏）→ 去首尾静音 → 段内空隙封顶
# （逗号级 >0.35→0.35、句末级 >0.6→0.5；编导脚本写明要停的段不动）→ 按段落性质微调语速（故事 ×1.08、主持/表态 ×1.05、原文/报条目/落点/结尾 ×1.02，atempo 保音高）
# → 按编导脚本的组末/特殊停顿拼接 → 磁性版人声链 + 0.45 s 轻混响 → loudnorm −16 → narration_<ver>.wav + narr_timing_<ver>.json
# 用法：python narr.py <配置.json>   配置：{raw_dir, out_dir, ver, ids[], take{段:遍}, group_end{}, gap{}, slow[], host[], keep_gap[], default_gap, lead, tempo{段:倍率}, moves{段:[[切点,挪动]]}}
# 11-01：可选 hesitation_cap（秒）——段内超过 0.9 秒的停顿（配音卡住）压到这个值；不设就照旧，但都会打印并记进 narr_timing 的 long_pauses_raw，交试听
# 3.0（007 v1.1）：可选 moves——beat7.py 算出的对拍挪动（短语开口贴配乐拍点 ±0.15 s，只改停顿长短）
import numpy as np, subprocess, json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import to_local, ffmpeg_bin
FF = ffmpeg_bin('ffmpeg')
C = json.load(open(sys.argv[1], encoding='utf-8')); SR = 48000
RAW = to_local(C['raw_dir']).rstrip('\\/') + '/'; OUT = to_local(C['out_dir']).rstrip('\\/') + '/'; VER = C['ver']; os.makedirs(OUT, exist_ok=True)
GROUP_END = C['group_end']; GAP = C['gap']; SLOW = set(C['slow']); HOST = set(C['host']); KEEP = set(C['keep_gap']); TAKE = C.get('take', {})
def tempo(k): return C.get('tempo', {}).get(k) or (1.02 if k in SLOW else (1.05 if k in HOST else 1.08))
def load(p):
    return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True, check=True).stdout, np.float32).copy()
def trim(x, th=-48):
    h = SR // 200; n = len(x) // h; e = 20 * np.log10(np.sqrt((x[:n * h].reshape(n, h) ** 2).mean(1)) + 1e-9); on = np.where(e > th)[0]
    if not len(on): return x
    a = max(0, on[0] * h - int(0.06 * SR)); b = min(len(x), (on[-1] + 1) * h + int(0.12 * SR)); y = x[a:b].copy()
    f = int(0.008 * SR); y[:f] *= np.linspace(0, 1, f); y[-f:] *= np.linspace(1, 0, f); return y
def capgaps(x, keep, hes=None, log=None, hes_min=0.9):
    # 段内停顿超过 hes_min 秒（IndexTTS 在生僻字、儿化前会卡住，原始输出里是整段数字静音；正常句末停顿约 0.45–0.6 秒）记进 log，
    # 给了 hes（秒）才压到 hes；不给就照旧压到 0.5。2026-11-01：008“茆”前 1.38 秒、“儿”前 1.29 秒被当成句末压到 0.5 秒，成了句中 0.5 秒纯静音
    if keep: return x
    h = SR // 100; n = len(x) // h; e = 20 * np.log10(np.sqrt((x[:n * h].reshape(n, h) ** 2).mean(1)) + 1e-9); s = e < -40
    out = []; j = 0; last = 0
    while j < n:
        if s[j]:
            a = j
            while j < n and s[j]: j += 1
            L = (j - a) / 100
            if a > 0 and j < n and L >= 0.15:
                tgt = 0.5 if L > 0.6 else min(L, 0.35)
                if L >= hes_min:
                    if log is not None: log.append({'at_raw': round(a / 100, 2), 'len': round(L, 2)})
                    if hes is not None: tgt = min(tgt, hes)
                cut = int((L - tgt) * SR)
                if cut > 0: m = (a * h + j * h) // 2; out.append(x[last:m - cut // 2]); last = m + (cut - cut // 2)
        else: j += 1
    out.append(x[last:]); return np.concatenate(out)
def atempo(x, r):
    if abs(r - 1) < 1e-3: return x
    return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(SR), '-ac', '1', '-i', '-', '-af', f'atempo={r}', '-f', 'f32le', '-'], input=x.astype(np.float32).tobytes(), capture_output=True, check=True).stdout, np.float32).copy()
parts = []; t = C.get('lead', 0.4); timing = {}; files = {}; hes_log = {}
for k in C['ids']:
    f = RAW + f"{k}_{TAKE.get(k, 'a')}.wav"; files[k] = os.path.basename(f)
    hl = []; x = trim(atempo(capgaps(trim(load(f)), k in KEEP, C.get('hesitation_cap'), hl), tempo(k)))
    if hl: hes_log[k] = hl; print(f'{k} 段内长停顿（可能是配音卡住）', hl, '已压到', C.get('hesitation_cap') or '0.5（没设 hesitation_cap）', flush=True)
    timing[k] = {'t0': round(t, 3), 't1': round(t + len(x) / SR, 3)}
    mv = C.get('moves', {}).get(k)   # 对拍（beat7.py）：[[段内切点秒, 挪动秒], ...]，切点在停顿中点；只挪停顿，不切字
    if mv:
        cuts = [int(round(c * SR)) for c, _ in mv] + [len(x)]
        for j, (c, d) in enumerate(mv):
            pc = x[cuts[j]:cuts[j + 1]].copy(); fd = min(240, len(pc) // 4)
            if j > 0: pc[:fd] *= np.linspace(0, 1, fd)
            if j < len(mv) - 1: pc[-fd:] *= np.linspace(1, 0, fd)
            parts.append((max(0, int(round((t + c + d) * SR))), pc))
    else: parts.append((int(t * SR), x))
    t += len(x) / SR + GROUP_END.get(k, GAP.get(k, C.get('default_gap', 0.5)))
END = t + 1.5; y = np.zeros(int(END * SR) + SR, np.float32)
for i, x in parts: y[i:i + len(x)] += x
y = y[:int(END * SR)]
import tempfile; raw = os.path.join(tempfile.gettempdir(), f'_narr_raw_{VER}_{os.getpid()}.f32'); y.tofile(raw)   # 临时文件放系统临时目录（工程目录里不能删）
chain = ('highpass=f=90,equalizer=f=120:t=q:w=1:g=-2,equalizer=f=450:t=q:w=1:g=2.5,equalizer=f=1500:t=q:w=1.2:g=-3.5,'
         'equalizer=f=3000:t=q:w=1.5:g=-1,deesser=i=0.3,aexciter=amount=3:drive=7:blend=0:freq=8000:ceil=18000,'
         'treble=g=6:f=11000:t=s:w=0.7,acompressor=threshold=-24dB:ratio=1.5:attack=15:release=200,alimiter=limit=0.45:attack=2:release=60:level=disabled')
x = np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(SR), '-ac', '1', '-i', raw, '-af', chain, '-f', 'f32le', '-'], capture_output=True, check=True).stdout, np.float32)
rng = np.random.default_rng(7)
def ir(rt60, pre=0.018, lp=6500):
    n = int(rt60 * 1.6 * SR); tt = np.arange(n) / SR; env = np.exp(-6.91 * tt / rt60); out = []
    for ch in range(2):
        F = np.fft.rfft(rng.standard_normal(n) * env); f = np.fft.rfftfreq(n, 1 / SR)
        F *= 1 / np.sqrt(1 + (f / lp) ** 2) * (f / 200) / np.sqrt(1 + (f / 200) ** 2); z = np.fft.irfft(F, n)
        for d, g in ((0.007, 0.5), (0.013, 0.35), (0.021, 0.25), (0.029, 0.18)):
            kk = int((d + ch * 0.0013) * SR); z[kk] += g * np.abs(z).max() * (1 if ch == 0 else -1)
        z = np.concatenate([np.zeros(int(pre * SR)), z]); out.append(z / np.sqrt(np.sum(z ** 2)))
    return np.stack(out)
h = ir(0.45); M = 1 << (len(x) + h.shape[1]).bit_length(); X = np.fft.rfft(x, M)
w = np.stack([np.fft.irfft(X * np.fft.rfft(h[c], M), M)[:len(x)] for c in range(2)])
g = 10 ** (-17 / 20) * np.sqrt(np.mean(x ** 2)) / np.sqrt(np.mean(w ** 2))
st = (np.stack([x, x]) + g * w).astype(np.float32).T.copy()
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-', '-af', 'loudnorm=I=-16:TP=-1.5:LRA=11', '-ar', str(SR), '-c:a', 'pcm_s24le', OUT + f'narration_{VER}.wav'], input=st.tobytes(), check=True)
os.remove(raw)
json.dump({'END': round(END, 3), 'LEAD': C.get('lead', 0.4), 'ST': timing, 'files': files, 'config': C, 'long_pauses_raw': hes_log}, open(OUT + f'narr_timing_{VER}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('narration', round(END, 1), 's', '=', f'{int(END // 60)}:{END % 60:04.1f}')
