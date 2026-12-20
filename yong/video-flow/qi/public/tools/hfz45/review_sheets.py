# 成片逐镜抽帧拼图（自审用）：每镜取中点一帧，标时间/类型/备注，每张 6×5=30 格
# 用法：python review_sheets.py <成片.mp4> <edl.json> <输出前缀>
import sys, os, json, subprocess
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import load_font, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
FF = ffmpeg_bin('ffmpeg')
V, EP, OUT = sys.argv[1:4]; E = json.load(open(EP, encoding='utf-8'))['segs']
f = load_font('ui', 20, fallback_ok=True); W, H = 480, 270; tiles = []
for s in E:
    t = (s['t0'] + s['t1']) / 2
    raw = subprocess.run([FF, '-v', 'error', '-ss', f'{t:.2f}', '-i', V, '-frames:v', '1', '-vf', f'scale={W}:{H}', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
    im = Image.frombytes('RGB', (W, H), raw) if len(raw) == W * H * 3 else Image.new('RGB', (W, H))
    lab = f"{int(t // 60)}:{t % 60:04.1f} {s['kind'][0].upper()} {s.get('gfx') or s.get('note') or (s.get('ar', '') + ' ' + s.get('framing', ''))}"
    d = ImageDraw.Draw(im); d.rectangle([0, 0, W, 26], fill=(0, 0, 0)); d.text((4, 2), lab[:30], font=f, fill=(255, 220, 80)); tiles.append(im)
for k in range(0, len(tiles), 30):
    S = Image.new('RGB', (W * 6, H * 5))
    for i, t in enumerate(tiles[k:k + 30]): S.paste(t, (W * (i % 6), H * (i // 6)))
    S.save(f'{OUT}_{k // 30 + 1}.jpg', quality=80)
print(len(tiles), 'frames')
