# 时间线 XML + 逐镜调色参数（006/007 共用；005 xml5 + shots5 + b2_5 + b3_5 的做法合在一起）。PC gpu-tools 环境运行。
# XML：V1 主画面（B-roll 慢推 1.5%/s；主持人景别已烘进素材、镜内定住；全屏图形 AE 自带推镜）；V2 关键词叠层（ProRes 4444 透明）；V3 字幕 PNG。音频在达芬奇里放三条分轨。
# 调色：B2（003 用户通过的方法：逐镜校正到中性 → 同场景块向中位靠拢）+ B3（同场景饱和/冷暖往一起拉、切点亮度过渡、过暗镜头提到可读、高光保护），
# 只调 V1 的实拍与主持人，图形不调；之后在达芬奇里每镜 CDL + 共用风格 LUT（look_v2，003 通过的 B2 风格）。
# 用法：python xmlgrade.py <工程根> <ver> <序列名>   → review/v1/full_<ver>.xml、review/v1/b3_<ver>.json
import json, sys, urllib.parse, math, subprocess, os, numpy as np
from xml.sax.saxutils import escape
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, file_url as url, ffmpeg_bin, style_lut_rel  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = norm_root(sys.argv[1]); VER = sys.argv[2]; SEQ = sys.argv[3]; FR = 30
FF = ffmpeg_bin('ffmpeg')
E = json.load(open(pjoin(R, 'review', 'v1', f'edl_{VER}.json'), encoding='utf-8')); KW = json.load(open(pjoin(R, f'pkg_{VER}', 'kw.json'), encoding='utf-8'))
SUBS = json.load(open(pjoin(R, 'review', 'v1', f'subs_{VER}.json'), encoding='utf-8')); EV = json.load(open(pjoin(R, 'fx', 'G_v1', 'ae', 'events.json'), encoding='utf-8'))
RP = R.replace('\\', '/') + '/'
cid = [0]; files = {}
def clip(name, path, start, end, inn, fdur, alpha=False, scale=None):
    cid[0] += 1; n = end - start
    if path in files: fx = f'<file id="{files[path]}"/>'
    else:
        files[path] = f'file-{len(files) + 1}'
        fx = (f'<file id="{files[path]}"><name>{escape(path.rsplit("/", 1)[1])}</name><pathurl>{url(path)}</pathurl><rate><timebase>{FR}</timebase></rate><duration>{fdur}</duration>'
              f'<media><video><samplecharacteristics><rate><timebase>{FR}</timebase></rate><width>1920</width><height>1080</height>{"<alpha>straight</alpha>" if alpha else ""}</samplecharacteristics></video></media></file>')
    mo = ''
    if scale:
        s0, s1 = scale
        mo = (f'<filter><effect><name>Basic Motion</name><effectid>basic</effectid><effectcategory>motion</effectcategory><effecttype>motion</effecttype><mediatype>video</mediatype>'
              f'<parameter><parameterid>scale</parameterid><name>Scale</name><valuemin>0</valuemin><valuemax>1000</valuemax><value>{s0}</value>'
              f'<keyframe><when>{inn}</when><value>{s0}</value></keyframe><keyframe><when>{inn + n}</when><value>{s1:.2f}</value></keyframe></parameter></effect></filter>')
    return (f'<clipitem id="clip-{cid[0]}"><name>{escape(name)}</name><enabled>TRUE</enabled><duration>{fdur}</duration><rate><timebase>{FR}</timebase></rate>'
            f'<start>{start}</start><end>{end}</end><in>{inn}</in><out>{inn + n}</out>{fx}{mo}</clipitem>')
V1 = []; END = int(round(E['END'] * FR))
# 2026-11-03：焦点虚实衔接（bridges.py v2 写 pkg_<ver>/focus.json）用到的镜头换用 source/conform_fz/ 里的同名虚实版；第一次出片 run_episode 会清空这个清单
_fp = pjoin(R, f'pkg_{VER}', 'focus.json'); FZ = {x['file'] for x in json.load(open(_fp, encoding='utf-8')).get('files', [])} if os.path.exists(_fp) else set()
def CF(fn): return f"{RP}source/{'conform_fz' if fn in FZ and os.path.exists(pjoin(R, 'source', 'conform_fz', fn)) else 'conform'}/{fn}"
if FZ: print('focus 虚实版', sorted(FZ), flush=True)
for s in E['segs']:
    n = s['f1'] - s['f0']
    if s['kind'] == 'broll': V1.append(clip(f"{s['p']}_{s['ref']}", CF(s['file']), s['f0'], s['f1'], 0, n, scale=(100, 100 * (1 + 0.015 * n / FR))))
    elif s['kind'] == 'host': V1.append(clip(f"{s['p']}_{s['ar']}_{s['framing']}", CF(s['file']), s['f0'], s['f1'], 0, n))
    else:
        sp = EV[s['gfx']]['span']; total = math.ceil((sp[1] - sp[0]) * FR - 1e-6); inn = max(0, s['f0'] - int(round(sp[0] * FR)))
        if inn + n > total: print('gfx short', s['gfx'], inn + n - total, 'frames')
        # 停留超过 8 s 的图形加 0.5%/s 的慢推（qa：长时间静止；只放大不平移，字幕区留边）
        V1.append(clip(f"{s['p']}_{s['gfx']}", f"{RP}fx/G_v1/{s['file']}", s['f0'], s['f1'], inn, total, scale=(100, 100 * (1 + 0.005 * n / FR)) if n > 8 * FR else None))
V2 = []; V5 = []   # 3.0：人名条（kwn）单独一条轨，免得和关键词时间重叠
for k in KW:
    a = int(round(k['t0'] * FR)); n = int(round((k['t1'] - k['t0']) * FR)); (V5 if k['kind'] == 'kwn' else V2).append(clip(k['file'][:-4], f"{RP}pkg_{VER}/{k['file']}", a, a + n, 0, n, alpha=True))
V3 = []
for s in SUBS:
    a = int(round(s['t0'] * FR)); b = int(round(s['t1'] * FR))
    if b > a: V3.append(clip(s['text'], f"{RP}sub_{VER}/{s['file']}", a, b, 0, b - a + 30, alpha=True))
V4 = []   # 图形与实拍之间亮度大跳的漏光桥接（cut-continuity 第 5 条；005 v1.4 做法），pkg_<ver>/bridges.json 由 bridges.py 生成
BRP = pjoin(R, f'pkg_{VER}', 'bridges.json')
if os.path.exists(BRP):
    for k in json.load(open(BRP, encoding='utf-8')): V4.append(clip('bridge_' + str(k['f0']), f"{RP}pkg_{VER}/{k['file']}", k['f0'], k['f0'] + k['n'], 0, k['n'], alpha=True))
def track(items): return '<track>' + ''.join(items) + '<enabled>TRUE</enabled><locked>FALSE</locked></track>'
fmt = (f'<format><samplecharacteristics><rate><timebase>{FR}</timebase><ntsc>FALSE</ntsc></rate><width>1920</width><height>1080</height>'
       f'<pixelaspectratio>square</pixelaspectratio><fielddominance>none</fielddominance></samplecharacteristics></format>')
x = (f"<?xml version='1.0' encoding='UTF-8'?>\n<xmeml version=\"5\"><sequence id=\"seq-1\"><name>{escape(SEQ)}</name><duration>{END}</duration>"
     f"<rate><timebase>{FR}</timebase><ntsc>FALSE</ntsc></rate><media><video>{fmt}{track(V1)}{track(V2)}{track(V3)}{track(V4) if V4 else ''}{track(V5) if V5 else ''}</video><audio/></media></sequence></xmeml>")
open(pjoin(R, 'review', 'v1', f'full_{VER}.xml'), 'w', encoding='utf-8').write(x); print('XML V1', len(V1), 'V2', len(V2), 'V3', len(V3), 'V4', len(V4), 'V5', len(V5), 'END', END, flush=True)
# ================= 调色 =================
shots = []; block = 0; prev = None
for s in E['segs']:
    if s['kind'] == 'gfx': prev = None; continue
    kind = 'ar' if s['kind'] == 'host' else ('mod' if s['series'] in ('新片场', 'Pexels') else 'anc')   # 现代实拍系列与 cands.py 的 MODERN 一致
    if kind != prev: block += 1
    prev = kind; shots.append(dict(name=s['file'], track=1, start=s['f0'], end=s['f1'], rel='source/conform/' + s['file'], inn=0, scene=kind, kind=kind, k=s['p'], block=block))
def frames(fn, t0, n, k=6, w=320, h=180):
    fr = []
    for i in range(k):
        tt = (t0 + (n - 1) * (i + 0.5) / k) / 30
        raw = subprocess.run([FF, '-v', 'error', '-ss', f'{tt:.3f}', '-i', fn, '-frames:v', '1', '-vf', f'scale={w}:{h}', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
        if len(raw) == w * h * 3: fr.append(np.frombuffer(raw, np.uint8).reshape(h, w, 3) / 255.)
    return np.stack(fr)
P = []
for s in shots:
    x = frames(pjoin(R, s['rel']), s['inn'], s['end'] - s['start']); mx = x.max(-1); mn = x.min(-1); S = (mx - mn) / np.maximum(mx, 1e-6)
    m = (S < 0.25) & (mx > 0.2) & (mx < 0.85)
    if m.sum() < 500: m = (mx > 0.15) & (mx < 0.9)
    rgb = x[m].mean(0); tgt = np.array([1.05, 1.0, 0.95]) * rgb[1]; gain = np.clip(1 + 0.6 * (tgt / rgb - 1), 0.85, 1.18)
    y = (x * gain).clip(0, 1) @ np.array([0.2126, 0.7152, 0.0722]); b, w = np.percentile(y, 1.0), np.percentile(y, 99.5)
    P.append(dict(s, gain=gain.tolist(), b=float(b), w=float(w), mean=float(y.mean())))
for p in P:
    b = min(p['b'], 0.06); w = max(p['w'], 0.80); sl = float(np.clip((0.90 - 0.015) / (w - b), 0.85, 1.35)); p['B'] = b; p['SL'] = sl; p['m2'] = float(np.clip((p['mean'] - b) * sl + 0.015, 0.05, 0.95))
for blk in sorted(set(p['block'] for p in P)):
    grp = [p for p in P if p['block'] == blk]; med = float(np.median([p['m2'] for p in grp]))
    for p in grp:
        low = p['scene'] == 'anc' and p['m2'] < 0.2; tg = p['m2'] if low else p['m2'] + 0.5 * (med - p['m2'])
        p['gam'] = float(np.clip(np.log(tg) / np.log(p['m2']), 0.8, 1.25)); p['low'] = low
for p in P: p['slope'] = [g * p['SL'] for g in p['gain']]; p['offset'] = 0.015 - p['B'] * p['SL']; p['power'] = p['gam']
print('B2 done', len(P), flush=True)
Wt = np.array([0.2126, 0.7152, 0.0722])
def grade(x, sl, off, pw, sat):
    y = np.clip(x * np.array(sl) + off, 0, 1) ** pw; Y = (y @ Wt)[..., None]; return np.clip(Y + sat * (y - Y), 0, 1)
def stats(y):
    Y = y @ Wt; m = (Y > 0.15) & (Y < 0.85)
    if m.sum() < 200: m = Y > 0.05
    cb = (y[..., 2] - Y) / 1.8556; cr = (y[..., 0] - Y) / 1.5748; return dict(Y=float(Y.mean()), S=float(np.sqrt(cb[m] ** 2 + cr[m] ** 2).mean()), Wm=float((cr[m] - cb[m]).mean()))
B = P
for b in B:
    b['x'] = frames(pjoin(R, b['rel']), b['inn'], b['end'] - b['start'], w=160, h=90); b['sat'] = 1.0
    hi = float((b['x'].min(-1) > 0.92).mean()); b['hi'] = round(hi, 3)
    if hi > 0.03 and b['slope'][2] / b['slope'][0] > 1.08:
        cap = 1.0 if hi > 0.10 else 1.08; g0 = np.array(b['gain'])
        for a_ in np.linspace(1, 0, 41):
            g = 1 + a_ * (g0 - 1)
            if g[2] / g[0] <= cap: break
        b['gain'] = g.tolist(); b['slope'] = [v * b['SL'] for v in g]; b['hl_guard'] = round(float(a_), 3)
    b['st0'] = stats(grade(b['x'], b['slope'], b['offset'], b['power'], 1.0))
epS = float(np.median([b['st0']['S'] for b in B])); epW = float(np.median([b['st0']['Wm'] for b in B]))
for blk in sorted(set(b['block'] for b in B)):
    g = [b for b in B if b['block'] == blk]; tS = 0.5 * float(np.median([b['st0']['S'] for b in g])) + 0.5 * epS; tW = 0.5 * float(np.median([b['st0']['Wm'] for b in g])) + 0.5 * epW
    for b in g:
        s0 = b['st0']; b['sat'] = float(np.clip((tS / max(s0['S'], 1e-3)) ** 0.5, 0.85, 1.18)); best = (9, 1.0)
        for f in np.linspace(0.96, 1.04, 33):
            sl = [b['slope'][0] * f, b['slope'][1], b['slope'][2] / f]; wv = stats(grade(b['x'], sl, b['offset'], b['power'], b['sat']))['Wm']
            d = abs(wv - (s0['Wm'] + 0.5 * (tW - s0['Wm'])))
            if d < best[0]: best = (d, float(f))
        b['wf'] = best[1]; b['slope'] = [b['slope'][0] * best[1], b['slope'][1], b['slope'][2] / best[1]]; b['st1'] = stats(grade(b['x'], b['slope'], b['offset'], b['power'], b['sat']))
B.sort(key=lambda b: b['start']); cuts = []
for a, c in zip(B, B[1:]):
    if a['end'] != c['start'] or a['block'] == c['block']: continue
    d = c['st1']['Y'] - a['st1']['Y']
    if abs(d) <= 0.15 or a.get('low') or c.get('low'): cuts.append(dict(at=c['start'], dY=round(d, 3), done=False)); continue
    for s_, sign in ((a, 1), (c, -1)):
        tg = s_['st1']['Y'] + sign * 0.25 * d; s_['power'] = float(np.clip(s_['power'] * np.log(max(tg, 0.03)) / np.log(max(s_['st1']['Y'], 0.03)), 0.8, 1.25))
    cuts.append(dict(at=c['start'], dY=round(d, 3), done=True))
LUTP = pjoin(VP('lut_dir'), style_lut_rel('look_v2.cube'))
if os.path.exists(LUTP):
    L = [l.split() for l in open(LUTP) if l.strip() and not l.startswith('#')]; size = int([l for l in L if l[0] == 'LUT_3D_SIZE'][0][1])
    cube = np.array([list(map(float, l)) for l in L if len(l) == 3 and l[0][0] in '0123456789-.'])[-size ** 3:].reshape(size, size, size, 3)
    def lut(y):
        q = np.clip(y, 0, 1) * (size - 1); i0 = np.floor(q).astype(int); i1 = np.minimum(i0 + 1, size - 1); f = q - i0; out = 0
        for db_ in (0, 1):
            for dg in (0, 1):
                for dr in (0, 1):
                    ib = i1[..., 2] if db_ else i0[..., 2]; ig = i1[..., 1] if dg else i0[..., 1]; ir = i1[..., 0] if dr else i0[..., 0]
                    wv = (f[..., 2] if db_ else 1 - f[..., 2]) * (f[..., 1] if dg else 1 - f[..., 1]) * (f[..., 0] if dr else 1 - f[..., 0]); out = out + cube[ib, ig, ir] * wv[..., None]
        return out
    fin = lambda b, sl, off, pw: float((lut(grade(b['x'], sl, off, pw, b['sat'])) @ Wt).mean())
    for b in B:
        m0 = fin(b, b['slope'], b['offset'], b['power']); b['final_Y0'] = round(m0, 3)
        if m0 >= 0.12: continue
        sl = np.array(b['slope']); mid = sl.mean()
        for a_ in np.linspace(1, 0, 41):
            s2 = mid + a_ * (sl - mid)
            if s2[2] <= s2[0] * 1.0001: break
        sl = s2.tolist(); off = max(b['offset'], 0.005); pw0 = b['power']
        for k_ in np.linspace(1.0, 0.55, 46):
            m = fin(b, sl, off, pw0 * k_)
            if m >= 0.14: break
        b.update(slope=sl, offset=off, power=float(pw0 * k_), dark_lift=dict(Y0=round(m0, 3), Y1=round(m, 3), k=round(float(k_), 3)))
else: print('LUT not found, dark lift skipped', LUTP)
for b in B: b['st2'] = stats(grade(b['x'], b['slope'], b['offset'], b['power'], b['sat'])); del b['x']
json.dump(B, open(pjoin(R, 'review', 'v1', f'b3_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('B3 done', len(B), 'dark_lift', sum('dark_lift' in b for b in B), 'cuts adjusted', sum(c['done'] for c in cuts), 'of', len(cuts), flush=True)
# 2026-11-03 调色规则钩子（008 v1.4 返工）：plan_v1.json 有 "grade_rules"（相对工程根的规则文件路径）就在上面自动 B2/B3 之后调 graderules.py 按规则改 b3，
#   pass2 重跑本脚本时也会再套一次，手工调色不再被冲掉；没有这个字段就照旧。规则文件不存在或没套成 → 退出码非 0（出片链停）。格式见 graderules.py 文件头。
_pl = pjoin(R, 'production', 'plan_v1.json'); GR = json.load(open(_pl, encoding='utf-8')).get('grade_rules') if os.path.exists(_pl) else None
if GR:
    _gp = GR if os.path.isabs(GR) else pjoin(R, GR)
    if not os.path.exists(_gp): sys.exit(f'plan_v1.json 的 grade_rules 指向的调色规则文件不存在：{_gp}')
    sys.stdout.flush(); _rc = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'graderules.py'), R, VER, _gp, '--lut', LUTP]).returncode
    if _rc: sys.exit(f'调色规则 {_gp} 没套成（graderules.py 退出码 {_rc}）')
