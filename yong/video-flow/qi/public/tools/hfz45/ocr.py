# 成片用的 B-roll 落地文件里有没有原片烧进去的字（字幕、地名条、台标字）：每段取 5 帧整帧 OCR（005 ocr5 的做法，006/007 共用）
# 用法（gpu-tools）：python ocr.py <工程根> [文件名…] → review/v1/ocr.json；只查 source/conform 下 B_*.mov，已查过的跳过
import json, sys, subprocess, numpy as np, os, glob
from rapidocr_onnxruntime import RapidOCR
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import pjoin, ffmpeg_bin
FF, FP = ffmpeg_bin('ffmpeg'), ffmpeg_bin('ffprobe')
ocr = RapidOCR(); R = sys.argv[1].rstrip('\\/'); C = pjoin(R, 'source', 'conform'); OUTF = pjoin(R, 'review', 'v1', 'ocr.json')
res = json.load(open(OUTF, encoding='utf-8')) if os.path.exists(OUTF) else {}
files = sys.argv[2:] or [os.path.basename(f) for f in sorted(glob.glob(os.path.join(C, 'B_*.mov')))]
for f in files:
    if f in res and not sys.argv[2:]: continue
    n = int(subprocess.run([FP, '-v', 'error', '-count_packets', '-show_entries', 'stream=nb_read_packets', '-of', 'csv=p=0', os.path.join(C, f)], capture_output=True, text=True).stdout.strip() or 0)
    hits = []
    for q in (0.05, 0.3, 0.5, 0.7, 0.95):
        t = q * n / 30
        raw = subprocess.run([FF, '-v', 'error', '-ss', f'{t:.2f}', '-i', os.path.join(C, f), '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True).stdout
        if len(raw) != 1920 * 1080 * 3: continue
        im = np.frombuffer(raw, np.uint8).reshape(1080, 1920, 3)[..., ::-1]
        r, _ = ocr(im)
        for box, txt, sc in (r or []):
            if sc < 0.6 or len(txt.strip()) < 2: continue
            xs = [p[0] for p in box]; ys = [p[1] for p in box]
            hits.append(dict(t=round(t, 2), text=txt, score=round(float(sc), 2), box=[int(min(xs)), int(min(ys)), int(max(xs)), int(max(ys))]))
    res[f] = hits; print(f, len(hits), '|'.join(sorted(set(h['text'] for h in hits)))[:120], flush=True)
    json.dump(res, open(OUTF, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print('DONE', sum(1 for v in res.values() if v), 'with text of', len(res))
