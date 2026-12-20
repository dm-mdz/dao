"""建库工作进程：模型只加载一次，按收到的顺序一集一集建库，每道工序开始/结束都报事件（给泳道图）。

由 core/jobs.py 启动和喂任务；也能单独跑：python -m pipeline.worker --lib 库目录 < 命令.jsonl
标准输入一行一条命令：{"cmd": "index", "item": "唯一键", "path": "本地视频", "meta": {...}} / {"cmd": "quit"}
标准输出只写事件（一行一个 JSON）：ready / stage(start|end) / done / skip / error；日志写标准错误。

做法与 2026-10-23 的 broll_index.py 相同（用户：原方法不提速）：后台线程提前解码下一集（ffmpeg NVDEC），
显卡上接力跑 切镜头(TransNetV2) → 画面特征/标签(Chinese-CLIP) → 缩略图 → 字幕识别(RapidOCR) → 台标 → 写库。"""
import argparse
import hashlib
import json
import os
import queue
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import traceback
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from vocab import TYPES, TAGS  # noqa: E402

AD_RE = r'金典|赞助|冠名|特约|广告|微博|搜索#|话题|版权所有|Copyright|出品人|总导演|导演|监制|摄影|灯光|剪辑|制片|鸣谢|扫码|关注'
OUT_LOCK = threading.Lock()
NOWIN = 0x08000000 if os.name == 'nt' else 0


def emit(ev, **kw):
    with OUT_LOCK:
        sys.stdout.write(json.dumps(dict(ev=ev, t=round(time.time(), 3), **kw), ensure_ascii=False) + '\n')
        sys.stdout.flush()


def log(*x):
    print(time.strftime('%H:%M:%S'), *x, file=sys.stderr, flush=True)


class Stage:
    """with Stage(item, '切镜头'): ... 自动报开始/结束和耗时。"""
    def __init__(self, item, name, **info):
        self.item, self.name, self.info = item, name, info

    def __enter__(self):
        self.t0 = time.time(); emit('stage', item=self.item, stage=self.name, state='start', info=self.info)
        return self

    def __exit__(self, et, e, tb):
        emit('stage', item=self.item, stage=self.name, state='end' if et is None else 'fail',
             seconds=round(time.time() - self.t0, 2), info=self.info)
        return False


def probe(ffprobe, v):
    j = json.loads(subprocess.run([ffprobe, '-v', 'error', '-print_format', 'json', '-show_format', '-show_streams', str(v)],
                                  capture_output=True, stdin=subprocess.DEVNULL, creationflags=NOWIN).stdout)
    vs = next(s for s in j['streams'] if s['codec_type'] == 'video'); fr = vs.get('avg_frame_rate', '25/1').split('/')
    return {'duration': float(j['format']['duration']), 'w': vs['width'], 'h': vs['height'], 'fps': float(fr[0]) / float(fr[1] or 1),
            'bitrate': int(j['format'].get('bit_rate') or 0), 'codec': vs['codec_name']}


def decode(a, v, info, tmp, hw=True):
    """一次 NVDEC 解码，显卡上缩放，同时出两份：48×27 全帧率（切镜头）+ 每 step 秒一张 960 宽 JPEG（标签、字幕、缩略图）。"""
    fd = tmp / 'f'; fd.mkdir(parents=True, exist_ok=True)
    jh = int(960 * info['h'] / info['w'] / 2) * 2
    if not hw:
        pre, fc = [], f'[0:v]split=2[a][b];[a]scale=48:27,format=rgb24[s];[b]fps=1/{a.step},scale=960:{jh}[j]'
    else:
        pre = ['-hwaccel', 'cuda', '-hwaccel_output_format', 'cuda']
        fc = f'[0:v]split=2[a][b];[a]scale_cuda=48:27,hwdownload,format=nv12,format=rgb24[s];[b]fps=1/{a.step},scale_cuda=960:{jh},hwdownload,format=nv12[j]'
    p = subprocess.Popen([a.ffmpeg, '-nostdin', '-v', 'error', *pre, '-i', str(v), '-filter_complex', fc, '-map', '[s]', '-f', 'rawvideo', '-',
                          '-map', '[j]', '-q:v', '3', str(fd / '%06d.jpg')], stdout=subprocess.PIPE, stdin=subprocess.DEVNULL, creationflags=NOWIN)
    raw = p.stdout.read(); p.wait()
    if p.returncode or not raw:
        if hw:
            shutil.rmtree(fd, ignore_errors=True); return decode(a, v, info, tmp, hw=False)
        raise RuntimeError('ffmpeg 解码失败：' + str(v))
    return np.frombuffer(raw, np.uint8).reshape(-1, 27, 48, 3), fd


class Models:
    def __init__(s, a):
        import torch
        s.a = a; s.torch = torch; s.dev = 'cuda'
        from transnetv2_pytorch import TransNetV2
        s.tn = TransNetV2(device='cuda').eval().to(s.dev)
        from transformers import ChineseCLIPModel, ChineseCLIPProcessor
        s.clip = ChineseCLIPModel.from_pretrained(a.clip_model, torch_dtype=torch.float32 if a.clip_dtype == 'fp32' else torch.float16).to(s.dev).eval()  # GTX 16 系半精度可能算错，配置 broll.clip_dtype=fp32
        s.proc = ChineseCLIPProcessor.from_pretrained(a.clip_model)
        with torch.no_grad():
            s.type_emb = s.text([d for _, d in TYPES]); s.tag_emb = s.text([d for _, d in TAGS])
        if os.name == 'nt':
            os.add_dll_directory(str(Path(torch.__file__).parent / 'lib'))
        os.environ['PATH'] = str(Path(torch.__file__).parent / 'lib') + os.pathsep + os.environ['PATH']
        from rapidocr_onnxruntime import RapidOCR
        s.ocr = RapidOCR(det_use_cuda=True, cls_use_cuda=True, rec_use_cuda=True)

    def text(s, texts):
        t = s.proc(text=texts, padding=True, return_tensors='pt').to(s.dev)
        e = s.clip.get_text_features(**t); e = e if hasattr(e, 'norm') else e.pooler_output
        return (e / e.norm(dim=-1, keepdim=True)).float().cpu().numpy()

    def shots(s, small):
        torch = s.torch
        sm = small.copy(); sm[:, :4] = 0; sm[:, 20:] = 0          # 遮掉顶部台标行和底部字幕带：字幕换句不算切镜头
        with torch.no_grad():
            p = s.tn.predict_frames(torch.from_numpy(sm).to(s.dev), quiet=True)[0].float().cpu().numpy()
        cut = set(i + 1 for i in range(len(p) - 1) if p[i] > s.a.thr and p[i] >= p[max(0, i - 1)] and p[i] >= p[min(len(p) - 1, i + 1)])
        lum = small.reshape(len(small), -1).mean(1); dark = lum < 12; i = 0
        while i < len(dark):
            if dark[i]:
                j = i
                while j < len(dark) and dark[j]: j += 1
                if j - i >= 3: cut.update([i, j])
                i = j
            else:
                i += 1
        return p, sorted(c for c in cut if 0 < c < len(p))

    def refine(s, cuts, n, fps, E, ft):
        cuts = set(cuts)
        for i in range(1, len(E)):
            if float(E[i] @ E[i - 1]) < s.a.sim:
                f = int((ft(i - 1) + ft(i)) / 2 * fps)
                if all(abs(f - c) > fps * 1.0 for c in cuts): cuts.add(f)
        cuts = sorted(c for c in cuts if 0 < c < n); b = [0] + cuts + [n]
        return [(b[k], b[k + 1]) for k in range(len(b) - 1) if b[k + 1] - b[k] >= max(2, int(fps * 0.3))]

    def embed(s, paths):
        torch = s.torch; from torchvision.io import decode_jpeg, read_file
        import torch.nn.functional as F
        mean = torch.tensor([0.48145466, 0.4578275, 0.40821073], device=s.dev).view(1, 3, 1, 1)
        std = torch.tensor([0.26862954, 0.26130258, 0.27577711], device=s.dev).view(1, 3, 1, 1)
        out = []
        with torch.no_grad():
            for i in range(0, len(paths), 64):
                imgs = decode_jpeg([read_file(str(p)) for p in paths[i:i + 64]], device=s.dev)
                x = torch.stack(imgs).float() / 255.0; h, w = x.shape[-2:]; sc = 224 / min(h, w)
                x = F.interpolate(x, size=(max(224, round(h * sc)), max(224, round(w * sc))), mode='bicubic', align_corners=False, antialias=True)
                h, w = x.shape[-2:]; y0, x0 = (h - 224) // 2, (w - 224) // 2
                t = ((x[..., y0:y0 + 224, x0:x0 + 224].clamp(0, 1) - mean) / std).to(s.clip.dtype)
                e = s.clip.get_image_features(pixel_values=t); e = e if hasattr(e, 'norm') else e.pooler_output
                out.append((e / e.norm(dim=-1, keepdim=True)).float().cpu().numpy())
        return np.concatenate(out) if out else np.zeros((0, 768), np.float32)


def logo_mask(frames):
    from PIL import Image
    G = []
    for f in frames:
        g = np.asarray(Image.open(f).convert('L').resize((480, 270)), np.float32)
        gx = np.abs(np.diff(g, axis=1))[:-1]; gy = np.abs(np.diff(g, axis=0))[:, :-1]; G.append(np.maximum(gx, gy))
    med = np.median(np.stack(G), 0); res = []
    for name, (ys, xs) in {'左上': (slice(0, 54), slice(0, 120)), '右上': (slice(0, 54), slice(358, 479)),
                           '左下': (slice(215, 269), slice(0, 120)), '右下': (slice(215, 269), slice(358, 479))}.items():
        v = float((med[ys, xs] > 10).mean())
        if v > 0.01: res.append((name, round(v, 3)))
    return res


def open_db(lib):
    db = sqlite3.connect(lib / 'broll.sqlite', check_same_thread=False, timeout=60)
    db.executescript('''create table if not exists videos(md5 text primary key, local text, netdisk text, title text, category text, series text, season text,
        duration real, w int, h int, fps real, bitrate int, codec text, logo text, nshots int, indexed_at text);
      create table if not exists shots(md5 text, idx int, t0 real, t1 real, dur real, thumb text, type text, type_score real, tags text,
        subtitle int, sub_text text, motion real, primary key(md5, idx));''')
    cols = [r[1] for r in db.execute('pragma table_info(videos)')]
    for c in ('source', 'ref', 'license', 'aliases'):
        if c not in cols: db.execute(f'alter table videos add column {c} text')
    db.commit()
    return db


def index_one(a, M, db, it):
    from PIL import Image
    item, v, m, md5, info, small, fd, tmp = it
    t_all = time.time(); fps = len(small) / info['duration']
    with Stage(item, '切镜头'):
        prob, cuts = M.shots(small)
    frames = sorted(fd.glob('*.jpg')); ft = lambda i: (i + 0.5) * a.step
    load = lambda i: Image.open(frames[i]).convert('RGB')
    with Stage(item, '画面特征', frames=len(frames)):
        FE = M.embed(frames)
        sh = M.refine(cuts, len(small), fps, FE, ft)
    with Stage(item, '缩略图', shots=len(sh)):
        tdir = a.lib / 'thumbs' / md5; tdir.mkdir(parents=True, exist_ok=True)
        SE = []; shot_thumbs = {}; mids = {}
        for k, (s0, s1) in enumerate(sh):
            t_0, t_1 = s0 / fps, s1 / fps
            idx = [i for i in range(len(frames)) if t_0 <= ft(i) < t_1] or [min(len(frames) - 1, int(((t_0 + t_1) / 2) / a.step))]
            sel = list(dict.fromkeys([idx[len(idx) // 2]] if (t_1 - t_0) < 6 else [idx[len(idx) // 4], idx[len(idx) // 2], idx[3 * len(idx) // 4]]))
            e = FE[idx].mean(0); SE.append(e / np.linalg.norm(e)); mids[k] = idx[len(idx) // 2]
            for i in sel:
                name = f'{k:05d}_{i:06d}.jpg'; im = load(i); im.resize((320, int(320 * im.height / im.width))).save(tdir / name, quality=82)
                shot_thumbs.setdefault(k, []).append(name)
        SE = np.stack(SE).astype(np.float32)
    ty = SE @ M.type_emb.T; tg = SE @ M.tag_emb.T; tg_rel = tg - tg.mean(0, keepdims=True); ty_rel = ty - ty.mean(0, keepdims=True) * 0.5
    rows = []
    with Stage(item, '字幕识别', shots=len(sh)):
        for k, (s0, s1) in enumerate(sh):
            im = load(mids[k]); W, H = im.size
            band = np.asarray(im.crop((int(W * .08), int(H * .72), int(W * .92), H)))
            res, _ = M.ocr(band, use_cls=False); txt = ''.join(r[1] for r in res or [] if r[2] > 0.6)
            seg = small[s0:s1].astype(np.float32); motion = float(np.abs(np.diff(seg, axis=0)).mean()) if len(seg) > 1 else 0.0
            top = np.argsort(-tg_rel[k])[:6]; lum = float(small[s0:s1].mean()); kind = None
            if lum < 18: kind = '黑场过渡'
            elif (s1 - s0) / fps < 0.6: kind = '过渡碎片'
            elif re.search(AD_RE, txt): kind = '广告/片头片尾'
            rows.append((md5, k, s0 / fps, s1 / fps, (s1 - s0) / fps, ','.join(shot_thumbs[k]), kind or TYPES[int(ty_rel[k].argmax())][0], float(ty[k].max()),
                         json.dumps([[TAGS[j][0], round(float(tg_rel[k, j]), 3)] for j in top], ensure_ascii=False), int(len(txt) >= 2), txt, motion))
    with Stage(item, '台标'):
        logo = logo_mask(frames[::max(1, len(frames) // 120)])
    with Stage(item, '写库', shots=len(rows)):
        if not (np.isfinite(SE).all() and np.isfinite(FE).all()):   # 半精度算错时不让坏向量进库
            raise RuntimeError('画面向量出现 NaN/Inf：这块显卡的半精度可能算错，在机器配置 broll 段设 "clip_dtype": "fp32" 后重跑')
        np.save(a.lib / 'emb' / f'{md5}.npy', SE.astype(np.float16)); np.save(a.lib / 'emb' / f'{md5}.frames.npy', FE.astype(np.float16))
        db.execute('delete from shots where md5=?', (md5,)); db.executemany('insert into shots values(?,?,?,?,?,?,?,?,?,?,?,?)', rows)
        db.execute('insert or replace into videos(md5,local,netdisk,title,category,series,season,duration,w,h,fps,bitrate,codec,logo,nshots,indexed_at) values(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)',
                   (md5, str(v), m.get('netdisk'), m.get('title') or v.stem, m.get('category'), m.get('series'), m.get('season'),
                    info['duration'], info['w'], info['h'], info['fps'], info['bitrate'], info['codec'], json.dumps(logo, ensure_ascii=False), len(sh), time.strftime('%Y-%m-%d %H:%M')))
        db.execute('update videos set source=?, ref=?, license=?, aliases=? where md5=?', (m.get('source', '网盘纪录片'), m.get('ref'), m.get('license'), m.get('aliases'), md5))
        db.commit()
    if not a.keep_frames:
        shutil.rmtree(tmp, ignore_errors=True)
    emit('done', item=item, md5=md5, nshots=len(sh), subs=sum(r[9] for r in rows), logo=logo, duration=info['duration'],
         seconds=round(time.time() - t_all, 1), vram_peak=round(M.torch.cuda.max_memory_allocated() / 1e9, 2))


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--lib', required=True); ap.add_argument('--ffmpeg', default='ffmpeg'); ap.add_argument('--ffprobe', default='')
    ap.add_argument('--step', type=float, default=0.5); ap.add_argument('--keep-frames', action='store_true')
    ap.add_argument('--clip-model', default='OFA-Sys/chinese-clip-vit-large-patch14')
    ap.add_argument('--clip-dtype', choices=['fp16', 'fp32'], default='fp16')
    ap.add_argument('--thr', type=float, default=0.3); ap.add_argument('--sim', type=float, default=0.80)
    a = ap.parse_args(argv)
    a.lib = Path(a.lib); (a.lib / 'thumbs').mkdir(parents=True, exist_ok=True); (a.lib / 'emb').mkdir(exist_ok=True)
    if not a.ffprobe:
        p = Path(a.ffmpeg)
        a.ffprobe = str(p.with_name(p.name.replace('ffmpeg', 'ffprobe'))) if p.parent != Path('.') else 'ffprobe'
    db = open_db(a.lib)
    has = lambda md5: db.execute('select 1 from videos where md5=?', (md5,)).fetchone() is not None
    t0 = time.time(); M = Models(a)
    emit('ready', seconds=round(time.time() - t0, 1), vram=round(M.torch.cuda.memory_allocated() / 1e9, 2))
    todo, q = queue.Queue(), queue.Queue(maxsize=1)

    def reader():
        for line in sys.stdin:
            line = line.strip()
            if not line: continue
            try:
                c = json.loads(line)
            except ValueError:
                log('bad command', line[:200]); continue
            todo.put(c)
            if c.get('cmd') == 'quit': return
        todo.put({'cmd': 'quit'})

    def producer():
        while True:
            c = todo.get()
            if c.get('cmd') == 'quit':
                q.put(None); return
            item = c.get('item') or c['path']
            try:
                v = Path(c['path']); m = c.get('meta') or {}
                md5 = m.get('md5') or hashlib.md5(f'{v.name}:{v.stat().st_size}'.encode()).hexdigest()
                if has(md5):
                    emit('skip', item=item, md5=md5, why='库里已有'); continue
                tmp = Path(tempfile.mkdtemp(prefix='broll_'))
                with Stage(item, '解码', file=v.name):
                    info = probe(a.ffprobe, v); small, fd = decode(a, v, info, tmp)
                q.put((item, v, m, md5, info, small, fd, tmp))
            except Exception as e:
                emit('error', item=item, stage='解码', error=f'{type(e).__name__}: {e}')

    threading.Thread(target=reader, daemon=True).start()
    threading.Thread(target=producer, daemon=True).start()
    while True:
        it = q.get()
        if it is None: break
        try:
            index_one(a, M, db, it)
        except Exception as e:
            emit('error', item=it[0], error=f'{type(e).__name__}: {e}', trace=traceback.format_exc()[-1500:])
            shutil.rmtree(it[-1], ignore_errors=True)
            if 'CUDA' in str(e) or 'cuda' in str(e):
                emit('fatal', error='显卡报错：退出让服务重启工作进程'); return 3
    emit('bye')
    return 0


if __name__ == '__main__':
    sys.exit(main())
