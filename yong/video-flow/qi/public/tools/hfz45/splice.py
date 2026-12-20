"""返工只换一句（3.0；007 v1.1 起）：整段重做会让段内字的时间全变（图形里对着字出的点就对不上了），所以只把要换的那句从新遍剪进旧遍。
  head：新遍开头到 <分界短语> 之后的停顿 + 旧遍其余；tail：旧遍开头到 <分界短语> 之后的停顿 + 新遍其余。
  新遍那一截按旧遍被替换那一截的时长做变速（atempo，保音高），整段时长和其余字的时间不变。切点落在停顿里能量最低处，10 ms 交叉。
用法（pron venv）：python splice.py <旧遍.wav> <新遍.wav> <输出.wav> <原稿整段> head|tail <分界短语> [free]   → 打印两遍切点、变速比；旁边写 <输出>.json
"""
import sys, json, re, difflib, subprocess, numpy as np
from funasr import AutoModel
A, B, OUT, SCRIPT, MODE, BND = sys.argv[1:7]; SR = 48000; HAN = re.compile(r'[一-鿿0-9A-Za-z]')
def load(p): return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-ac', '1', '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True, check=True).stdout, np.float32).copy()
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
src = HAN.findall(SCRIPT); s = ''.join(src); k = s.index(''.join(HAN.findall(BND))) + len(''.join(HAN.findall(BND))) - 1   # 分界短语最后一个字
def cut_of(path, x):
    w16 = OUT + '.16k.wav'; subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', path, '-ac', '1', '-ar', '16000', w16], check=True)
    heard, ts = [], []
    for g in m.generate(input=w16):
        txt = ''.join(HAN.findall(g.get('text', ''))); tt = g.get('timestamp') or []; n = min(len(txt), len(tt)); heard += list(txt[:n]); ts += [(a / 1000, b / 1000) for a, b in tt[:n]]
    mp = {}
    for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, src, heard, autojunk=False).get_opcodes():
        if tag in ('equal', 'replace') and i2 - i1 == j2 - j1:
            for d in range(i2 - i1): mp[i1 + d] = j1 + d
    if k not in mp or k + 1 not in mp: sys.exit(f'对不上分界字：{path}')
    a, b = ts[mp[k]][1], ts[mp[k + 1]][0]; h = SR // 200   # 转写时间只是大概：在 [字尾 −0.08, 下字头 +0.08] 里找能量最低处（平滑时两端按边值补，不偏向边缘）
    i0, i1 = max(0, int((a - 0.08) * SR)), int((max(b, a + 0.02) + 0.08) * SR); e = np.array([np.sqrt(np.mean(x[i:i + h] ** 2)) for i in range(i0, i1, h)])
    ep = np.pad(e, 2, mode='edge'); sm = np.convolve(ep, np.ones(5) / 5, 'valid')
    c = i0 + int(np.argmin(sm)) * h + h // 2
    return c, dict(gap=[round(a, 3), round(b, 3)], cut=round(c / SR, 3), cut_db=round(float(20 * np.log10(sm.min() + 1e-9)), 1), heard=''.join(heard))
xa, xb = load(A), load(B); ca, ia = cut_of(A, xa); cb, ib = cut_of(B, xb)
def atempo(x, r):
    if abs(r - 1) < 1e-3: return x
    return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(SR), '-ac', '1', '-i', '-', '-af', f'atempo={r}', '-f', 'f32le', '-'], input=x.astype(np.float32).tobytes(), capture_output=True, check=True).stdout, np.float32).copy()
import os; exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'narr_core.py'), encoding='utf-8').read())   # capgaps 与 narr.py 相同
# 两截先按 narr.py 同样的规则封顶停顿，再比时长（重做遍常常停得更久，不封顶就会被硬压快）
if MODE == 'head': keep, new_, old_part = xa[ca:], capgaps(xb[:cb], False), capgaps(xa[:ca], False)
else: keep, new_, old_part = xa[:ca], capgaps(xb[cb:], False), capgaps(xa[ca:], False)
old_len = len(old_part)
FREE = len(sys.argv) > 7 and sys.argv[7] == 'free'   # free：新截不变速（后面没有对着字出的图形时用，段长随之变，narr.py 自动顺延后面的段）
r = len(new_) / old_len
if FREE: y = new_
else:
    y = atempo(new_, r); y = y[:old_len] if len(y) >= old_len else np.pad(y, (0, old_len - len(y)))
f = int(0.01 * SR); parts = (y, keep) if MODE == 'head' else (keep, y)
p0, p1 = parts[0].copy(), parts[1].copy(); p0[-f:] *= np.linspace(1, 0, f); p1[:f] *= np.linspace(0, 1, f)
z = np.concatenate([p0, p1])
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '1', '-i', '-', '-c:a', 'pcm_s24le', OUT], input=z.astype(np.float32).tobytes(), check=True)
info = dict(free=FREE, note='两截已按 narr.py 规则封顶停顿；输出总长 = 旧遍封顶后的长度', mode=MODE, boundary=BND, old=A, new=B, cut_old=ia, cut_new=ib, tempo=round(r, 4), len_old=round(len(xa) / SR, 3), len_out=round(len(z) / SR, 3))
json.dump(info, open(OUT + '.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1); print(json.dumps(info, ensure_ascii=False))
if not 0.9 <= r <= 1.1: print('提示：变速比超出 0.9–1.1，听一下是否自然')
