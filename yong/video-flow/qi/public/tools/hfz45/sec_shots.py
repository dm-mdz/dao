"""逐镜二级调色（3.0 shu-color 二级；007 v1.1 起）：只给“有问题”的镜头单独出一个 LUT（风格 look_v2 之后再加二级），其余镜头照旧用 look_v2。
  量的是调色之后（CDL + look_v2）的样子，每镜 6 帧：
  肤色：只在检测到的人脸框里量（YuNet，分数 ≥0.9、脸宽 ≥28 px）；只修离群的（色相不在 8–34° 或饱和 >0.7），往最近的边界收。10-27 两期测试：检出 12+9 镜全是真脸，0 镜要修，默认开（SEC_SKIN=0 关）；中位色相离 26° 超过 7°，或中位饱和 >0.55 → 收拢肤色（强度随偏差）
  天空发青发亮：色相 170–240°、亮度 >0.55 的像素占 ≥4% 且平均饱和 >0.22 → 亮部降饱和、略压暗
  红太艳：色相 345–15°、饱和 >0.7 的像素占 ≥2% → 降一点饱和
  达芬奇接口建不了限定器（qualifier），所以二级做进 LUT，逐镜 SetLUT。
用法（PC，gpu-tools）：python sec_shots.py <工程根> <ver> <LUT 子目录名，如 sec_007>
  → <达芬奇 LUT 目录>/<style_lut_dir>/<子目录>/<起始帧>.cube（达芬奇 SetLUT 只认 lut_dir 下的相对路径，绝对路径返回 False，见 qi-color），同时备份到 <工程>/fx/lut/<子目录>/（工程自带，归档不丢；lut_dir 里按期分的子目录月底按清单清理）、review/v1/sec_<ver>.json（dv_build 读）、review/v1/sec_<ver>.jpg（前后对比）
"""
import json, sys, os, subprocess, shutil, numpy as np
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, load_font, ffmpeg_bin, style_lut_dir  # 本机路径只从 qi/private/config/<电脑名>.json 读
from secondary import rgb2hsv, sec, read_cube, apply_cube, P as P0
FF = ffmpeg_bin('ffmpeg')
R = norm_root(sys.argv[1]); VER = sys.argv[2]; SUB = sys.argv[3]
_lut_dir = style_lut_dir(); LD = os.path.join(VP('lut_dir'), _lut_dir)   # 只读频道风格 look_v2
os.makedirs(os.path.join(LD, SUB), exist_ok=True); OD = pjoin(R, 'fx', 'lut', SUB); os.makedirs(OD, exist_ok=True)   # 套用的在 lut_dir，备份在本期工程
_look = os.path.join(LD, 'look_v2.cube')
if not os.path.exists(_look):
    sys.exit(f'[sec_shots] 缺少频道风格 LUT：{_look}（请拷贝 {_lut_dir}/look_v2.cube 到本机 lut_dir）')
n, cube = read_cube(_look); B = json.load(open(pjoin(R, 'review', 'v1', f'b3_{VER}.json'), encoding='utf-8')); Wt = np.array([0.2126, 0.7152, 0.0722])
def frames(fn, nfr, k=6, w=640, h=360):
    fr = []
    for i in range(k):
        tt = ((nfr - 1) * (i + 0.5) / k) / 30
        raw = subprocess.run([FF, '-v', 'error', '-ss', f'{tt:.3f}', '-i', fn, '-frames:v', '1', '-vf', f'scale={w}:{h}', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
        if len(raw) == w * h * 3: fr.append(np.frombuffer(raw, np.uint8).reshape(h, w, 3) / 255.)
    return np.stack(fr)
def grade(x, b):
    y = np.clip(x * np.array(b['slope']) + b['offset'], 0, 1) ** b['power']; Y = (y @ Wt)[..., None]; return apply_cube(n, cube, np.clip(Y + b['sat'] * (y - Y), 0, 1))
import cv2
YN = VP('yunet_model')   # OpenCV 官方 YuNet（opencv_zoo，2023mar，227 KB）；10-27 用户同意装，测试通过才启用
FS = float(os.environ.get('SEC_FACE_SCORE', '0.9')); FW = int(os.environ.get('SEC_FACE_MIN', '28'))   # 10-27 测试：0.8/20 会把马、帘子、后脑勺当脸
SK_LO, SK_HI, SK_SAT = 8.0, 34.0, 0.70   # 只修离群的肤色（本栏目暖调，脸的色相中位 12–20°，按 26° 收会动掉七八成镜头）
DET = cv2.FaceDetectorYN.create(YN, '', (640, 360), 0.8, 0.3, 50) if os.path.exists(YN) and os.environ.get('SEC_SKIN', '1') == '1' else None
def faces(x):   # 肤色只在检测到的人脸里量（金色戏服、木头、水面的色相和肤色一样，按全画面量会误判；007 v1.1 第一版误判 23 镜、第二版 21 镜（制作记录 D017））
    if DET is None: return None
    out = []
    for i, f in enumerate(x):
        bgr = cv2.cvtColor((f * 255).astype(np.uint8), cv2.COLOR_RGB2BGR); DET.setInputSize((bgr.shape[1], bgr.shape[0]))
        _, det = DET.detect(bgr)
        for d in (det if det is not None else []):
            a, b, w, h, sc = int(d[0]), int(d[1]), int(d[2]), int(d[3]), float(d[-1])
            if sc < FS or w < FW: continue
            out.append((i, max(0, a + w // 5), max(0, b + h // 4), a + 4 * w // 5, b + 4 * h // 5))   # 只取脸中间（去掉头发、背景）
    return out
def measure(y, fb=None):
    h, s, v = rgb2hsv(y); N = h.size; m = {}
    if fb is None:   # 没有人脸检测（OpenCV 5 去掉了 Haar）时不做肤色：按色相量会把红袍、金色戏服、水面当成肤色（007 v1.1 两版都误判），宁可不调
        m['skin_frac'] = 0.0; m['faces'] = 'n/a'
    else:
        fm = np.zeros(h.shape, bool)
        for i, a, b, c, d in fb: fm[i, b:d, a:c] = True
        sk = fm & ((h >= 0) & (h <= 50)) & (s >= 0.12) & (s <= 0.8) & (v >= 0.2); m['skin_frac'] = float(sk.sum() / N); m['faces'] = len(fb)
        if sk.sum() > 200: m['skin_hue'] = float(np.median(h[sk])); m['skin_sat'] = float(np.median(s[sk]))
    sky = (h >= 170) & (h <= 240) & (v > 0.55); m['sky_frac'] = float(sky.sum() / N); m['sky_sat'] = float(s[sky].mean()) if sky.sum() else 0.0
    red = ((h >= 345) | (h <= 15)) & (s > 0.7) & (v > 0.2); m['red_frac'] = float(red.sum() / N); return m
TEST = []; out = {}; rows = []; F = load_font('ui', 18, fallback_ok=True)
for b in B:
    if b['kind'] == 'ar': continue   # 主持人（黑头罩、实景墙）不做二级
    x = frames(pjoin(R, b['rel']), b['end'] - b['start']); y = grade(x, b); fb = faces(y); m = measure(y, fb); P = dict(P0, skin_pull=0, sky_desat=0, sky_dark=0, red_desat=0, skin_lift=0, skin_sat_cap=1.0); why = []
    if 'skin_hue' in m and (not SK_LO <= m['skin_hue'] <= SK_HI or m['skin_sat'] > SK_SAT):
        tgt = min(max(m['skin_hue'], SK_LO + 4), SK_HI - 4); P.update(skin_hue=tgt, skin_pull=float(np.clip(abs(m['skin_hue'] - tgt) / 30, 0.15, 0.4)), skin_sat_cap=0.6, skin_lift=0.0); why.append(f"肤色 {m['skin_hue']:.0f}°/饱和 {m['skin_sat']:.2f}")
    if m['sky_frac'] >= 0.04 and m['sky_sat'] > 0.22:
        P.update(sky_desat=float(np.clip((m['sky_sat'] - 0.15) * 1.5, 0.15, 0.4)), sky_dark=0.05); why.append(f"青蓝亮部 {m['sky_frac']:.0%}/饱和 {m['sky_sat']:.2f}")
    if m['red_frac'] >= 0.02:
        P.update(red_desat=float(np.clip(m['red_frac'] * 4, 0.12, 0.3))); why.append(f"艳红 {m['red_frac']:.0%}")
    if os.environ.get('SEC_TEST') and fb:
        TEST.append((b, y, fb, m, list(why)))
    if not why: continue
    z = sec(y, P); m2 = measure(z, fb); name = f"{b['start']}.cube"
    g = np.linspace(0, 1, 33, dtype=np.float32); bb, gg, rr = np.meshgrid(g, g, g, indexing='ij')
    lut = sec(apply_cube(n, cube, np.stack([rr, gg, bb], -1)), P)
    lut_dst = os.path.join(LD, SUB, name); bk_dst = os.path.join(OD, name)
    with open(lut_dst, 'w') as f:
        f.write(f'# look_v2 + 逐镜二级 {b["name"]}: {"；".join(why)}\nLUT_3D_SIZE 33\n'); [f.write('%.6f %.6f %.6f\n' % tuple(v)) for v in lut.reshape(-1, 3)]
    shutil.copy(lut_dst, bk_dst)
    out[str(b['start'])] = dict(name=b['name'], t=round(b['start'] / 30, 2), lut=f'{_lut_dir}/{SUB}/{name}', backup=bk_dst, why=why, before={k: (round(v, 3) if isinstance(v, float) else v) for k, v in m.items()}, after={k: (round(v, 3) if isinstance(v, float) else v) for k, v in m2.items()},
                                params={k: round(v, 3) for k, v in P.items() if k != 'skin_hue'})
    if len(rows) < 24:
        a_ = (y[len(y) // 2][::2, ::2] * 255).astype(np.uint8); c_ = (z[len(z) // 2][::2, ::2] * 255).astype(np.uint8); row = Image.new('RGB', (650, 210), (20, 20, 20))
        row.paste(Image.fromarray(a_), (0, 28)); row.paste(Image.fromarray(c_), (330, 28)); ImageDraw.Draw(row).text((4, 4), f"{b['start'] / 30:.1f}s {'；'.join(why)}", font=F, fill=(255, 255, 255)); rows.append(row)
if os.environ.get('SEC_TEST'):   # 测试：只出判定图，不写 LUT 和 sec json
    tr = []
    for b, y, fb, m, why in TEST[:60]:
        i = max(set(k for k, *_ in fb), key=[k for k, *_ in fb].count); im = Image.fromarray((y[i] * 255).astype(np.uint8)).resize((480, 270)); d = ImageDraw.Draw(im)
        for k, a, c, e, g in fb:
            if k == i: d.rectangle([a * 0.75, c * 0.75, e * 0.75, g * 0.75], outline=(0, 255, 0), width=2)
        d.rectangle([0, 0, 480, 24], fill=(0, 0, 0)); d.text((4, 2), f"{b['start'] / 30:.1f}s 脸{m.get('faces')} 色相{m.get('skin_hue', -1):.0f} 饱和{m.get('skin_sat', -1):.2f} {'；'.join(w for w in why if w.startswith('肤色')) or '肤色不调'}", font=F, fill=(255, 255, 0)); tr.append(im)
    if tr:
        sh = Image.new('RGB', (480 * 4, 270 * ((len(tr) + 3) // 4)))
        for k, im in enumerate(tr): sh.paste(im, ((k % 4) * 480, (k // 4) * 270))
        sh.save(pjoin(R, 'tmp', f'sec_facetest_{VER}.jpg'), quality=85)
    sk = [r for r, (bb, *_r) in zip(rows, [(1,)] * len(rows))]
    if rows:
        cs = Image.new('RGB', (1300, 210 * ((len(rows) + 1) // 2)))
        for k, r in enumerate(rows): cs.paste(r, ((k % 2) * 650, (k // 2) * 210))
        cs.save(pjoin(R, 'tmp', f'sec_facetest_cmp_{VER}.jpg'), quality=85)
    print('face test shots', len(TEST), 'skin fix', sum(any(w.startswith('肤色') for w in t[4]) for t in TEST), flush=True); sys.exit(0)
json.dump(out, open(pjoin(R, 'review', 'v1', f'sec_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
if rows:
    cols = 2; sh = Image.new('RGB', (650 * cols, 210 * ((len(rows) + 1) // cols)), (0, 0, 0))
    for i, r in enumerate(rows): sh.paste(r, ((i % cols) * 650, (i // cols) * 210))
    sh.save(pjoin(R, 'review', 'v1', f'sec_{VER}.jpg'), quality=88)
print('sec shots', len(out), 'of', sum(b['kind'] != 'ar' for b in B), flush=True)
