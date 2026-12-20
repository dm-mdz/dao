import sys, subprocess, numpy as np
V = sys.argv[1]
for t in [float(x) for x in sys.argv[2:]]:
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-ss', str(t), '-i', V, '-frames:v', '1', '-vf', 'scale=160:90', '-f', 'rawvideo', '-pix_fmt', 'gray', '-'], capture_output=True).stdout
    print(t, round(float(np.frombuffer(raw, np.uint8).mean()), 1) if raw else 'NOFRAME')
