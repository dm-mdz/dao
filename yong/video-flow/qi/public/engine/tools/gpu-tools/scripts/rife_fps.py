"""Frame-rate conversion with RIFE 4.25 (Practical-RIFE, MIT), e.g. 25 -> 30 fps documentary footage.
Only the used range is processed (--ss/--to); crop/scale happen before interpolation (--vf).
At a hard cut the nearest source frame is used instead of blending two shots.
Usage: rife_fps.py in.mp4 out.mp4 --fps 30 [--ss 12.5 --to 40] [--vf "crop=1574:885:0:0,scale=1920:1080"] [--codec auto|nvenc|videotoolbox|libx264|prores] [--device auto|cuda|mps|cpu]"""
import argparse, sys, time, numpy as np, torch, torch.nn.functional as F
from common import THIRD, MODELS, pick_device, empty_cache, probe, reader, writer, frames

sys.path.insert(0, str(THIRD / 'Practical-RIFE')); sys.path.insert(0, str(MODELS / 'rife-4.25'))
from train_log.IFNet_HDv3 import IFNet

ap = argparse.ArgumentParser(); ap.add_argument('inp'); ap.add_argument('out'); ap.add_argument('--fps', type=float, default=30)
ap.add_argument('--ss', type=float); ap.add_argument('--to', type=float); ap.add_argument('--vf'); ap.add_argument('--size', help='WxH after --vf')
ap.add_argument('--codec', default='auto'); ap.add_argument('--device', default='auto')
ap.add_argument('--cut', type=float, default=28.0, help='mean abs diff (0-255) that counts as a hard cut')
a = ap.parse_args()

dev = pick_device(a.device)
if dev == 'cuda':
    torch.backends.cudnn.benchmark = True

net = IFNet().to(dev).eval()
sd = torch.load(MODELS / 'rife-4.25' / 'train_log' / 'flownet.pkl', map_location='cpu', weights_only=True)
net.load_state_dict({k.replace('module.', ''): v for k, v in sd.items()}, False)
info = probe(a.inp); src_fps = info['fps']
w, h = (map(int, a.size.split('x')) if a.size else (info['w'], info['h']))
ph, pw = ((h - 1) // 128 + 1) * 128, ((w - 1) // 128 + 1) * 128


def tens(f):
    t = torch.from_numpy(f.copy()).to(dev).permute(2, 0, 1)[None].float() / 255
    return F.pad(t, (0, pw - w, 0, ph - h))


def small(f):
    return f[::16, ::16].mean(2)


@torch.no_grad()
def mid(t0, t1, s):
    if dev == 'cuda':
        with torch.autocast('cuda', dtype=torch.float16):
            _, _, merged = net(torch.cat((t0, t1), 1), s, [16, 8, 4, 2, 1])
    else:
        # MPS / CPU 使用 fp32，避免半精度 NaN 崩溃
        _, _, merged = net(torch.cat((t0, t1), 1), s, [16, 8, 4, 2, 1])
    return merged[-1].float()


rd = reader(a.inp, w, h, a.ss, a.to, a.vf); wr = writer(a.out, w, h, a.fps, a.codec)
it = frames(rd, w, h); buf = [next(it)]; idx0 = 0; j = 0; t_start = time.time(); cuts = interp = 0
try:
    while True:
        p = j * src_fps / a.fps; i = int(np.floor(p + 1e-6)); frac = p - i
        while idx0 + len(buf) - 1 < i + 1:
            nxt = next(it, None)
            if nxt is None: break
            buf.append(nxt)
        if i - idx0 > len(buf) - 1: break
        while i > idx0: buf.pop(0); idx0 += 1
        f0 = buf[0]; f1 = buf[1] if len(buf) > 1 else None
        if frac < 1e-3 or f1 is None: out = f0
        elif np.abs(small(f0) - small(f1)).mean() > a.cut: out = f0 if frac < 0.5 else f1; cuts += 1
        else:
            r = mid(tens(f0), tens(f1), float(frac))[0, :, :h, :w]
            if not torch.isfinite(r).all():
                raise RuntimeError(f'RIFE produced non-finite output on {dev} at frame {j}')
            out = (r.clamp(0, 1) * 255 + 0.5).byte().permute(1, 2, 0).cpu().numpy(); interp += 1
        wr.stdin.write(np.ascontiguousarray(out).tobytes()); j += 1
finally:
    wr.stdin.close(); rc = wr.wait(); rd.kill(); empty_cache(dev)
if rc != 0:
    raise SystemExit(f'ffmpeg writer failed with exit code {rc}')
dt = time.time() - t_start
print(f'{j} frames ({interp} interpolated, {cuts} at cuts) {src_fps:g}->{a.fps:g} fps in {dt:.1f}s = {j/dt:.1f} fps on {dev}')
