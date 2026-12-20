# 调色规则钩子（2026-11-03，008 v1.4 返工起）：在 xmlgrade 自动 B2/B3 之后，按本期调色规则文件改 review/v1/b3_<ver>.json 的逐镜 CDL。
# 谁调：xmlgrade.py 末尾读 production/plan_v1.json 的 "grade_rules"（相对工程根的路径，如 "production/grade8_v14.json"），有就调本脚本；没有这个字段就照旧（结果和以前逐字节一样）。
#   所以 run_episode 的 xml 步和 pass2 的 xml(2) 都会自动套上，不会被 pass2 冲掉。规则文件不存在或本脚本出错 → xmlgrade 退出码非 0，出片链停。
# 规则文件格式（沿用 008 剪辑包装的 production/grade8_v14.json；各节都可省，键名以 _ 开头的是说明）：
#   doc    {"series": [系列名前缀…], "except_md5": [md5 前 6 位…], "mul": 0.85, "max": 0.9}   ① 这些系列的实拍饱和 ×mul、封顶 max
#   adj    {"pull": 0.3, "fmin": 0.97, "fmax": 1.03, "skip_gfx": [图形键…]}                 ② 和全屏图形相邻的实拍，冷暖往图形边上那一帧拉 pull，暖系数限 fmin–fmax
#   groups {"组名": [md5 前 6 位…]} + "group_pull": 0.5                                      ③ 同组饱和取组中位，亮度往组中位拉 group_pull（改 power）
#   luma   {"<起始帧>": ±0–255 灰度}                                                          ④ 指定镜头（按剪辑表起始帧）亮度加减，成片口径（CDL + 风格 LUT 之后）
# 算法和 008 production/scripts/grade8_v14.py 相同（同输入逐数值一致）；量的是 CDL + 风格 LUT 之后的样子。每镜记 "grade8": {before, after, rules}，
#   grade8_v14.py 见到这个标记不会再叠一遍；本脚本见到也不叠。改前的 b3 存 tmp/b3_<ver>_调色规则前.json，套了哪些写 tmp/grade_rules_<ver>.txt。
# 用法：python graderules.py <工程根> <ver> <规则文件> [--lut <风格LUT.cube>] [--b3 <输入b3>] [--dry <输出.json>]
#   --lut 不给就用本机 lut_dir 下的频道风格 LUT（由 _xplat.style_lut_rel('look_v2.cube') 解析，和 xmlgrade 一样）；找不到 LUT 就按不套 LUT 量，并打印提示。
import json, sys, os, subprocess, shutil, numpy as np
a = sys.argv[1:]; opt = {}
while len(a) > 3 and a[-2].startswith('--'): opt[a[-2]] = a[-1]; a = a[:-2]
if len(a) != 3: sys.exit('用法：python graderules.py <工程根> <ver> <规则文件> [--lut 风格LUT] [--b3 输入b3] [--dry 输出.json]')
R = a[0].rstrip('\\/'); VER = a[1]; RULES = a[2]; DRY = opt.get('--dry')
J = lambda *p: os.path.join(R, *p)
if not os.path.isabs(RULES): RULES = J(*RULES.replace('\\', '/').split('/'))
if not os.path.exists(RULES): sys.exit(f'调色规则文件不存在：{RULES}')
CFG = json.load(open(RULES, encoding='utf-8'))
unk = [k for k in CFG if not k.startswith('_') and k not in ('doc', 'adj', 'groups', 'group_pull', 'luma')]
if unk: sys.exit(f'调色规则文件里有不认识的节 {unk}（只认 doc / adj / groups / group_pull / luma）')
BP = opt.get('--b3') or J('review', 'v1', f'b3_{VER}.json')
B = json.load(open(BP, encoding='utf-8')); E = json.load(open(J('review', 'v1', f'edl_{VER}.json'), encoding='utf-8'))['segs']; EV = json.load(open(J('fx', 'G_v1', 'ae', 'events.json'), encoding='utf-8'))
if any(b.get('grade8') for b in B): sys.exit('b3 已经套过调色规则（有 grade8 标记），不叠加（要重做先重跑 xmlgrade）')
LUTP = opt.get('--lut')
if not LUTP:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from _xplat import VP, pjoin, style_lut_rel
    LUTP = pjoin(VP('lut_dir'), style_lut_rel('look_v2.cube'))
Wt = np.array([0.2126, 0.7152, 0.0722])
if os.path.exists(LUTP):
    L = [l.split() for l in open(LUTP) if l.strip() and not l.startswith('#')]; N = int([l for l in L if l[0] == 'LUT_3D_SIZE'][0][1])
    CUBE = np.array([list(map(float, l)) for l in L if len(l) == 3 and l[0][0] in '0123456789-.'])[-N ** 3:].reshape(N, N, N, 3)
    def lut(y):
        q = np.clip(y, 0, 1) * (N - 1); i0 = np.floor(q).astype(int); i1 = np.minimum(i0 + 1, N - 1); f = q - i0; out = 0
        for db in (0, 1):
            for dg in (0, 1):
                for dr in (0, 1):
                    ib = i1[..., 2] if db else i0[..., 2]; ig = i1[..., 1] if dg else i0[..., 1]; ir = i1[..., 0] if dr else i0[..., 0]
                    w = (f[..., 2] if db else 1 - f[..., 2]) * (f[..., 1] if dg else 1 - f[..., 1]) * (f[..., 0] if dr else 1 - f[..., 0]); out = out + CUBE[ib, ig, ir] * w[..., None]
        return out
else:
    print('调色规则：找不到风格 LUT，按不套 LUT 量', LUTP, flush=True); lut = lambda y: y
def grade(x, b):
    y = np.clip(x * np.array(b['slope']) + b['offset'], 0, 1) ** b['power']; Y = (y @ Wt)[..., None]; return np.clip(Y + b['sat'] * (y - Y), 0, 1)
def stats(y):
    Y = y @ Wt; m = (Y > 0.15) & (Y < 0.85)
    if m.sum() < 200: m = Y > 0.05
    cb = (y[..., 2] - Y) / 1.8556; cr = (y[..., 0] - Y) / 1.5748; return dict(Y=float(Y.mean()), S=float(np.sqrt(cb[m] ** 2 + cr[m] ** 2).mean()), Wm=float((cr[m] - cb[m]).mean()))
VS = [['-fps_mode', 'passthrough'], ['-vsync', '0']]   # 逐帧号取帧不补帧：新版 ffmpeg 只认 -fps_mode，旧版（4.x）只认 -vsync；避免旧参数在新版 Windows ffmpeg 上取不到帧
def frames(f, ks, w=160, h=90):
    sel = '+'.join(f'eq(n\\,{k})' for k in ks)
    for v in list(VS):
        r = subprocess.run(['ffmpeg', '-v', 'error', '-i', f, '-vf', f'select={sel},scale={w}:{h}', *v, '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True)
        if r.returncode == 0 or b'nrecognized option' not in r.stderr: break
        VS.remove(v)   # 这版 ffmpeg 不认这个写法，以后不再试
    raw = r.stdout; n = len(raw) // (w * h * 3)
    if not n: sys.exit(f'调色规则：取不到帧 {f}：{r.stderr[-300:].decode("utf-8", "replace")}')
    return np.frombuffer(raw[:n * w * h * 3], np.uint8).reshape(n, h, w, 3) / 255.
def shot_x(b): n = b['end'] - b['start']; return frames(J('source', 'conform', b['name']), [int((n - 1) * (i + 0.5) / 6) for i in range(6)])
def gfx_edge(s, tail):
    off = s['f0'] - int(round(EV[s['gfx']]['span'][0] * 30)); n = s['f1'] - s['f0']; k = off + n - 1 if tail else off
    return frames(J('fx', 'G_v1', s['file']), [k])
by = {b['start']: b for b in B}; idx = {s['f0']: i for i, s in enumerate(E)}; log = []; miss = []
X = {b['start']: shot_x(b) for b in B}
fin = lambda b: stats(lut(grade(X[b['start']], b)))
for b in B: b['_f0'] = fin(b)
# ① 指定系列实拍降饱和
D = CFG.get('doc')
if D:
    for b in B:
        s = E[idx[b['start']]]
        if s['kind'] == 'broll' and str(s.get('series', '')).startswith(tuple(D['series'])) and s.get('md5', '')[:6] not in D.get('except_md5', []):
            old = b['sat']; b['sat'] = min(old * D['mul'], D['max']); log.append(f"① 系列降饱和 {b['name']} sat {old:.3f}→{b['sat']:.3f}")
# ② 和全屏图形相邻：白平衡往图形冷暖拉
A = CFG.get('adj')
if A:
    for b in B:
        i = idx[b['start']]; nb = [(E[i - 1], True)] if i > 0 and E[i - 1]['kind'] == 'gfx' else []
        if i + 1 < len(E) and E[i + 1]['kind'] == 'gfx': nb.append((E[i + 1], False))
        nb = [(g, t) for g, t in nb if g['gfx'] not in A.get('skip_gfx', [])]
        if not nb or E[i]['kind'] != 'broll': continue
        gw = float(np.mean([stats(gfx_edge(g, t))['Wm'] for g, t in nb])); cur = fin(b)['Wm']; tgt = cur + A['pull'] * (gw - cur); best = (9, 1.0)
        for f in np.linspace(A['fmin'], A['fmax'], 25):
            t = dict(b, slope=[b['slope'][0] * f, b['slope'][1], b['slope'][2] / f]); d = abs(fin(t)['Wm'] - tgt)
            if d < best[0]: best = (d, float(f))
        f = best[1]; b['slope'] = [b['slope'][0] * f, b['slope'][1], b['slope'][2] / f]
        log.append(f"② 图形相邻 {b['name']}（{'/'.join(g['gfx'] for g, _ in nb)} Wm {gw:+.3f}）Wm {cur:+.3f}→{fin(b)['Wm']:+.3f} 暖系数 {f:.3f}")
# ③ 同组统一（按 md5 前 6 位列组）：饱和取组中位，亮度往组中位拉 group_pull（改 power）
def fit_Y(b, tg):
    lo, hi = 0.6, 1.5
    for _ in range(30):
        mid = (lo + hi) / 2; y = fin(dict(b, power=b['power'] * mid))['Y']
        if y > tg: lo = mid
        else: hi = mid
    b['power'] = b['power'] * (lo + hi) / 2
for name, md5s in CFG.get('groups', {}).items():
    g = [b for b in B if E[idx[b['start']]].get('md5', '')[:6] in md5s]
    if len(g) < 2: miss.append(f'③ {name} 剪辑表里只找到 {len(g)} 镜，不做'); continue
    ms = float(np.median([b['sat'] for b in g])); my = float(np.median([fin(b)['Y'] for b in g]))
    for b in g:
        y0 = fin(b)['Y']; s0 = b['sat']; b['sat'] = ms; fit_Y(b, y0 + CFG['group_pull'] * (my - y0)); log.append(f"③ {name} {b['name']} sat {s0:.3f}→{ms:.3f} Y {y0:.3f}→{fin(b)['Y']:.3f}")
# ④ 指定镜头亮度（0–255 灰度，成片口径）
for f0, d in CFG.get('luma', {}).items():
    b = by.get(int(f0))
    if not b: miss.append(f'④ 剪辑表里没有起始帧 f{f0} 的实拍 / 主持人镜头'); continue
    y0 = fin(b)['Y']; fit_Y(b, y0 + d / 255.); log.append(f"④ {b['name']} f{f0} Y {y0 * 255:.1f}→{fin(b)['Y'] * 255:.1f}（目标 {d:+d}）")
rn = os.path.relpath(RULES, R) if os.path.splitdrive(RULES)[0].lower() == os.path.splitdrive(R)[0].lower() else RULES
for b in B:
    f1 = fin(b); b['grade8'] = dict(before=b.pop('_f0'), after=f1, rules=rn.replace('\\', '/'))
txt = [f'调色规则 {rn}（{VER}）：套了 {len(log)} 处'] + log + [f'没套上：{m}' for m in miss]
if not DRY:
    os.makedirs(J('tmp'), exist_ok=True); shutil.copy2(BP, J('tmp', f'b3_{VER}_调色规则前.json'))
    json.dump(B, open(BP, 'w', encoding='utf-8'), ensure_ascii=False, indent=1); open(J('tmp', f'grade_rules_{VER}.txt'), 'w', encoding='utf-8').write('\n'.join(txt) + '\n')
else: json.dump(B, open(DRY, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('\n'.join(txt)); print('grade_rules done', len(log), '处', flush=True)
