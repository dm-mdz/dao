"""Launch the original WebUI and record the exact owned process for safe shutdown."""
import json
import runpy
import sys
from pathlib import Path
import psutil
import torch

torch.set_num_threads(6)
root = Path(__file__).resolve().parent
process = psutil.Process()
record = {'pid': process.pid, 'create_time': process.create_time(), 'executable': process.exe()}
pidfile = root/'webui_process.json'
pidfile.write_text(json.dumps(record,indent=2),encoding='utf-8')
sys.argv[0] = 'webui.py'
try:
    runpy.run_path('webui.py',run_name='__main__')
finally:
    if pidfile.exists() and json.loads(pidfile.read_text())['pid']==process.pid:
        pidfile.unlink()
