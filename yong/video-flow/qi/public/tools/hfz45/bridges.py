# 切点亮度大跳 ≥45 的地方加 16 帧暖色漏光闪白桥接（005 v1.4 做法，cut-continuity 第 5 条：过渡要有动机，全片只这一种）
# 用法：python bridges.py <工程根> <ver> <qa continuity.json> [最小亮度跳，默认 45]  → pkg_<ver>/bridges.json（+ 复制栏目的 bridge_flash.mov）、pkg_<ver>/focus.json（+ source/conform_fz/ 虚实版素材）
# 门槛 45（2026-10-26）：>25 全桥接时 006 有 37 处，平均 16 s 一闪，闪白成了花活；只桥最刺眼的一半（与 005 的 14 处同量级），其余 25–45 的跳变写进报警结论
# v2（2026-11-03 开发，008 v1.3 bridges8_extra 收进工具）：
#   ①原来只桥“图形↔实拍”，实拍接实拍（补充画面↔补充画面、补充画面↔主持人）的大跳不处理 → 现在也桥；主持人接主持人（同一次出镜里的剪口，要的是顺接）不桥。
#   ②plan_v1.json 的 bridges（可选）：{"add": [秒…] 这几个切点不论亮度都加闪白（bridges8_extra 的 CUTS），"skip": [秒…] 不加，"focus": [秒…] 改用焦点虚实衔接}
#   ③焦点虚实衔接（可选桥，暗场↔亮主持人这类用）：前镜末 6 帧由实到虚、后镜头 7 帧由虚到实；做法是把这两个镜头的素材另存一份虚实版到 source/conform_fz/（同名），
#     xmlgrade 读 pkg_<ver>/focus.json 换用虚实版（调色按时间线位置套，不受影响）。用了焦点衔接的切点不再加闪白。只在 plan 写了的切点做；工具只把“一侧是主持人、亮度跳 ≥25”的切点列成候选。
import json, sys, shutil, os, subprocess
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, ffmpeg_bin, default_column_key  # 本机路径只从 qi/private/config/<电脑名>.json 读
FF, FP = ffmpeg_bin('ffmpeg'), ffmpeg_bin('ffprobe')
R = norm_root(sys.argv[1]); VER = sys.argv[2]; C = json.load(open(sys.argv[3], encoding='utf-8')); FR = 30; TH = float(sys.argv[4]) if len(sys.argv) > 4 else 45
E = json.load(open(pjoin(R, 'review', 'v1', f'edl_{VER}.json'), encoding='utf-8'))['segs']
_plp = pjoin(R, 'production', 'plan_v1.json')
PB = json.load(open(_plp, encoding='utf-8')).get('bridges', {}) if os.path.exists(_plp) else {}
SRC = os.path.join(VP('column_assets', default_column_key()), '包装', 'bridge_flash.mov')   # 栏目共用的 16 帧暖色漏光闪白（005 v1.4 做的）
DST = pjoin(R, f'pkg_{VER}', 'bridge_flash.mov')   # 2026-10-28 修：原来 DST 写在上一行注释里，没定义（Codex 测试 F19）
os.makedirs(os.path.dirname(DST), exist_ok=True)
if not os.path.exists(DST): shutil.copy(SRC, DST)
def seg_at(t): return next((s for s in E if s['t0'] <= t < s['t1']), None)
def near(t, lst): return any(abs(t - x) < 0.2 for x in lst)
def tag(s): return s.get('gfx') or s['kind']
out = []; focus = []; cand = []
for c in C['cuts']:
    a, b = seg_at(c['t'] - 0.05), seg_at(c['t'] + 0.05)
    if not a or not b or a is b: continue
    pair = f"{tag(a)}→{tag(b)}"; f = b['f0']
    if near(c['t'], PB.get('focus', [])):
        if a['kind'] == 'gfx' or b['kind'] == 'gfx': print('focus 只做实拍/主持人之间（图形自带动画）：', c['t'], pair); continue
        focus.append(dict(cut=round(c['t'], 3), f=f, a=a['file'], b=b['file'], tail=6, head=7, dL=c['dL'], pair=pair)); continue
    if (a['kind'] == 'host' or b['kind'] == 'host') and a['kind'] != b['kind'] and c['dL'] >= 25: cand.append(f"{c['t']:.2f} {pair} dL {c['dL']}")
    if near(c['t'], PB.get('skip', [])): print('plan skip', c['t'], pair); continue
    forced = near(c['t'], PB.get('add', []))
    if c['dL'] < TH and not forced: continue
    if a['kind'] == b['kind'] and a['kind'] in ('host', 'gfx') and not forced: continue   # 主持人接主持人（同一次出镜里的剪口要顺接）、图形接图形（AE 自带转场）不闪
    out.append(dict(file='bridge_flash.mov', f0=f - 8, n=16, kind='bridge', dir=f'pkg_{VER}', cut=round(c['t'], 3), dL=c['dL'],
                    pair=pair + ('（plan add）' if forced and c['dL'] < TH else '' if (a['kind'] == 'gfx') != (b['kind'] == 'gfx') else '（实拍接实拍）')))
json.dump(out, open(pjoin(R, f'pkg_{VER}', 'bridges.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
# ---- 焦点虚实衔接：同一个素材可能前接一个、后接一个，合并后一次出
def fz_render(fn, tail, head, smax=float(os.environ.get('FOCUS_SIGMA', '14'))):
    import cv2
    src = pjoin(R, 'source', 'conform', fn); dd = pjoin(R, 'source', 'conform_fz'); os.makedirs(dd, exist_ok=True); dst = os.path.join(dd, fn)
    n = int(subprocess.run([FP, '-v', 'error', '-count_frames', '-select_streams', 'v:0', '-show_entries', 'stream=nb_read_frames', '-of', 'csv=p=0', src], capture_output=True, text=True).stdout.strip())
    sig = {}
    for i in range(tail): sig[n - tail + i] = max(sig.get(n - tail + i, 0), smax * ((i + 1) / tail) ** 2)   # 末 tail 帧：由实到虚（缓入）
    for j in range(head): sig[j] = max(sig.get(j, 0), smax * (1 - j / head) ** 2)                      # 头 head 帧：由虚到实（缓出）
    rd = subprocess.Popen([FF, '-v', 'error', '-i', src, '-f', 'rawvideo', '-pix_fmt', 'rgb48le', '-'], stdout=subprocess.PIPE)
    wr = subprocess.Popen([FF, '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb48le', '-s', '1920x1080', '-r', str(FR), '-i', '-', '-c:v', 'prores_ks', '-profile:v', '3', '-pix_fmt', 'yuv422p10le', dst], stdin=subprocess.PIPE)
    sz = 1920 * 1080 * 6; k = 0
    while True:
        buf = rd.stdout.read(sz)
        if len(buf) < sz: break
        if sig.get(k, 0) > 0.3:
            fr = np.frombuffer(buf, np.uint16).reshape(1080, 1920, 3); buf = cv2.GaussianBlur(fr, (0, 0), sig[k]).tobytes()
        wr.stdin.write(buf); k += 1
    rd.wait(); wr.stdin.close(); wr.wait()
    return dict(file=fn, frames=k, blurred={str(x): round(v, 2) for x, v in sorted(sig.items())})
need = {}
for x in focus:
    need.setdefault(x['a'], [0, 0])[0] = x['tail']; need.setdefault(x['b'], [0, 0])[1] = x['head']
fz = [fz_render(fn, t, h) for fn, (t, h) in need.items()]
json.dump(dict(cuts=focus, files=fz), open(pjoin(R, f'pkg_{VER}', 'focus.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
big = [c for c in C['cuts'] if c['dL'] > 25]
print('cuts', len(C['cuts']), 'jump>25', len(big), f'bridged (dL>={TH}, 不含主持人接主持人)', len(out), '其中实拍接实拍', sum('实拍接实拍' in x['pair'] for x in out), 'focus', len(focus), flush=True)
if cand: print('焦点虚实衔接候选（主持人一侧、亮度跳 ≥25；要用就写进 plan 的 bridges.focus）：' + '；'.join(cand), flush=True)
