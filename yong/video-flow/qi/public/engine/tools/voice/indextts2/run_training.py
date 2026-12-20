"""Run JarodMica's trainer with bounded GPU allocation and a machine-readable result."""
import json
import os
import sys
import time
from pathlib import Path
os.environ.setdefault('CUDA_LAUNCH_BLOCKING', '1')
import torch
from trainers.train_gpt_v2 import main

torch.set_num_threads(6)
if not torch.cuda.is_available():
    raise RuntimeError("This local training profile requires CUDA.")
torch.cuda.set_per_process_memory_fraction(0.88)
torch.cuda.reset_peak_memory_stats()
started = time.monotonic()
out = Path(sys.argv[sys.argv.index('--output-dir') + 1]).resolve()
out.mkdir(parents=True, exist_ok=True)
status = 'failed'
try:
    main()
    status = 'completed'
finally:
    report = {'status': status, 'wall_seconds': round(time.monotonic()-started, 2),
              'peak_cuda_allocated_gb': round(torch.cuda.max_memory_allocated()/2**30, 3),
              'arguments': sys.argv[1:]}
    (out/'run_report.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(report), flush=True)
