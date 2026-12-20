# 快速通道可行性：5 条分轨直接相加，和达芬奇母版里的声音比（相减看残差）。python nulltest.py <母版声音.wav> <分轨目录>
import sys, wave, numpy as np, glob, os
def rd(p):
    w = wave.open(p); sr = w.getframerate(); ch = w.getnchannels(); sw = w.getsampwidth(); n = w.getnframes(); b = w.readframes(n)
    if sw == 2: x = np.frombuffer(b, np.int16) / 32768.0
    elif sw == 3: a = np.frombuffer(b, np.uint8).reshape(-1, 3); x = ((a[:, 0].astype(np.int32) | (a[:, 1].astype(np.int32) << 8) | (a[:, 2].astype(np.int32) << 16)) << 8 >> 8) / 8388608.0
    else: x = np.frombuffer(b, np.int32) / 2147483648.0
    return x.reshape(-1, ch), sr
m, sr = rd(sys.argv[1]); print('master', m.shape, sr)
st = [f for f in sorted(glob.glob(os.path.join(sys.argv[2], '*.wav'))) if 'qa_' not in os.path.basename(f)]
s = None
for f in st:
    x, r = rd(f); print(os.path.basename(f), x.shape, r)
    if x.shape[1] == 1 and m.shape[1] == 2: x = np.repeat(x, 2, 1)
    s = x if s is None else (s[:len(x)] + x[:len(s)])
n = min(len(s), len(m)); s, m = s[:n], m[:n]
seg = slice(sr * 60, sr * 90); best = (0, 1e9)
for lag in range(-200, 201):
    a = m[seg.start + lag: seg.stop + lag, 0]; b = s[seg, 0]; e = np.mean((a - b) ** 2)
    if e < best[1]: best = (lag, e)
lag = best[0]; print('lag samples', lag)
a = m[max(0, lag): n + min(0, lag)]; b = s[max(0, -lag): n - max(0, lag)]; k = min(len(a), len(b)); a, b = a[:k], b[:k]
g = np.sum(a * b) / np.sum(b * b); print('gain', round(float(g), 4))
for name, bb in (('不调增益', b), ('调增益', b * g)):
    res = a - bb; print(name, 'residual dB vs master', round(10 * np.log10(np.mean(res ** 2) / np.mean(a ** 2)), 1), 'max abs', round(float(np.abs(res).max()), 4))
