# 文件里某段的 F2 走向（pron venv）：python f2file.py <wav> <t0> <t1>
import sys, numpy as np, parselmouth
from parselmouth.praat import call
s = parselmouth.Sound(sys.argv[1]); t0, t1 = float(sys.argv[2]), float(sys.argv[3])
fm = s.extract_part(t0 - 0.05, t1 + 0.05, preserve_times=True).to_formant_burg(0.005, 5, 5000, 0.025, 50)
out = []
for t in np.arange(t0, t1, 0.02):
    v = call(fm, 'Get value at time', 2, t, 'hertz', 'Linear'); out.append(f'{t:.2f}:{int(v) if v == v else -1}')
print(sys.argv[1].split('\\')[-1], ' '.join(out))
