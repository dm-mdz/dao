"""Shared decoding helpers: ffmpeg/ffprobe decode media into plain arrays.

Measurements describe the actual file; they never claim listening or viewing.
"""
import json
import math
import shutil
import subprocess
from array import array

try:  # numpy is optional; pure-Python fallback keeps the tools runnable anywhere.
    import numpy as np
except ImportError:  # pragma: no cover
    np = None


def require_tool(name):
    path = shutil.which(name)
    if not path:
        raise SystemExit(f'{name} not found on PATH; install ffmpeg first')
    return path


def probe(path):
    out = subprocess.run([require_tool('ffprobe'), '-v', 'error', '-show_streams', '-show_format',
                          '-of', 'json', str(path)], capture_output=True, check=True).stdout
    return json.loads(out)


def decode_audio(path, rate=48000):
    """Return (samples, rate): mono float32 mix of all channels."""
    raw = subprocess.run([require_tool('ffmpeg'), '-v', 'error', '-i', str(path), '-vn', '-ac', '1',
                          '-ar', str(rate), '-f', 'f32le', '-'], capture_output=True, check=True).stdout
    if np is not None:
        return np.frombuffer(raw, dtype='<f4').astype('float64'), rate
    data = array('f'); data.frombytes(raw)
    return data, rate


def window_db(samples, rate, win_ms=10):
    """RMS level per window in dBFS (digital zero -> -120)."""
    w = max(1, int(rate * win_ms / 1000))
    n = len(samples) // w
    if np is not None:
        block = samples[:n * w].reshape(n, w)
        ms = (block * block).mean(axis=1)
        return [float(v) for v in 10 * np.log10(ms + 1e-12)]
    out = []
    for i in range(n):
        s = 0.0
        for x in samples[i * w:(i + 1) * w]:
            s += x * x
        out.append(10 * math.log10(s / w + 1e-12))
    return out


def decode_gray_frames(path, fps, width=96, height=54):
    """Yield flat grayscale frames sampled at `fps` (small size: motion, not detail)."""
    proc = subprocess.Popen([require_tool('ffmpeg'), '-v', 'error', '-i', str(path), '-an',
                             '-vf', f'fps={fps},scale={width}:{height}:flags=area,format=gray',
                             '-f', 'rawvideo', '-'], stdout=subprocess.PIPE)
    size = width * height
    try:
        while True:
            buf = proc.stdout.read(size)
            if len(buf) < size:
                break
            yield (np.frombuffer(buf, dtype='uint8').astype('float64') if np is not None else bytes(buf))
    finally:
        proc.stdout.close(); proc.wait()


def mean_abs_diff(a, b):
    if np is not None:
        return float(np.abs(a - b).mean())
    return sum(abs(x - y) for x, y in zip(a, b)) / len(a)


def clock(seconds):
    m, s = divmod(max(0.0, seconds), 60)
    return f'{int(m)}:{s:04.1f}'
