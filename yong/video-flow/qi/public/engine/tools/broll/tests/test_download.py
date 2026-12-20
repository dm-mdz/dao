"""网盘下载限速、叫停续传、测速回调（2026-10-29 用户要求限速可调、显示下载速度）。本机起一个支持 Range 的假服务器，不连网盘。"""
import http.server, json, os, sys, tempfile, threading, time, unittest
from pathlib import Path
HERE = Path(__file__).resolve().parent
TOOL = HERE.parents[1] / 'netdisk'
_sec = tempfile.mkdtemp()
Path(_sec, 'baidu_netdisk.json').write_text(json.dumps({'app_key': 'x', 'secret_key': 'y'}), encoding='utf-8')
os.environ['NETDISK_SECRETS'] = _sec; os.environ['NETDISK_DATA'] = _sec
sys.path.insert(0, str(TOOL)); sys.path.insert(0, str(HERE.parent))
import netdisk as N                                     # noqa: E402
from core.config import Config                          # noqa: E402

DATA = os.urandom(24 << 20)                              # 24 MB → 3 段（每段 8 MB）


class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        b0, b1 = 0, len(DATA) - 1
        rg = self.headers.get('Range')
        if rg:
            a, b = rg.split('=')[1].split('-'); b0 = int(a); b1 = int(b) if b else b1
        body = DATA[b0:b1 + 1]
        self.send_response(206 if rg else 200); self.send_header('Content-Length', str(len(body))); self.end_headers()
        try:
            for i in range(0, len(body), 64 << 10): self.wfile.write(body[i:i + (64 << 10)])
        except (BrokenPipeError, ConnectionResetError):
            pass


class DownloadTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), H)
        threading.Thread(target=cls.srv.serve_forever, daemon=True).start()
        N.dlink = lambda f: f'http://127.0.0.1:{cls.srv.server_address[1]}/f'
        cls.f = {'path': '/x/片.mp4', 'size': len(DATA)}

    @classmethod
    def tearDownClass(cls): cls.srv.shutdown()

    def setUp(self): self.tmp = tempfile.TemporaryDirectory(); self.d = Path(self.tmp.name)
    def tearDown(self): self.tmp.cleanup()

    def test_limit_holds_total_speed(self):
        got = []
        lim = N.Limiter(lambda: 80 * 125000)               # 80 Mbps = 10 MB/s，3 条连接共用
        t0 = time.time(); r = N.download(self.f, self.d, conns=3, limiter=lim, progress=got.append); dt = time.time() - t0
        self.assertEqual(Path(r['saved']).read_bytes(), DATA)
        self.assertEqual(sum(got), len(DATA))
        self.assertTrue(2.0 <= dt <= 4.5, dt)                 # 25 MB / 10 MB/s ≈ 2.5 s

    def test_unlimited_is_fast(self):
        t0 = time.time(); N.download(self.f, self.d, conns=3, limiter=N.Limiter(lambda: 0)); self.assertLess(time.time() - t0, 2.0)

    def test_stop_then_resume(self):
        seen = [0]
        def prog(n): seen[0] += n
        with self.assertRaises(N.Stopped):
            N.download(self.f, self.d, conns=3, limiter=N.Limiter(lambda: 40 * 125000), stop=lambda: seen[0] > 6 << 20, progress=prog)
        segs = self.d / '片.mp4.segs'
        kept = sum(p.stat().st_size for p in segs.iterdir())
        self.assertGreater(kept, 5 << 20)                      # 已下的留着
        self.assertLess(seen[0], 10 << 20)                     # 叫停后很快停（没下完整个文件）
        again = [0]
        def prog2(n): again[0] += n
        r = N.download(self.f, self.d, conns=2, progress=prog2)   # 换连接数续传
        self.assertEqual(Path(r['saved']).read_bytes(), DATA)
        self.assertLess(again[0], len(DATA) - (5 << 20))      # 只补没下的部分
        self.assertFalse(segs.exists())

    def test_settings_validation(self):
        with tempfile.TemporaryDirectory() as t:
            os.environ['BROLL_CONFIG'] = str(Path(t) / 'none.json')
            c = Config({'library_dir': t, 'runtime_root': t})
            self.assertEqual((c.settings['dl_limit_mbps'], c.settings['dl_conns']), (0, 3))
            self.assertEqual(c.update_settings({'dl_limit_mbps': 300, 'dl_conns': '4'})['dl_conns'], 4)
            for bad in ({'dl_limit_mbps': -1}, {'dl_conns': 0}, {'dl_conns': 40}):
                with self.assertRaises(ValueError): c.update_settings(bad)


if __name__ == '__main__':
    unittest.main()
