"""本地演示：合成一个小库（带缩略图）+ 假工作进程跑一个文件夹任务，用来截图看界面。"""
import json, os, sys, time, threading, tempfile, colorsys
from pathlib import Path
os.environ['BROLL_FAKE_MODEL'] = '1'
HERE = Path(__file__).resolve().parent; sys.path.insert(0, str(HERE.parent)); sys.path.insert(0, str(HERE))
from PIL import Image, ImageDraw
from test_core import make_lib
d = Path(tempfile.mkdtemp()); (d / 'lib').mkdir(); make_lib(d / 'lib')
for md5 in ['m0', 'm1', 'm2']:
    (d / 'lib' / 'thumbs' / md5).mkdir(parents=True, exist_ok=True)
    for k in range(10):
        h = (hash(md5) % 100 / 100 + k * 0.07) % 1; r, g, b = [int(255 * c) for c in colorsys.hsv_to_rgb(h, .45, .45)]
        im = Image.new('RGB', (320, 180), (r, g, b)); dr = ImageDraw.Draw(im); dr.rectangle([20 + k * 8, 100, 140 + k * 8, 160], fill=(r // 2, g // 2, b // 2))
        im.save(d / 'lib' / 'thumbs' / md5 / f'{k:05d}_0.jpg')
os.environ['BROLL_WORKER_CMD'] = json.dumps([sys.executable, str(HERE / 'fake_worker.py'), '--lib', str(d / 'lib')])
src = d / 'src' / '演示纪录片'; src.mkdir(parents=True)
for i in range(1, 40): (src / f'第{i:02d}集.mp4').write_bytes(os.urandom(100))
(src / '第07集_half.mp4').write_bytes(os.urandom(100))
os.environ['BROLL_CONFIG'] = str(d / 'none.json')
from core.config import Config
from core import server
cfg = Config({'library_dir': str(d / 'lib'), 'port': 43299, 'host': '127.0.0.1', 'runtime_root': str(d), 'cache_dir': str(d / 'cache')})
app, httpd = server.serve(cfg, use_tls=False)
import core.server as S
S.WEB = HERE.parent / 'web' / 'dist'
app.jobs.create({'kind': 'folder', 'folder': str(src.parent), 'category': '演示'})
httpd.serve_forever()
