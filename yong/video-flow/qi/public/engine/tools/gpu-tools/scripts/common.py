"""显卡工具共用函数（在部署目录 gpu-tools 的 .venv 里跑，兼容 Windows CUDA / macOS MPS / CPU）。"""
import json, os, platform, shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MODELS = ROOT / 'models'
THIRD = ROOT / 'third_party'


def _find_bin(name):
    """解析 ffmpeg / ffprobe：优先 GPU_TOOLS_FFMPEG_DIR → paths.py(ffmpeg_dir) → PATH。"""
    exe = f'{name}.exe' if os.name == 'nt' else name
    ffdir = os.environ.get('GPU_TOOLS_FFMPEG_DIR')
    if ffdir:
        cand = Path(ffdir) / exe
        if cand.exists():
            return str(cand)
    # 尝试从 VW3_TOOLS 或环境变量定位 paths.py 的 ffmpeg_dir
    for env_key in ('VW3_TOOLS',):
        td = os.environ.get(env_key)
        if td and (Path(td) / 'paths.py').exists():
            try:
                if td not in sys.path:
                    sys.path.insert(0, td)
                from paths import get as _pget
                cand = _pget('ffmpeg_dir') / exe
                if cand.exists():
                    return str(cand)
            except Exception:
                pass
    found = shutil.which(exe) or shutil.which(name)
    if found:
        return found
    fallback_dirs = ['/opt/homebrew/bin', '/usr/local/bin']
    dev_root = os.environ.get('DAO_VAR_DEV_ROOT')
    if dev_root:
        fallback_dirs.insert(0, str(Path(dev_root) / 'Homebrew' / 'bin'))
    for fallback_dir in fallback_dirs:
        cand = Path(fallback_dir) / exe
        if cand.exists():
            return str(cand)
    return str(Path(ffdir) / exe) if ffdir else name


FFMPEG = _find_bin('ffmpeg')
FFPROBE = _find_bin('ffprobe')


def pick_device(pref=None):
    """按 cuda -> mps -> cpu 自动选择加速设备。"""
    import torch
    if pref and pref != 'auto':
        return pref
    if torch.cuda.is_available():
        return 'cuda'
    if hasattr(torch.backends, 'mps') and torch.backends.mps.is_available():
        return 'mps'
    return 'cpu'


def empty_cache(dev):
    import torch
    if dev.startswith('cuda') and torch.cuda.is_available():
        torch.cuda.empty_cache()
    elif dev == 'mps' and hasattr(torch, 'mps') and hasattr(torch.mps, 'empty_cache'):
        torch.mps.empty_cache()


def probe(path):
    out = subprocess.run([FFPROBE, '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=width,height,r_frame_rate,nb_frames,duration:format=duration',
                          '-of', 'json', str(path)], capture_output=True, text=True, check=True).stdout
    j = json.loads(out); s = j['streams'][0]; n, d = map(int, s['r_frame_rate'].split('/'))
    return {'w': int(s['width']), 'h': int(s['height']), 'fps': n / d, 'duration': float(s.get('duration') or j['format']['duration'])}


def _has_cuda():
    try:
        import torch
        return torch.cuda.is_available()
    except Exception:
        return False


def reader(path, w, h, ss=None, to=None, vf=None, hw=None):
    """Raw rgb24 frames of size w x h (after vf) from ffmpeg."""
    if hw is None:
        hw = _has_cuda()
    cmd = [FFMPEG, '-v', 'error']
    if hw and _has_cuda():
        cmd += ['-hwaccel', 'cuda']
    if ss is not None: cmd += ['-ss', str(ss)]
    if to is not None: cmd += ['-to', str(to)]
    cmd += ['-i', str(path), '-an', '-sn']
    if vf: cmd += ['-vf', vf]
    cmd += ['-f', 'rawvideo', '-pix_fmt', 'rgb24', '-']
    return subprocess.Popen(cmd, stdout=subprocess.PIPE, bufsize=w * h * 3 * 4)


def resolve_codec(codec='auto'):
    """解析编码器：CUDA 下默认 nvenc，macOS 非 CUDA 下回退 videotoolbox，其余回退 libx264。"""
    if codec == 'auto':
        if _has_cuda():
            return 'nvenc'
        return 'videotoolbox' if platform.system() == 'Darwin' else 'libx264'
    if codec == 'nvenc' and not _has_cuda():
        fb = 'videotoolbox' if platform.system() == 'Darwin' else 'libx264'
        print(f'[gpu-tools] 非 CUDA 环境，编码器 nvenc 自动切换为 {fb}', file=sys.stderr, flush=True)
        return fb
    return codec


def writer(path, w, h, fps, codec='auto'):
    c = resolve_codec(codec)
    enc = {
        'nvenc': ['-c:v', 'h264_nvenc', '-preset', 'p6', '-rc', 'vbr', '-cq', '14', '-b:v', '0', '-pix_fmt', 'yuv420p'],
        'videotoolbox': ['-c:v', 'h264_videotoolbox', '-q:v', '75', '-pix_fmt', 'yuv420p'],
        'libx264': ['-c:v', 'libx264', '-preset', 'medium', '-crf', '16', '-pix_fmt', 'yuv420p'],
        'prores': ['-c:v', 'prores_ks', '-profile:v', '2', '-pix_fmt', 'yuv422p10le'],
    }[c]
    cmd = [FFMPEG, '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-s', f'{w}x{h}', '-r', str(fps), '-i', '-', *enc, str(path)]
    return subprocess.Popen(cmd, stdin=subprocess.PIPE)


def frames(proc, w, h):
    import numpy as np
    n = w * h * 3
    while True:
        b = proc.stdout.read(n)
        if len(b) < n: return
        yield np.frombuffer(b, np.uint8).reshape(h, w, 3)
