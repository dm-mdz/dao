"""建库任务：本地文件夹来源、入库检查（半截入库、工作进程崩溃）、暂停/续跑、让路自动暂停与恢复、泳道。用假工作进程，不需要显卡。"""
import json, os, sys, tempfile, threading, time, unittest
from pathlib import Path
os.environ['BROLL_FAKE_MODEL'] = '1'
HERE = Path(__file__).resolve().parent
os.environ['BROLL_WORKER_CMD'] = json.dumps([sys.executable, str(HERE / 'fake_worker.py'), '--lib', '__LIB__'])
sys.path.insert(0, str(HERE.parent)); sys.path.insert(0, str(HERE))
from core.config import Config
from core.events import Events
from core.library import Library
from core.jobs import Jobs
try:
    from test_core import make_lib
except ImportError:
    from tests.test_core import make_lib


class FakeRes:
    def __init__(self): self.snapshot = {'blockers': [], 'cache': {'used_gb': 0}}


def wait(pred, t=20):
    end = time.time() + t
    while time.time() < end:
        if pred(): return True
        time.sleep(0.2)
    return False


class JobTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); d = Path(self.tmp.name)
        (d / 'lib').mkdir(); make_lib(d / 'lib')
        os.environ['BROLL_WORKER_CMD'] = json.dumps([sys.executable, str(HERE / 'fake_worker.py'), '--lib', str(d / 'lib')])
        self.src = d / 'src' / '某纪录片'; self.src.mkdir(parents=True)
        for n in ['第1集.mp4', '第2集.mp4', '第3集_half.mp4', '说明.txt']:
            (self.src / n).write_bytes(os.urandom(100))
        os.environ['BROLL_CONFIG'] = str(d / 'none.json')
        self.cfg = Config({'library_dir': str(d / 'lib'), 'runtime_root': str(d), 'cache_dir': str(d / 'cache')})
        self.lib = Library(self.cfg.lib); self.res = FakeRes(); self.ev = Events()
        self.jobs = Jobs(self.cfg, self.lib, self.res, self.ev)

    def tearDown(self):
        self.jobs.close(); self.tmp.cleanup()

    def job(self): return self.jobs.state()['jobs'][0]

    def test_folder_job_verifies_and_flags_half_indexed(self):
        self.jobs.create({'kind': 'folder', 'folder': str(self.src.parent)})
        self.assertEqual(self.job()['total'], 3)
        self.assertTrue(wait(lambda: self.job()['status'] == 'done'), self.job())
        j = self.job(); self.assertEqual((j['done'], j['failed']), (2, 1))
        chk = self.jobs.state()['checks']; self.assertIn('覆盖', chk[0]['why'])
        lanes = self.jobs.state()['lanes']
        self.assertTrue(any(s['lane'] == '字幕识别' for s in lanes['spans']))
        self.assertIsNotNone(lanes['bottleneck'])
        for f in ['第1集.mp4', '第2集.mp4']: self.assertTrue((self.src / f).exists())     # 本地原片不删
        self.assertTrue(wait(lambda: self.jobs.worker is None, 10))                       # 做完还显存

    def test_pause_after_current_and_resume(self):
        for i in range(4, 9): (self.src / f'第{i}集.mp4').write_bytes(os.urandom(100))
        st = self.jobs.create({'kind': 'folder', 'folder': str(self.src.parent)}); jid = st['jobs'][0]['id']
        self.assertTrue(wait(lambda: self.job()['done'] >= 1))
        self.jobs.post(f'/api/jobs/{jid}/pause', {})
        self.assertTrue(wait(lambda: self.job()['status'] == 'paused'))
        self.assertIsNone(self.jobs.worker)
        n = self.job()['done'] + self.job()['failed']; self.assertLess(n, 8)
        self.jobs.post(f'/api/jobs/{jid}/resume', {})
        self.assertTrue(wait(lambda: self.job()['status'] == 'done', 30), self.job())
        self.assertEqual(self.job()['done'] + self.job()['failed'], 8)

    def test_yield_auto_pause_and_auto_resume(self):
        for i in range(4, 12): (self.src / f'第{i}集.mp4').write_bytes(os.urandom(100))
        self.jobs.create({'kind': 'folder', 'folder': str(self.src.parent)})
        self.assertTrue(wait(lambda: self.job()['done'] >= 1))
        self.res.snapshot['blockers'] = ['DaVinci Resolve']
        self.assertTrue(wait(lambda: self.job()['status'] == 'paused'))
        self.assertIn('DaVinci', self.job()['pause_reason'])
        self.res.snapshot['blockers'] = []
        self.assertTrue(wait(lambda: self.job()['status'] == 'done', 30), self.job())

    def test_worker_crash_goes_to_checks_and_job_continues(self):
        (self.src / '第0集_crash.mp4').write_bytes(os.urandom(100))
        self.jobs.create({'kind': 'folder', 'folder': str(self.src.parent)})
        self.assertTrue(wait(lambda: self.job()['status'] == 'done', 30), self.job())
        whys = [c['why'] for c in self.jobs.state()['checks']]
        self.assertTrue(any('工作进程退出' in w for w in whys), whys)


if __name__ == '__main__':
    unittest.main()
