"""用合成的小库测服务：检索、筛选、显存持有/释放/兜底、设置、标注、SSE。不需要显卡（BROLL_FAKE_MODEL=1）。"""
import json, os, sqlite3, sys, tempfile, threading, time, unittest, urllib.request
from pathlib import Path
import numpy as np
os.environ['BROLL_FAKE_MODEL'] = '1'
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from core.config import Config
from core import server


def make_lib(d):
    db = sqlite3.connect(d / 'broll.sqlite')
    db.executescript('''create table videos(md5 text primary key, local text, netdisk text, title text, category text, series text, season text,
        duration real, w int, h int, fps real, bitrate int, codec text, logo text, nshots int, indexed_at text, source text, ref text, license text, aliases text);
      create table shots(md5 text, idx int, t0 real, t1 real, dur real, thumb text, type text, type_score real, tags text,
        subtitle int, sub_text text, motion real, primary key(md5, idx));''')
    (d / 'emb').mkdir(); (d / 'thumbs').mkdir()
    rng = np.random.default_rng(0)
    for v in range(3):
        md5 = f'm{v}'
        db.execute('insert into videos values(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)', (md5, '', f'/x/{v}.mp4', f'片{v}', '01-历史', f'系列{v % 2}', None,
                   600, 1920, 1080, 25, 0, 'h264', '[["右上",0.1]]' if v == 2 else '[]', 10, '2026', '网盘纪录片', None, None, None))
        E = rng.standard_normal((10, 768)).astype(np.float32); E /= np.linalg.norm(E, axis=1, keepdims=True)
        np.save(d / 'emb' / f'{md5}.npy', E.astype(np.float16))
        for k in range(10):
            db.execute('insert into shots values(?,?,?,?,?,?,?,?,?,?,?,?)', (md5, k, k * 3.0, k * 3 + 2.5, 2.5 if k else 0.4, f'{k:05d}_0.jpg',
                       '过渡碎片' if k == 0 else ('情景再现' if k % 2 else '自然风光'), 0.3, '[["战争",0.1]]', int(k == 5), '字' if k == 5 else '', 1.0))
    # 一部片向量数对不上：应被跳过并报告
    db.execute('insert into videos(md5,title,logo) values(?,?,?)', ('bad', '坏片', '[]'))
    db.execute('insert into shots(md5,idx,t0,t1,dur,thumb,type,tags,subtitle) values(?,?,?,?,?,?,?,?,?)', ('bad', 0, 0, 1, 1, '', '情景再现', '[]', 0))
    np.save(d / 'emb' / 'bad.npy', np.zeros((3, 768), np.float16))
    db.commit(); db.close()


class CoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(); d = Path(cls.tmp.name)
        make_lib(d)
        os.environ['BROLL_CONFIG'] = str(d / 'none.json')
        cls.cfg = Config({'library_dir': str(d), 'port': 0, 'host': '127.0.0.1', 'runtime_root': str(d)})
        cls.app, cls.httpd = server.serve(cls.cfg, use_tls=False)
        cls.port = cls.httpd.server_address[1]
        threading.Thread(target=cls.httpd.serve_forever, daemon=True).start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown(); cls.app.jobs.close(); cls.app.gpu.close(); cls.app.res.close(); cls.tmp.cleanup()

    def get(self, path):
        with urllib.request.urlopen(f'http://127.0.0.1:{self.port}{path}') as r:
            return json.loads(r.read())

    def post(self, path, body):
        req = urllib.request.Request(f'http://127.0.0.1:{self.port}{path}', json.dumps(body).encode(), {'Content-Type': 'application/json'})
        with urllib.request.urlopen(req) as r:
            return json.loads(r.read())

    def test_meta_reports_skipped(self):
        m = self.get('/api/meta')
        self.assertEqual(m['library']['videos'], 4); self.assertEqual(m['library']['shots'], 30)
        self.assertEqual(m['library']['skipped'][0]['md5'], 'bad')

    def test_search_filters(self):
        r = self.get('/api/search?q=%E5%A4%9C%E6%88%98&limit=100')
        self.assertEqual(r['n'], 27)                     # 3 个过渡碎片默认隐藏
        self.assertTrue(all(a['score'] >= b['score'] for a, b in zip(r['items'], r['items'][1:])))
        self.assertEqual(self.get('/api/search?q=x&nosub=1&limit=100')['n'], 24)
        self.assertEqual(self.get('/api/search?q=x&nologo=1&limit=100')['n'], 18)
        self.assertEqual(self.get('/api/search?q=x&series=%E7%B3%BB%E5%88%970&limit=100')['n'], 18)
        self.assertEqual(self.get('/api/search?like=m0:3&limit=1')['items'][0]['idx'], 3)

    def test_gpu_hold_release_and_idle_fallback(self):
        h = self.post('/api/gpu/hold', {'name': 'AI 会话 · 选镜'})['id']
        st = self.get('/api/gpu'); self.assertTrue(st['loaded']); self.assertEqual(st['holders'][0]['name'], 'AI 会话 · 选镜')
        self.assertIsNone(st['release_in_s'])            # 有人持有：不倒计时
        self.post('/api/gpu/release', {'id': h})
        st = self.get('/api/gpu'); self.assertTrue(st['loaded']); self.assertIsNotNone(st['release_in_s'])
        self.app.gpu.last_use -= self.cfg.settings['idle_release_min'] * 60 + 1
        for _ in range(30):
            if not self.get('/api/gpu')['loaded']: break
            time.sleep(0.5)
        self.assertFalse(self.get('/api/gpu')['loaded'])
        self.post('/api/gpu/hold', {'name': 'x'}); self.post('/api/gpu/release_all', {})
        st = self.get('/api/gpu'); self.assertFalse(st['loaded']); self.assertEqual(st['holders'], [])

    def test_settings_validation(self):
        self.assertEqual(self.post('/api/settings', {'idle_release_min': 20})['idle_release_min'], 20)
        with self.assertRaises(urllib.error.HTTPError) as e:
            self.post('/api/settings', {'idle_release_min': 0})
        self.assertEqual(e.exception.code, 400)
        self.post('/api/settings', {'idle_release_min': 10})

    def test_note_bad_hides_shot(self):
        before = self.get('/api/search?q=x&limit=100')['n']
        self.post('/api/note', {'md5': 'm1', 'idx': 4, 'verdict': 'bad', 'who': 'test'})
        self.assertEqual(self.get('/api/search?q=x&limit=100')['n'], before - 1)
        self.assertEqual(self.get('/api/search?q=x&bad=1&limit=100')['n'], before)
        self.post('/api/note', {'md5': 'm1', 'idx': 4, 'verdict': ''})

    def test_sse_receives_gpu_event(self):
        got = []
        def listen():
            with urllib.request.urlopen(f'http://127.0.0.1:{self.port}/api/events?since=999999') as r:
                for line in r:
                    if line.startswith(b'event: gpu'):
                        got.append(line); return
        t = threading.Thread(target=listen, daemon=True); t.start(); time.sleep(0.3)
        hid = self.post('/api/gpu/hold', {'name': 'sse'})['id']; self.post('/api/gpu/release', {'id': hid})
        t.join(5); self.assertTrue(got)

    def test_thumb_endpoint_loose_and_packed_tar_coexistence(self):
        import io, tarfile
        lib_dir = Path(self.cfg.lib)
        # 1) 历史散文件：thumbs/m0/00000_0.jpg
        loose_dir = lib_dir / 'thumbs' / 'm0'
        loose_dir.mkdir(parents=True, exist_ok=True)
        loose_bytes = b'\xff\xd8\xff\xe0LOOSE_M0_JPG\xff\xd9'
        (loose_dir / '00000_0.jpg').write_bytes(loose_bytes)

        # 2) 新单片 .tar 容器：thumbs/m1.tar（内部纯文件名）
        tar_bytes_0 = b'\xff\xd8\xff\xe0PACKED_M1_0\xff\xd9'
        tar_bytes_1 = b'\xff\xd8\xff\xe0PACKED_M1_1\xff\xd9'
        with tarfile.open(lib_dir / 'thumbs' / 'm1.tar', 'w') as tf:
            for name, payload in (('00000_0.jpg', tar_bytes_0), ('00001_0.jpg', tar_bytes_1)):
                info = tarfile.TarInfo(name=name)
                info.size = len(payload)
                tf.addfile(info, io.BytesIO(payload))

        # 3) HTTP GET /thumb 兼容散文件与 .tar 容器
        with urllib.request.urlopen(f'http://127.0.0.1:{self.port}/thumb/m0/00000_0.jpg') as r:
            self.assertEqual(r.status, 200)
            self.assertEqual(r.read(), loose_bytes)
        with urllib.request.urlopen(f'http://127.0.0.1:{self.port}/thumb/m1/00000_0.jpg') as r:
            self.assertEqual(r.status, 200)
            self.assertEqual(r.read(), tar_bytes_0)
            self.assertIn('max-age=86400', r.headers.get('Cache-Control', ''))
        with urllib.request.urlopen(f'http://127.0.0.1:{self.port}/thumb/m1/00001_0.jpg') as r:
            self.assertEqual(r.status, 200)
            self.assertEqual(r.read(), tar_bytes_1)

        # 4) 缺失成员 404，路径穿越 403
        with self.assertRaises(urllib.error.HTTPError) as e404:
            urllib.request.urlopen(f'http://127.0.0.1:{self.port}/thumb/m1/no_such.jpg')
        self.assertEqual(e404.exception.code, 404)
        with self.assertRaises(urllib.error.HTTPError) as e403:
            urllib.request.urlopen(f'http://127.0.0.1:{self.port}/thumb/m1/..%2Fbroll.sqlite')
        self.assertEqual(e403.exception.code, 403)

        # 5) Library 公共封装读写一致
        self.assertEqual(self.app.lib.read_thumb('m0', '00000_0.jpg'), loose_bytes)
        self.assertEqual(self.app.lib.read_thumb('m1', '00001_0.jpg'), tar_bytes_1)
        self.assertEqual(self.app.lib.list_thumbs('m1'), {'00000_0.jpg', '00001_0.jpg'})


if __name__ == '__main__':
    unittest.main()
