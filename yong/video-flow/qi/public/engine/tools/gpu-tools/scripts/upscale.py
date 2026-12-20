"""Upscale low-resolution footage with Real-ESRGAN (BSD-3) loaded through spandrel (MIT).
Default model realesr-general-x4v3 (compact, meant for real-world video); --model x4plus for the heavier one.
The x4 result is resized to the target size (default 1920x1080) with Lanczos/bicubic. Only the used range is processed.
Usage: upscale.py in.mp4 out.mp4 [--ss 10 --to 25] [--vf "crop=700:520:10:20"] [--target 1920x1080] [--codec auto|nvenc|videotoolbox|libx264|prores] [--device auto|cuda|mps|cpu]"""
import argparse, time, numpy as np, torch, torch.nn.functional as F
from spandrel import ModelLoader
from common import MODELS, pick_device, empty_cache, probe, reader, writer, frames

ap = argparse.ArgumentParser(); ap.add_argument('inp'); ap.add_argument('out'); ap.add_argument('--ss', type=float); ap.add_argument('--to', type=float)
ap.add_argument('--vf'); ap.add_argument('--size', help='WxH after --vf'); ap.add_argument('--target', default='1920x1080')
ap.add_argument('--model', default='general-x4v3'); ap.add_argument('--codec', default='auto'); ap.add_argument('--fps', type=float)
ap.add_argument('--device', default='auto')
a = ap.parse_args()

dev = pick_device(a.device)
use_half = (dev == 'cuda')
files = {'general-x4v3': 'realesr-general-x4v3.pth', 'x4plus': 'RealESRGAN_x4plus.pth'}
m = ModelLoader().load_from_file(str(MODELS / 'realesrgan' / files[a.model])).model.to(dev).eval()
if use_half:
    m = m.half()

info = probe(a.inp); w, h = (map(int, a.size.split('x')) if a.size else (info['w'], info['h'])); W, H = map(int, a.target.split('x'))
rd = reader(a.inp, w, h, a.ss, a.to, a.vf); wr = writer(a.out, W, H, a.fps or info['fps'], a.codec); n = 0; t0 = time.time()
try:
    with torch.no_grad():
        for f in frames(rd, w, h):
            t = torch.from_numpy(f.copy()).to(dev).permute(2, 0, 1)[None]
            t = (t.half() if use_half else t.float()) / 255
            y = m(t).float(); y = F.interpolate(y, size=(H, W), mode='bicubic', antialias=True, align_corners=False)
            if not torch.isfinite(y).all():
                raise RuntimeError(f'upscale produced non-finite output on {dev} at frame {n}')
            wr.stdin.write((y[0].clamp(0, 1) * 255 + 0.5).byte().permute(1, 2, 0).cpu().numpy().tobytes()); n += 1
finally:
    wr.stdin.close(); rc = wr.wait(); rd.kill(); empty_cache(dev)
if rc != 0:
    raise SystemExit(f'ffmpeg writer failed with exit code {rc}')
print(f'{n} frames {w}x{h} -> {W}x{H} with {a.model} in {time.time()-t0:.1f}s = {n/(time.time()-t0):.1f} fps on {dev}')
