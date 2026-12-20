"""二级调色（按色相限定的局部调整，做成 LUT 叠在风格 LUT 之后）：
  肤色：色相 5–50°、饱和度 0.12–0.75 的像素，色相往 26° 收拢（统一肤色、去掉偏红偏黄），饱和度封顶，略提亮
  天空 / 蓝：色相 185–240° 的亮部降饱和、略压暗（纪录片外景天空常发青发亮）
  高饱和红：色相 345–15°、饱和度 > 0.7 的降一点饱和（古装红衣、旗帜太艳）
每项都按色相、饱和度、亮度做柔和权重（不是硬选区），强度可调。
逐镜做法见 sec_shots.py（只给有问题的镜头单独出 LUT）。用法：
  python secondary.py lut <风格LUT.cube> <输出.cube> [--size 33]          生成“风格 + 二级”合成 LUT（二级在风格之后）
  python secondary.py preview <成片.mp4> <输出.jpg> <秒> [<秒> …]          从成片取帧，左右对比（左：现在；右：加二级）
"""
import os, sys, subprocess, numpy as np
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import load_font, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
FF = ffmpeg_bin('ffmpeg')
P = dict(skin_hue=26.0, skin_pull=0.45, skin_sat_cap=0.55, skin_lift=0.03,
         sky_desat=0.25, sky_dark=0.05, red_desat=0.18)

def rgb2hsv(x):
    r, g, b = x[..., 0], x[..., 1], x[..., 2]
    mx = x.max(-1); mn = x.min(-1); d = mx - mn + 1e-8
    h = np.where(mx == r, ((g - b) / d) % 6, np.where(mx == g, (b - r) / d + 2, (r - g) / d + 4)) * 60
    s = np.where(mx > 1e-6, (mx - mn) / (mx + 1e-8), 0); return h % 360, s, mx

def hsv2rgb(h, s, v):
    c = v * s; hp = (h % 360) / 60; xx = c * (1 - np.abs(hp % 2 - 1)); z = np.zeros_like(h)
    conds = [(hp < 1), (hp < 2), (hp < 3), (hp < 4), (hp < 5), (hp >= 5)]
    rgbs = [(c, xx, z), (xx, c, z), (z, c, xx), (z, xx, c), (xx, z, c), (c, z, xx)]
    r = np.select(conds, [a[0] for a in rgbs]); g = np.select(conds, [a[1] for a in rgbs]); b = np.select(conds, [a[2] for a in rgbs])
    m = v - c; return np.stack([r + m, g + m, b + m], -1)

def band(h, lo, hi, soft=10):
    """色相软窗：lo–hi 内为 1，两侧 soft 度内渐变（处理 360 回绕）"""
    def w(hh):
        return np.clip(np.minimum(hh - (lo - soft), (hi + soft) - hh) / soft, 0, 1)
    return np.maximum(w(h), np.maximum(w(h + 360), w(h - 360)))

def ramp(x, a, b):
    return np.clip((x - a) / (b - a + 1e-8), 0, 1)

def sec(x, P=P):
    x = np.clip(x, 0, 1); h, s, v = rgb2hsv(x)
    # 肤色
    ws = band(h, 5, 50, 12) * ramp(s, 0.08, 0.15) * (1 - ramp(s, 0.75, 0.9)) * ramp(v, 0.15, 0.3)
    dh = ((P['skin_hue'] - h + 180) % 360) - 180
    h2 = h + ws * P['skin_pull'] * dh
    s2 = s - ws * np.clip(s - P['skin_sat_cap'], 0, None) * 0.8
    v2 = v + ws * P['skin_lift'] * (1 - v)
    # 天空 / 蓝的亮部
    wk = band(h, 185, 240, 15) * ramp(v, 0.5, 0.75) * ramp(s, 0.05, 0.15)
    s2 = s2 * (1 - wk * P['sky_desat']); v2 = v2 * (1 - wk * P['sky_dark'])
    # 高饱和红
    wr = band(h, 345, 375, 10) * ramp(s, 0.6, 0.8)
    s2 = s2 * (1 - wr * P['red_desat'])
    return np.clip(hsv2rgb(h2, np.clip(s2, 0, 1), np.clip(v2, 0, 1)), 0, 1)

def read_cube(p):
    L = [l.split() for l in open(p) if l.strip() and not l.startswith('#')]
    n = int([l for l in L if l[0] == 'LUT_3D_SIZE'][0][1])
    data = np.array([[float(a) for a in l] for l in L if len(l) == 3 and l[0][0] in '0123456789.-'], np.float32)
    return n, data.reshape(n, n, n, 3)            # [b][g][r]

def apply_cube(n, cube, x):
    """三线性插值；x 形状 (...,3)，范围 0–1"""
    p = np.clip(x, 0, 1) * (n - 1); i0 = np.floor(p).astype(int); i1 = np.minimum(i0 + 1, n - 1); f = p - i0
    out = 0
    for dr in (0, 1):
        for dg in (0, 1):
            for db in (0, 1):
                ir = np.where(dr, i1[..., 0], i0[..., 0]); ig = np.where(dg, i1[..., 1], i0[..., 1]); ib = np.where(db, i1[..., 2], i0[..., 2])
                w = (f[..., 0] if dr else 1 - f[..., 0]) * (f[..., 1] if dg else 1 - f[..., 1]) * (f[..., 2] if db else 1 - f[..., 2])
                out = out + cube[ib, ig, ir] * w[..., None]
    return out

if __name__ == '__main__':
    a = sys.argv[1:]
    if a[0] == 'lut':
        n, cube = read_cube(a[1]); size = int(a[a.index('--size') + 1]) if '--size' in a else 33
        g = np.linspace(0, 1, size, dtype=np.float32)
        bb, gg, rr = np.meshgrid(g, g, g, indexing='ij'); grid = np.stack([rr, gg, bb], -1)
        y = sec(apply_cube(n, cube, grid))
        with open(a[2], 'w') as f:
            f.write('# channel style look_v2 + 二级调色（肤色收拢、天空亮部降饱和、高饱和红收一点）\nLUT_3D_SIZE %d\n' % size)
            for v in y.reshape(-1, 3): f.write('%.6f %.6f %.6f\n' % tuple(v))
        print('wrote', a[2])
    elif a[0] == 'preview':
        src, out, ts = a[1], a[2], [float(t) for t in a[3:]]
        F = load_font('ui', 22, fallback_ok=True); rows = []
        for t in ts:
            raw = subprocess.run([FF, '-v', 'error', '-ss', str(t), '-i', src, '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', '960x540', '-'], capture_output=True).stdout
            f = np.frombuffer(raw, np.uint8).reshape(540, 960, 3).astype(np.float32) / 255
            g = (sec(f) * 255).astype(np.uint8); row = Image.new('RGB', (1930, 570), (20, 20, 20))
            row.paste(Image.fromarray((f * 255).astype(np.uint8)), (0, 30)); row.paste(Image.fromarray(g), (970, 30))
            d = ImageDraw.Draw(row); d.text((8, 2), f'{t:.1f}s  左：现在', font=F, fill=(255, 255, 255)); d.text((978, 2), '右：加二级调色', font=F, fill=(255, 255, 255))
            rows.append(row)
        sheet = Image.new('RGB', (1930, 570 * len(rows))); [sheet.paste(r, (0, 570 * i)) for i, r in enumerate(rows)]
        sheet.save(out, quality=90); print('wrote', out)
