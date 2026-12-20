"""配乐对拍（3.0 shu-music-arc-by-section 第 4 节；沿用 003/004 beatplan 的做法，改成读 aud<期>.py 的 aud_log）
1. 测拍子：配乐原件谱通量 → 固定拍长找相位 → 拍点；4 拍里平均最强的那一路算强拍。只对拍子清楚的曲子做（清楚度 = 拍点通量 / 全曲通量中位数）。
2. 入点按重音：每个该曲的配乐块，块里最重要的一下（换章重音 > 一剑两命 > 声标 > 盖章 > 翻牌）落到强拍上；源入点挪动不超过一个小节。
3. 旁白开口贴拍：块内（两头各让 0.8 s）每个短语开口在 ±0.15 s 内贴到最近的拍（优先）或半拍；只改停顿：停顿不短于原来一半、最多加长 0.25 s。
输出 review/v1/beatplan_<ver>.json：{src0:{块序号:新入点}, moves:{段:[[段内切点, 挪动]]}, stats}；narr.py 的配置读 moves，aud<期>.py 读 src0。
用法（PC，gpu-tools）：python beat.py <工程根> <ver> <曲名 c1> <配乐原件> [拍长秒，默认自测]；环境变量 BEAT_CFG=<narr 配置> 时把挪动写进配置
"""
import json, sys, os, subprocess, numpy as np
R = sys.argv[1].rstrip('\\/') + '/'; VER = sys.argv[2]; NAME = sys.argv[3]; SRCF = sys.argv[4]; PER = float(sys.argv[5]) if len(sys.argv) > 5 else None
SR = 22050; FPS = 200; H = SR // FPS
def load(p, sr=SR):
    return np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-ac', '1', '-ar', str(sr), '-f', 'f32le', '-'], capture_output=True, check=True).stdout, np.float32).copy()
def flux(x):
    n = 1024; w = np.hanning(n); fr = [np.abs(np.fft.rfft(x[i:i + n] * w)) for i in range(0, len(x) - n, H)]
    S = np.log1p(np.array(fr) * 10); d = np.r_[0, np.maximum(0, np.diff(S, axis=0)).sum(1)]; d -= np.convolve(d, np.ones(80) / 80, 'same'); return np.maximum(d, 0)
e = flux(load(SRCF)); dur = len(e) / FPS
def score(P, ph, a=0, b=None):
    idx = (np.arange(a + ph, b or dur, P) * FPS).astype(int); idx = idx[(idx > 6) & (idx < len(e) - 8)]
    return float(np.mean([e[i - 6:i + 7].max() for i in idx])) if len(idx) else 0
if PER is None:   # 拍长：自相关峰（0.4–1.0 s）
    ac = np.correlate(e - e.mean(), e - e.mean(), 'full')[len(e) - 1:]; lo, hi = int(0.4 * FPS), int(1.0 * FPS); PER = (lo + int(np.argmax(ac[lo:hi]))) / FPS
    best = max((score(p, ph), p) for p in np.arange(PER - 0.01, PER + 0.01, 0.0005) for ph in np.arange(0, p, 0.01)); PER = best[1]
ph = max(np.arange(0, PER, 0.0025), key=lambda q: score(PER, q))
beats = np.arange(ph, dur, PER); acc = np.array([e[max(0, int(t * FPS) - 6):int(t * FPS) + 7].max() for t in beats])
strong = int(np.argmax([acc[k::4].mean() for k in range(4)]))
off = np.array([e[max(0, int(t * FPS) - 6):int(t * FPS) + 7].max() for t in beats + PER / 2 if int(t * FPS) + 7 < len(e)])
clarity = float(acc.mean() / (off.mean() + 1e-9))   # 拍点上的通量 / 两拍正中的通量（>1.5 算拍子清楚）
print('beat', round(PER, 4), 'phase', round(ph, 4), 'strong', strong, 'clarity', round(clarity, 2), flush=True)
LOG = json.load(open(R + f'review/v1/stems_{VER}/aud_log.json', encoding='utf-8')); BLK = LOG['blocks']
T = json.load(open(R + f'review/v1/narr_timing_{VER}.json', encoding='utf-8')); END = T['END']; ST = T['ST']
PRI = [('换章', 5), ('一剑两命', 5), ('骤停后的重音', 5), ('栏目声标', 4), ('盖章', 3), ('翻牌', 2), ('发牌', 1)]
def pri(why): return next((v for k, v in PRI if k in why), 0)
hits = [h for h in LOG['sfx'] if h['kind'] == 'hit' and h.get('cat', 'des') == 'des']
src0 = {}; spans = []
for bi, (nm, a, s0) in enumerate(BLK):
    if nm != NAME: continue
    b = BLK[bi + 1][1] if bi + 1 < len(BLK) else END
    # 栏目声标就在片头（0.25 s），原来“块头让 0.3 s”把它排除了，开场块只能对到别的重音（009 v1.2 对到了 40 s 的盖章）；声标不让（用户 10-29：开场声标对强拍）
    inb = [h for h in hits if a + (0.0 if '声标' in h['why'] else 0.3) <= h['t'] <= b - 0.8 and pri(h['why'])]
    sb = beats[strong::4]
    if inb:
        h = max(inb, key=lambda h: (pri(h['why']), -h['t'])); anc = h['t']
        c = a + sb - anc; c = c[(c >= 0) & (c < dur - (b - a) - 1)]
        if len(c):
            ns = float(c[np.argmin(np.abs(c - s0))])
            if abs(ns - s0) <= 4 * PER + 1e-6: src0[bi] = round(ns, 4)
            else: print('块', bi, '入点要挪', round(ns - s0, 2), 's，超过一小节，不挪', flush=True)
    s_ = src0.get(bi, s0); fb = np.array([a + (x - s_) for x in beats if a - 0.5 <= a + (x - s_) <= b + 0.5])
    spans.append(dict(block=bi, a=a, b=b, src0=s_, anchor=(h['t'] if inb else None), why=(h['why'] if inb else ''), beats=fb))
# 短语开口（旁白分轨上的静音）
nar = load(os.environ.get('BEAT_NARR') or R + f'review/v1/narration_{VER}.wav', 48000); h_ = 480; n = len(nar) // h_   # BEAT_NARR：量没挪过的旁白（只复测时用）
en = 20 * np.log10(np.sqrt((nar[:n * h_].reshape(n, h_) ** 2).mean(1)) + 1e-9); thr = max(-55, np.percentile(en[en > -80], 60) - 32); sil = en < thr
runs = []; i = 0
while i < n:
    if sil[i]:
        j = i
        while j < n and sil[j]: j += 1
        runs.append((i / 100, j / 100)); i = j
    else: i += 1
items = []   # (段, 切点 film, 开口 film, 原停顿)
for k, v in ST.items():
    items.append((k, v['t0'], v['t0'], None))
    for a_, b_ in runs:
        if v['t0'] + 0.05 < a_ and b_ < v['t1'] - 0.05 and b_ - a_ >= 0.08: items.append((k, (a_ + b_) / 2, b_, b_ - a_))
items.sort(key=lambda x: x[2]); moves = {}; prev = 0.0; st = dict(phrases=0, in_blocks=0, on_before=0, on_after=0, snapped=0)   # on_*：开口落在拍/半拍 ±0.04 s 内（003 的量法）
for k, cut, on, gap in items:
    st['phrases'] += 1; d = 0.0; sp = next((s for s in spans if s['a'] + 0.8 <= on <= s['b'] - 0.8), None)
    if sp is not None and len(sp['beats']):
        st['in_blocks'] += 1; bt = sp['beats']; half = np.sort(np.r_[bt, bt[:-1] + PER / 2]); g0 = gap if gap else 0.33
        if np.min(np.abs(half - on)) <= 0.04: st['on_before'] += 1
        cands = [(float(bt[int(np.argmin(np.abs(bt - on)))] - on), 'beat'), (float(half[int(np.argmin(np.abs(half - on)))] - on), 'half')]
        for c, kind in sorted(cands, key=lambda c: (c[1] != 'beat' or abs(c[0]) > 0.12, abs(c[0]))):
            ng = g0 + c - prev
            if abs(c) <= 0.15 and max(0.06, 0.5 * g0) <= ng <= g0 + 0.25: d = c; st['snapped'] += abs(c) > 0.005; break
        if np.min(np.abs(half - (on + d))) <= 0.04: st['on_after'] += 1
    t0k = ST[k]['t0']; moves.setdefault(k, []).append([round(cut - t0k if gap else 0.0, 4), round(d, 4)]); prev = d
moves = {k: v for k, v in moves.items() if any(abs(d) > 1e-4 for _, d in v)}
st.update(beat=round(float(PER), 4), clarity=round(clarity, 2), blocks=len(spans), moved_blocks=len(src0))
OUTP = R + f'review/v1/beatplan_{VER}' + ('_dry' if os.environ.get('BEAT_DRY') else '') + '.json'
json.dump(dict(name=NAME, src0={str(k): v for k, v in src0.items()}, moves=moves, stats=st,
               blocks=[{**s, 'beats': len(s['beats'])} for s in spans]), open(OUTP, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('stats', st, 'src0', src0, flush=True)
if os.environ.get('BEAT_CFG') and not os.environ.get('BEAT_DRY'):   # 把挪动写进 narr.py 的配置（重出旁白时生效）
    cf = os.environ['BEAT_CFG']; c = json.load(open(cf, encoding='utf-8')); c['moves'] = moves; c['_note_beat'] = f"beat.py 对拍：{st}"
    json.dump(c, open(cf, 'w', encoding='utf-8'), ensure_ascii=False, indent=1); print('moves ->', cf, flush=True)
