# 模板（2026-10-27 从 007 的 aud7.py 收进 3.0）：复制到每期工程 production/scripts/ 改名为 aud<期>.py / events<期>.py，按本期的段落、配乐块、图形改；run_episode.ps1 自动找 production/scripts/aud*.py。
# 007 声音 v1（由 006 aud6 改）：旁白（narration_<ver>，已含磁性链+轻混响）＋配乐（c1/s4 按段落分块，块间 2 s 等功率交叉；不播到曲尾静音；
# 讲话让位 −9 dB；开场 c1 从 14 s 强段入、第 0 帧满电平，前 4 s 抬高 6.5 dB；六张牌全开（P20 小结）前骤停 0.8 s）
# ＋音效（只跟动作：声标、发牌、翻牌、盖章、原文纸声、换章重音、刀剑；点状按附近讲话电平 −4～−13 dB，铺底 −19～−22 dB；逐条理由见 aud_log 与 production/环境声判断_v1.md）
# 用法（PC，gpu-tools）：python aud7.py <工程根> <ver>  → review/v1/stems_<ver>/{narration,music,fx,bg,des,mix_check}.wav
# v3（交付 v1.1，2026-10-27）：按 3.0 shu-sound-design 出 5 条分轨——人声 narration / 音乐 music / 动作音效 fx / 环境 bg / 设计音 des（声标、发牌翻牌、盖章、纸声、换章重音、闪白）；
# 补 v1 例外清单 7：4:49 刀光加出鞘声（fx）、5:54 水流入池加水声（fx）。
import numpy as np, subprocess, json, sys, glob, os
import os as _o, sys as _s; _tools = _o.environ.get('VW3_TOOLS') or _s.exit('先设环境变量 VW3_TOOLS=<3.0>/qi/public/tools（run_episode.ps1 会自动设）'); _s.path.insert(0, _tools); _s.path.insert(0, _o.path.join(_tools, 'hfz45')); from paths import P as VP; from _xplat import default_column_key  # 每期脚本放在工程里，路径仍从本机配置读；VW3_TOOLS 由 run_episode.ps1 设置
SR = 48000; R = sys.argv[1].rstrip('\\/') + '\\'; VER = sys.argv[2]
T = json.load(open(R + f'review\\v1\\narr_timing_{VER}.json', encoding='utf-8')); ST = T['ST']; END = T['END']
EV = json.load(open(R + 'fx\\G_v1\\ae\\events.json', encoding='utf-8'))
OUT = R + f'review\\v1\\stems_{VER}\\'; os.makedirs(OUT, exist_ok=True); N = int(END * SR)
S5 = VP('column_assets', default_column_key()) + '\\'          # 栏目认可过的 c1/s4 与常用音效（素材库/栏目/<column>）
LIB = VP('asset_library') + '\\通用\\音效\\'
def load(p, ch=2):
    x = np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-ac', str(ch), '-ar', str(SR), '-f', 'f32le', '-'], capture_output=True, check=True).stdout, np.float32); return x.reshape(-1, ch).T.copy()
def db(x): return 20 * np.log10(np.sqrt(np.mean(x ** 2)) + 1e-12)
pick = lambda pat: glob.glob(S5 + pat)[0]
narr = load(R + f'review\\v1\\narration_{VER}.wav'); narr = narr[:, :N] if narr.shape[1] >= N else np.pad(narr, ((0, 0), (0, N - narr.shape[1])))
t = lambda k: ST[k]['t0']
_h = SR // 20; _nb = narr.shape[1] // _h; _e = 20 * np.log10(np.sqrt((narr[0, :_nb * _h].reshape(_nb, _h) ** 2).mean(1)) + 1e-12)
SPEECH = float(np.median(_e[_e > -40]))
def speech_near(tt, span=3.0):
    a, b = int(max(0, tt - span) * 20), int(min(_nb, (tt + span) * 20)); w = _e[a:b]; w = w[w > -40]
    return float(np.median(w)) if len(w) > 10 else SPEECH
# ---- 配乐分块：c1（暗夜脚步，鼓点推进）托开场与故事；s4（低沉弦乐）托原文、今天、归纳、落点
BLK = [('c1', 0.0, 14.0), ('s4', t('P03') - 0.5, 2.0), ('c1', t('P04') - 0.4, 40.0), ('s4', t('P05') - 0.4, 25.0), ('c1', t('P06') - 0.4, 60.0),
       ('s4', t('P07') - 0.5, 45.0), ('c1', t('P08') - 0.4, 90.0), ('s4', t('P09') - 0.5, 60.0), ('c1', t('P10') - 0.4, 14.0), ('s4', t('P12') - 0.4, 2.0),
       ('c1', t('P14') - 0.4, 40.0), ('s4', t('P16') - 0.5, 25.0), ('c1', t('P17') - 0.4, 60.0), ('s4', t('P18') - 0.5, 45.0), ('c1', t('P19') - 0.4, 90.0), ('s4', t('P20') - 0.3, 60.0)]
_bp = R + f'review\\v1\\beatplan_{VER}.json'   # v3 对拍（beat.py）：c1 块入点挪到“块里最重的一下落强拍”
if os.path.exists(_bp):
    for k, v in json.load(open(_bp, encoding='utf-8'))['src0'].items(): BLK[int(k)] = (BLK[int(k)][0], BLK[int(k)][1], v)
SRC = {'c1': load(pick('配乐\\jy_c1_*')), 's4': load(pick('配乐\\jy_s4_*'))}
music = np.zeros((2, N), np.float32); XF = int(2.0 * SR)
def usable(x):
    n = x.shape[1] // SR; r = np.array([db(x[:, i * SR:(i + 1) * SR]) for i in range(n)]); ok = np.nonzero(r > np.median(r) - 12)[0]; return ok[0] * SR, (ok[-1] + 1) * SR
US = {k: usable(v) for k, v in SRC.items()}; LOOP = {'c1': int(14.0 * SR), 's4': int(2.0 * SR)}
def take(name, k0, L):
    x = SRC[name]; u0, u1 = US[name]; out = np.zeros((2, L), np.float32); pos = max(k0, u0); w = 0; first = True
    if u1 - pos < 2 * XF: pos = LOOP[name]
    while w < L:
        n = min(u1 - pos, L - w + (0 if first else XF)); c = x[:, pos:pos + n].copy(); st = w if first else w - XF
        if not first: c[:, :XF] *= np.sin(np.linspace(0, np.pi / 2, XF)) ** 2; out[:, st:w] *= np.cos(np.linspace(0, np.pi / 2, XF)) ** 2
        out[:, st:st + n] += c; w = st + n; pos = LOOP[name]; first = False
    return out[:, :L]
for bi, (name, a, src0) in enumerate(BLK):
    b = BLK[bi + 1][1] if bi + 1 < len(BLK) else END
    i0 = int(a * SR); i1 = min(N, int(b * SR) + XF); L = i1 - i0; seg = take(name, int(src0 * SR), L); env = np.ones(L, np.float32)
    if bi > 0: env[:XF] = np.sin(np.linspace(0, np.pi / 2, XF)) ** 2
    if bi + 1 < len(BLK): env[-XF:] = np.cos(np.linspace(0, np.pi / 2, XF)) ** 2
    else: kk = int(3.0 * SR); env[-kk:] *= np.linspace(1, 0, kk) ** 2
    seg = seg * (10 ** ((-20 - db(seg)) / 20)); music[:, i0:i1] += seg * env
# 段落起伏：割鼻故事（+1.5），刺杀（+1.5），伍子胥换将（+1），小结与回扣（−1）
SEC = [(t('P10') - 0.3, t('P12') - 0.4, 1.5), (t('P17') - 0.3, EV['stab']['span'][1], 1.5), (t('P19') - 0.3, t('P20') - 0.3, 1.0), (EV['all6']['span'][0] + 1.0, END, -1.0)]
sg = np.zeros(N, np.float32); ramp = int(1.5 * SR)
for a_, b_, g in SEC:
    i0, i1 = int(a_ * SR), min(N, int(b_ * SR)); seg = np.full(i1 - i0, g, np.float32); k = min(ramp, (i1 - i0) // 2); seg[:k] *= np.linspace(0, 1, k); seg[-k:] *= np.linspace(1, 0, k); sg[i0:i1] += seg
music *= 10 ** (sg / 20)
# 骤停：六张牌全开（小结）前，配乐全停约 0.8 s，让重音独占
st_ = int((EV['all6']['span'][0] - 0.1) * SR); en_ = int((EV['all6']['span'][0] + 0.7) * SR); f_ = int(0.08 * SR)
env_ = np.ones(N, np.float32); env_[st_:en_] = 0; env_[st_ - f_:st_] = np.linspace(1, 0, f_); env_[en_:en_ + int(0.6 * SR)] = np.linspace(0, 1, int(0.6 * SR)); music *= env_
h = SR // 20; nb = N // h; ne = np.sqrt((narr[0, :nb * h].reshape(nb, h) ** 2).mean(1)); act = ne > 10 ** (-42 / 20)
act = np.convolve(act.astype(float), np.ones(12) / 12, 'same') > 0.05
g = np.where(act, 10 ** (-9 / 20), 1.0).astype(np.float32); g = np.convolve(g, np.ones(8) / 8, 'same')
gain = np.repeat(g, h); gain = np.pad(gain, (0, N - len(gain)), constant_values=gain[-1])
op = np.ones(N, np.float32); a4, a6 = int(4 * SR), int(6 * SR); op[:a4] = 10 ** (6.5 / 20); op[a4:a6] = np.linspace(10 ** (6.5 / 20), 1, a6 - a4)
music *= gain * op
# ---- 音效
CATS = ('fx', 'bg', 'des'); bus = {c: np.zeros((2, N), np.float32) for c in CATS}; log = []
def hit(path, tt, rel_db, fade=None, why='', cat='des'):
    x = load(path)
    if fade: k = min(int(fade * SR), x.shape[1]); x = x[:, :k] * np.r_[np.ones(k - int(0.05 * SR)), np.linspace(1, 0, int(0.05 * SR))]
    hh = SR // 100; nb2 = x.shape[1] // hh; pk = 20 * np.log10(np.sqrt((x[0, :nb2 * hh].reshape(nb2, hh) ** 2).mean(1)).max() + 1e-12) if nb2 else db(x)
    x = x * (10 ** ((speech_near(tt) + rel_db - pk) / 20)); i = int(max(0, tt) * SR); n = min(x.shape[1], N - i)
    if n > 0: bus[cat][:, i:i + n] += x[:, :n]; log.append(dict(t=round(tt, 2), sound=os.path.basename(path), level=rel_db, kind='hit', cat=cat, why=why))
def bed(path, a, b, rel_db, fade=0.6, why='', cat='bg'):
    x = load(path); i0, i1 = int(a * SR), min(N, int(b * SR)); L = i1 - i0
    if L <= 0: return
    x = np.concatenate([x] * (L // x.shape[1] + 1), axis=1)[:, :L]; x = x * (10 ** ((speech_near((a + b) / 2, span=max(3.0, (b - a) / 2)) + rel_db - db(x)) / 20))
    k = min(int(fade * SR), L // 2); env = np.ones(L); env[:k] = np.linspace(0, 1, k); env[-k:] = np.linspace(1, 0, k); bus[cat][:, i0:i1] += x * env; log.append(dict(t=round(a, 2), t1=round(b, 2), sound=os.path.basename(path), level=rel_db, kind='bed', cat=cat, why=why))
CARD = pick('音效\\jy_card1_*'); PAPER = pick('音效\\jy_paper1_*'); PAPER2 = pick('音效\\jy_paper2_*'); STAMP = pick('音效\\jy_stamp1_*'); HIT = pick('音效\\jy_hit1_*')
hit(pick('音效\\fav02_*'), 0.25, +5, why='栏目声标（风格 v2）')
E = EV['deal']
for i in range(6): hit(CARD, E['deal'] + 0.1 + i * 0.13 + 0.36, -10 - i * 0.6, why='发牌落桌（提前 2 帧，逐个变轻）')
for k in ('flip1', 'flip2', 'flip3', 'flip4', 'flip5', 'flip6'):
    for j, ft in enumerate(EV[k]['flips']): hit(PAPER, ft - 0.12, -9 - j * 1.5, fade=0.7, why='翻牌纸声')
STAMPS = [('title', 'book', 0.35, -8), ('hundred', 'one', 0.0, -8), ('brush2', 'heavy', 0.0, -9), ('mouth', 'one', 0.0, -8), ('zhai', 'stamp', 0.0, -6), ('seen', 'd', 0.0, -8),
          ('bath', 'gain', 0.0, -8), ('chen', 'real', 0.0, -8), ('swap', 'loss', 0.0, -7), ('who', 'out', 0.0, -7),
          ('quote4', 'quote', 0.3, -13), ('quote12', 'quote', 0.3, -13)]
for g_, k, d, lv in STAMPS: hit(STAMP, EV[g_][k] + d - 0.03, lv, why=f'盖章（{g_}）')
for g_ in ('quote4', 'quote12'): hit(PAPER2, EV[g_]['span'][0] + 0.1, -12, fade=0.9, why='原文出现：纸声（古文段一个质感声点到为止）')
for tt, why in ((EV['flip3']['span'][0], '换章：托于似类（揭开开场故事）'), (EV['flip5']['span'][0], '换章：参疑内争'), (EV['all6']['span'][0] + 0.7, '骤停后的重音：六张全开')): hit(HIT, tt, -4, why=why)
hit(pick('音效\\jy_hit1_*'), EV['stab']['one'], -5, why='一剑两命（刺杀图）')
F = {k: LIB + v for k, v in {'river': 'sfx-nature-ambience\\原始\\剪映音效\\12 环境音\\流水声.wav', 'night': 'sfx-animal\\原始\\音效整理2\\动物\\夜昆虫鸣叫.wav',
     'march': 'sfx-gun-explosion\\原始\\音效整理2\\爆破\\军人脚步声1.wav', 'horse': 'sfx-animal\\原始\\音效整理2\\动物\\奔马.WAV', 'crowd': 'sfx-misc\\原始\\音效整理2\\其它常用音效\\哄笑.wav',
     'draw': 'sfx-fight-impact\\原始\\剪映音效\\9 打斗\\刀剑出鞘.mp3', 'wind': 'sfx-nature-ambience\\原始\\剪映音效\\12 环境音\\呼呼风声.wav', 'drip': 'sfx-nature-ambience\\原始\\剪映音效\\12 环境音\\水滴声.wav'}.items()}
_ef = R + f'review\\v1\\edl_{VER}.json'; SEG = json.load(open(_ef, encoding='utf-8'))['segs'] if os.path.exists(_ef) else []   # 对拍第一遍（还没剪辑表）只要配乐块和设计音
def shots(note_kw):   # 按 AI 选镜备注找画面里看得见的动作/场景
    return [s for s in SEG if s['kind'] == 'broll' and any(k in (s.get('note') or '') for k in note_kw)]
SFXP = [(['大军集结', '两军冲杀', '大战惨败'], 'bed', 'march', -19, '行军/冲杀的军队'), (['吴国战船'], 'bed', 'river', -21, '战船行水'),
        (['刺客夜入'], 'bed', 'night', -22, '夜里（刺客）'), (['拔刀', '举剑'], 'hit', 'draw', -8, '拔刀/举剑'),
        (['刀光'], 'hit', 'draw', -9, '刀光：刀身在暗处慢慢滑出（v1.1 补，例外清单 7）'), (['水滴入池'], 'hit', 'drip', -14, '水流入池（v1.1 补，例外清单 7）')]
for kws, kind, k, lv, why in SFXP:
    for s in shots(kws):
        if not os.path.exists(F[k]): print('MISSING', F[k]); continue
        if kind == 'bed': bed(F[k], max(0, s['t0'] - 0.25), s['t1'] + 0.3, lv, fade=0.35, why=why)
        elif k == 'drip': hit(F[k], s['t0'] + 0.1, lv, fade=min(3.5, s['t1'] - s['t0'] + 0.2), why=why, cat='fx')
        else: hit(F[k], s['t0'] + (0.3 if '刀光' in why else 0.4), lv, why=why, cat='fx')
# 图形↔实拍漏光桥接（pkg_<ver>/bridges.json）：闪白音效比切点早 0.12 s（005 v1.4 做法）
_br = R + f'pkg_{VER}\\bridges.json'
if os.path.exists(_br):
    for c in json.load(open(_br, encoding='utf-8')): hit(pick('音效\\jy_swish1_*'), c['cut'] - 0.12, -12, why='漏光桥接')
def limit(x, tag):   # 每条效果分轨各自限幅（同 v1 的 sfx 限幅）
    _t = OUT + f'_{tag}.f32'; x.T.astype(np.float32).tofile(_t)
    y = np.frombuffer(subprocess.run(['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', _t, '-af', 'aresample=192000,alimiter=limit=0.398:attack=0.5:release=80:level=disabled,aresample=48000', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-'], capture_output=True, check=True).stdout, np.float32).reshape(-1, 2).T[:, :N].copy(); os.remove(_t)
    return np.pad(y, ((0, 0), (0, N - y.shape[1]))) if y.shape[1] < N else y
bus = {c: limit(v, c) for c, v in bus.items()}; sfx = sum(bus.values())
def w(x, name): subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-', '-c:a', 'pcm_s24le', OUT + name], input=x.T.astype(np.float32).tobytes(), check=True)
pk = np.abs(narr + music + sfx).max(); sc = min(1.0, 0.89 / pk)
w(narr * sc, 'narration.wav'); w(music * sc, 'music.wav'); [w(bus[c] * sc, c + '.wav') for c in CATS]; w((narr + music + sfx) * sc, 'mix_check.wav')
json.dump(dict(blocks=BLK, sections=SEC, sfx=log, scale=sc), open(OUT + 'aud_log.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=0, default=float)
print('sfx', len(log), 'scale', round(sc, 3))
