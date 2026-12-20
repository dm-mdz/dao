# narr.py 里的 load/trim/capgaps/atempo（pickredo.py 用；改 narr.py 时同步）
import numpy as np, subprocess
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
