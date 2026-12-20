# 图形渲染抽帧拼图：python gsheet.py <G目录> <输出.jpg>   每个 G_*_v1.mov 取 35%/90% 两帧，小图带名字
import sys, glob, os, subprocess, numpy as np
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import load_font, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
FF, FP = ffmpeg_bin('ffmpeg'), ffmpeg_bin('ffprobe')
G = sys.argv[1]; fs = sorted(glob.glob(os.path.join(G, 'G_*_v1.mov'))); tiles = []
f = load_font('ui', 22, fallback_ok=True)
for p in fs:
    d = float(subprocess.run([FP, '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', p], capture_output=True, text=True).stdout or 0)
    for q in (0.35, 0.9):
        raw = subprocess.run([FF, '-v', 'error', '-ss', f'{d * q:.2f}', '-i', p, '-frames:v', '1', '-vf', 'scale=480:270', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
        im = Image.frombytes('RGB', (480, 270), raw) if len(raw) == 480 * 270 * 3 else Image.new('RGB', (480, 270))
        ImageDraw.Draw(im).text((6, 4), f'{os.path.basename(p)[2:-7]} {q:.0%} {d:.1f}s', font=f, fill=(255, 60, 60)); tiles.append(im)
cols = 6; rows = (len(tiles) + cols - 1) // cols; S = Image.new('RGB', (480 * cols, 270 * rows))
for i, t in enumerate(tiles): S.paste(t, (480 * (i % cols), 270 * (i // cols)))
S.save(sys.argv[2], quality=80); print(len(fs), 'movs')
