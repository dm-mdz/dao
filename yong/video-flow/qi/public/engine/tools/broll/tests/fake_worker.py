"""测试用假工作进程：协议与 pipeline/worker.py 相同，按文件名决定结果；写一份能通过/不能通过入库检查的库记录。"""
import hashlib, json, sqlite3, sys, time
from pathlib import Path
import numpy as np
lib = Path(sys.argv[sys.argv.index('--lib') + 1])
def emit(ev, **kw):
    sys.stdout.write(json.dumps(dict(ev=ev, t=time.time(), **kw), ensure_ascii=False) + '\n'); sys.stdout.flush()
db = sqlite3.connect(lib / 'broll.sqlite')
time.sleep(0.2); emit('ready', seconds=0.2, vram=0)
for line in sys.stdin:
    c = json.loads(line)
    if c['cmd'] == 'quit': break
    item, v, m = c['item'], Path(c['path']), c.get('meta') or {}
    md5 = m.get('md5') or hashlib.md5(f'{v.name}:{v.stat().st_size}'.encode()).hexdigest()
    if db.execute('select 1 from videos where md5=?', (md5,)).fetchone():
        emit('skip', item=item, md5=md5, why='库里已有'); continue
    for st in ['解码', '切镜头', '画面特征', '缩略图', '字幕识别', '台标', '写库']:
        emit('stage', item=item, stage=st, state='start'); time.sleep(0.05); emit('stage', item=item, stage=st, state='end', seconds=0.05)
    if 'crash' in v.name:
        sys.exit(5)
    n = 10; dur = 300.0
    half = 'half' in v.name
    (lib / 'thumbs' / md5).mkdir(parents=True, exist_ok=True)
    rows = []
    for k in range(n):
        name = f'{k:05d}_0.jpg'; (lib / 'thumbs' / md5 / name).write_bytes(b'x')
        d = (dur / n) * (0.5 if half else 1)
        rows.append((md5, k, k * dur / n, k * dur / n + d, d, name, '实拍', 0.3, '[]', 0, '', 0.0))
    E = np.random.default_rng(0).standard_normal((n, 768)).astype(np.float16)
    np.save(lib / 'emb' / f'{md5}.npy', E)
    db.executemany('insert or replace into shots values(?,?,?,?,?,?,?,?,?,?,?,?)', rows)
    db.execute('insert or replace into videos(md5,local,title,category,series,duration,w,h,fps,logo,nshots) values(?,?,?,?,?,?,?,?,?,?,?)',
               (md5, str(v), m.get('title'), m.get('category'), m.get('series'), dur, 1920, 1080, 25, '[]', n))
    db.commit()
    emit('done', item=item, md5=md5, nshots=n, seconds=0.4)
emit('bye')
