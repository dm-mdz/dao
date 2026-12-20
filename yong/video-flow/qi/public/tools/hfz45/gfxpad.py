# 3.0 tools（10-27 从 work_root\hfz45\v3 搬来）。只补 ≤3 帧，超过报 TOO SHORT 回 AE 重渲。
# 剪辑表改了图形窗口（events.json span）后，渲染好的图形如果短 1–3 帧，末帧补齐（补之前的文件存 fx/G_v1/_补帧前，每次覆盖）
import json, sys, os, math, subprocess, shutil
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import pjoin, norm_root, ffmpeg_bin
FF, FP = ffmpeg_bin('ffmpeg'), ffmpeg_bin('ffprobe')
R = norm_root(sys.argv[1]); G = pjoin(R, 'fx', 'G_v1'); EV = json.load(open(os.path.join(G, 'ae', 'events.json'), encoding='utf-8')); os.makedirs(os.path.join(G, '_补帧前'), exist_ok=True)
for k, v in EV.items():
    f = os.path.join(G, f'G_{k}_v1.mov')
    if not os.path.exists(f): continue
    need = math.ceil((v['span'][1] - v['span'][0]) * 30 - 1e-6)
    have = int(subprocess.run([FP, '-v', 'error', '-count_packets', '-select_streams', 'v:0', '-show_entries', 'stream=nb_read_packets', '-of', 'csv=p=0', f], capture_output=True, text=True).stdout.split()[0] if True else 0)
    if have >= need: continue
    if need - have > 3: print('TOO SHORT', k, have, need); continue
    # 2026-10-29：以前“备份已存在就不覆盖、从备份补帧”，重渲后会拿上一版的旧图形去补（009 v1.2 的 q4、callback 用了 v1.1 的渲染）。
    # 现在一律从当前文件补，备份只留“这次补帧前”的那一份。
    bk = os.path.join(G, '_补帧前', os.path.basename(f))
    shutil.copy2(f, bk)
    subprocess.run([FF, '-v', 'error', '-y', '-i', f, '-vf', f'tpad=stop_mode=clone:stop={need - have}', '-c:v', 'prores_ks', '-profile:v', '3', '-pix_fmt', 'yuv422p10le', '-an', f + '.tmp.mov'], check=True)
    for _ in range(10):   # 刚渲完的文件可能还被占着（009 v1.2：G_tree 拒绝访问），等一下再换
        try: os.replace(f + '.tmp.mov', f); break
        except PermissionError: import time; time.sleep(3)
    else: os.replace(f + '.tmp.mov', f)
    print('padded', k, have, '->', need)
print('gfxpad done')
