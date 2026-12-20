"""主持人抠像（人物层遮罩）：SAM2.1 视频模型，第 0 帧给人物框，一路跟踪。只用 transformers 自带模型类和本地权重，不执行远程代码。
  python matte.py <输入视频> <输出.mkv> [x0 y0 x1 y1]     输出无损灰度遮罩视频（FFV1），旁边写 <输出>.json（耗时、显存、每帧面积跳变）
  脚本里：from matte import alpha_of; a = alpha_of(视频, 缓存.mkv)   → (帧数, 高, 宽) float32 0–1；有缓存直接读
模型权重在 hf_home（paths: gpu_python 环境、ffmpeg_dir）。显卡：和配音不同时跑（qi-voice）。兼容 CUDA / Apple Silicon MPS / CPU。
"""
import os, sys, json, time, subprocess
from pathlib import Path
import numpy as np
sys.path.insert(0, str(Path(__file__).resolve().parent))
from paths import get

_ff_cand = get('ffmpeg_dir') / ('ffmpeg.exe' if os.name == 'nt' else 'ffmpeg')
FF = str(_ff_cand) if _ff_cand.exists() else 'ffmpeg'
os.environ.setdefault('HF_HOME', str(get('runtime_root') / 'gpu-tools' / 'models' / 'hf'))
REPO = 'facebook/sam2.1-hiera-large'
BOX = [0.20, 0.03, 0.78, 1.0]


def _pick_device():
    import torch
    if torch.cuda.is_available():
        return 'cuda', torch.bfloat16
    if hasattr(torch.backends, 'mps') and torch.backends.mps.is_available():
        return 'mps', torch.float32
    return 'cpu', torch.float32


def _peak_mem_gb(dev):
    import torch
    if dev == 'cuda' and torch.cuda.is_available():
        return round(torch.cuda.max_memory_allocated() / 1e9, 2)
    if dev == 'mps' and hasattr(torch, 'mps') and hasattr(torch.mps, 'current_allocated_memory'):
        return round(torch.mps.current_allocated_memory() / 1e9, 2)
    return 0.0


def _clear_cache(dev):
    import torch
    if dev == 'cuda' and torch.cuda.is_available():
        torch.cuda.empty_cache()
    elif dev == 'mps' and hasattr(torch, 'mps') and hasattr(torch.mps, 'empty_cache'):
        torch.mps.empty_cache()


def read_rgb(path):
    pr = subprocess.run([FF, '-v', 'error', '-i', str(path), '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True, check=True)
    import cv2
    cap = cv2.VideoCapture(str(path)); w, h = int(cap.get(3)), int(cap.get(4)); cap.release()
    return np.frombuffer(pr.stdout, np.uint8).reshape(-1, h, w, 3)


def compute(path, box=BOX):
    import cv2, torch
    from transformers import Sam2VideoModel, Sam2VideoProcessor
    dev, dtype = _pick_device()
    t0 = time.time(); frames = list(read_rgb(path)); h, w = frames[0].shape[:2]
    model = Sam2VideoModel.from_pretrained(REPO).to(dev, dtype=dtype).eval()
    proc = Sam2VideoProcessor.from_pretrained(REPO)
    sess = proc.init_video_session(video=frames, inference_device=dev, dtype=dtype)
    proc.add_inputs_to_inference_session(inference_session=sess, frame_idx=0, obj_ids=1,
                                         input_boxes=[[[box[0] * w, box[1] * h, box[2] * w, box[3] * h]]])
    al = [None] * len(frames)
    with torch.inference_mode():
        model(inference_session=sess, frame_idx=0)
        for o in model.propagate_in_video_iterator(sess):
            m = proc.post_process_masks([o.pred_masks], original_sizes=[[h, w]], binarize=False)[0]
            arr = torch.sigmoid(m[0, 0].float()).cpu().numpy()
            if not np.isfinite(arr).all():
                raise RuntimeError(f'[matte] non-finite mask output on {dev} at frame {o.frame_idx}')
            al[o.frame_idx] = arr
    for i, a in enumerate(al):
        if a is None: al[i] = al[i - 1] if i else np.zeros((h, w), np.float32)
    out = []
    for a in al:
        b = (a > 0.5).astype(np.uint8); n, lab, st, _ = cv2.connectedComponentsWithStats(b, 8)
        if n > 1: a = a * (lab == 1 + int(np.argmax(st[1:, cv2.CC_STAT_AREA])))   # 只留最大的一块（人）
        out.append(np.clip(cv2.GaussianBlur(a.astype(np.float32), (0, 0), 1.2), 0, 1))
    area = [float((a > 0.5).mean()) for a in out]
    info = dict(device=dev, dtype=str(dtype).replace('torch.', ''), frames=len(out), seconds=round(time.time() - t0, 1),
                vram_peak_gb=_peak_mem_gb(dev),
                area_min=round(min(area), 4), area_max=round(max(area), 4),
                area_jump_max=round(max([abs(area[i] - area[i - 1]) for i in range(1, len(area))] or [0]), 4))
    del model; _clear_cache(dev)
    return np.stack(out), info


def save(alpha, out):
    n, h, w = alpha.shape
    p = subprocess.Popen([FF, '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'gray', '-s', f'{w}x{h}', '-r', '30', '-i', '-',
                          '-c:v', 'ffv1', str(out)], stdin=subprocess.PIPE)
    p.stdin.write((alpha * 255).round().astype(np.uint8).tobytes()); p.stdin.close()
    rc = p.wait()
    if rc != 0:
        raise RuntimeError(f'[matte] ffmpeg save failed with exit code {rc}')


def load(out, h=1080, w=1920, u8=False):
    raw = subprocess.run([FF, '-v', 'error', '-i', str(out), '-f', 'rawvideo', '-pix_fmt', 'gray', '-'], capture_output=True, check=True).stdout
    a = np.frombuffer(raw, np.uint8).reshape(-1, h, w)
    return a if u8 else a.astype(np.float32) / 255


def alpha_of(src, cache, u8=False):
    """u8=True 返回 uint8（0–255），长镜头省内存（240 帧 float32 约 2 GB）。"""
    cache = Path(cache)
    if not cache.exists():
        a, info = compute(src); cache.parent.mkdir(parents=True, exist_ok=True); save(a, cache); del a
        json.dump(info, open(str(cache) + '.json', 'w', encoding='utf-8'), ensure_ascii=False)
        if info['area_jump_max'] > 0.02: print(f'[matte] 提示：{cache.name} 遮罩面积跳变 {info["area_jump_max"]}，抽帧看边缘', flush=True)
    return load(cache, u8=u8)


if __name__ == '__main__':
    a = sys.argv[1:]
    if len(a) < 2: sys.exit(__doc__)
    box = [float(x) for x in a[2:6]] if len(a) >= 6 else BOX
    al, info = compute(a[0], box); save(al, a[1]); json.dump(info, open(a[1] + '.json', 'w', encoding='utf-8')); print(info)
