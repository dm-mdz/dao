"""建库任务：来源（百度网盘分类 / 本地文件夹）→ 下载 → 工作进程逐集建库 → 入库检查 → 清缓存。

- 一次只跑一个任务（显卡只有一块）；其余排队。任务状态存库目录 jobs.json，服务重启后能续跑（库里已有的跳过）。
- 暂停 = “这集做完后暂停”：停止喂新的集，正在做的做完；做完后退出工作进程把显存还出去。
- 让路：设置里勾选的程序（达芬奇、AE……）一打开，自动按上面的方式暂停；程序关了自动续跑（只续自动暂停的）。
- 入库检查：每集写完后核对库里的记录、向量、缩略图、镜头覆盖率和镜头密度；不合格的不删缓存，列进“入库检查”。
- 泳道：每道工序的开始/结束时间留最近 30 分钟，界面画成泳道图，同时算每道工序的忙碌比例找瓶颈。"""
import collections
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import threading
import time
import uuid
from pathlib import Path

import numpy as np

from .resources import NOWIN, dir_size

LANES = ['下载', '解码', '切镜头', '画面特征', '缩略图', '字幕识别', '台标', '写库', '入库检查', '清缓存']
LANE_DEV = {'下载': '网络', '解码': '显卡 NVDEC', '切镜头': '显卡', '画面特征': '显卡', '缩略图': 'CPU', '字幕识别': '显卡 OCR',
            '台标': 'CPU', '写库': '磁盘', '入库检查': 'CPU', '清缓存': '磁盘'}
VEXT = ('.mp4', '.mov', '.mkv', '.ts', '.avi', '.flv', '.wmv', '.m4v', '.mpg', '.mpeg', '.webm')
WINDOW = 30 * 60


class Lanes:
    def __init__(self):
        self.lock = threading.Lock()
        self.spans = collections.deque(maxlen=4000)   # {lane, item, label, t0, t1, state}
        self.open = {}

    def start(self, lane, item, label, t=None):
        with self.lock:
            sp = {'lane': lane, 'item': item, 'label': label, 't0': t or time.time(), 't1': None, 'state': 'run'}
            self.open[(lane, item)] = sp; self.spans.append(sp)
            return sp

    def end(self, lane, item, state='ok', t=None, **extra):
        with self.lock:
            sp = self.open.pop((lane, item), None)
            if sp:
                sp['t1'] = t or time.time(); sp['state'] = state; sp.update(extra)
            return sp

    def snapshot(self, window=WINDOW):
        now = time.time()
        with self.lock:
            spans = [dict(s) for s in self.spans if (s['t1'] or now) >= now - window]
        busy = {}
        for lane in LANES:
            iv = sorted((max(s['t0'], now - window), s['t1'] or now) for s in spans if s['lane'] == lane)
            tot, cur = 0.0, None
            for a, b in iv:                         # 合并重叠区间（下载可能并行）
                if cur and a <= cur[1]: cur[1] = max(cur[1], b)
                else:
                    if cur: tot += cur[1] - cur[0]
                    cur = [a, b]
            if cur: tot += cur[1] - cur[0]
            first = min((s['t0'] for s in spans), default=now)
            span = max(1.0, now - max(first, now - window))
            busy[lane] = round(min(1.0, tot / span), 3)
        work = {k: v for k, v in busy.items() if k not in ('下载', '入库检查', '清缓存')}
        neck = max(work, key=work.get) if work and max(work.values()) > 0 else None
        return {'now': now, 'window': window, 'lanes': [{'name': l, 'dev': LANE_DEV[l], 'busy': busy[l]} for l in LANES],
                'spans': spans, 'bottleneck': neck}


class Jobs:
    def __init__(self, cfg, lib, res, events):
        self.cfg, self.lib, self.res, self.events = cfg, lib, res, events
        self.lock = threading.RLock()
        self.path = cfg.lib / 'jobs.json'
        self.lanes = Lanes()
        self.jobs, self.checks = [], []
        self._load()
        self.worker = None
        self.inflight = {}           # item -> job item dict（已交给工作进程、未结束）
        self.ready = collections.deque()   # 已下载/本地就绪，等着交给工作进程
        self.dl_threads = {}
        self._mlock = threading.Lock()
        self._samples = collections.deque()      # (时间, 字节) 最近几秒收到的数据，算下载速度
        self._dl = None                          # 正在下载的那集：{item, name, size, got, t0}
        self._limiter = None
        self._stop = threading.Event()
        self._new_in_lib, self._last_reload = 0, time.time()
        for j in self.jobs:          # 服务重启：运行中的任务改成暂停，等用户/自动续跑
            if j['status'] in ('running', 'pausing', 'stopping'):
                j['status'] = 'paused'; j['pause_reason'] = '服务重启'
        threading.Thread(target=self._loop, daemon=True, name='jobs').start()

    # ------------------------------------------------------------------ persistence
    def _load(self):
        try:
            d = json.loads(self.path.read_text(encoding='utf-8'))
            self.jobs, self.checks = d.get('jobs', []), d.get('checks', [])
        except (OSError, ValueError):
            pass

    @staticmethod
    def _public(job):
        return {k: v for k, v in job.items() if not k.startswith('_')}

    def _save(self):
        tmp = self.path.with_suffix('.tmp')
        tmp.write_text(json.dumps({'jobs': [self._public(j) for j in self.jobs], 'checks': self.checks}, ensure_ascii=False, indent=1), encoding='utf-8')
        os.replace(tmp, self.path)

    def _pub(self, kind, **kw):
        self.events.publish('job', dict(kind=kind, **kw))

    # ------------------------------------------------------------------ sources
    def netdisk_files(self):
        p = self.cfg.netdisk_data / 'index' / 'files.jsonl'
        if not p.exists():
            return []
        return [json.loads(l) for l in open(p, encoding='utf-8')]

    def sources(self):
        """网盘各分类：视频数、大小、已入库数；以及已建过的本地文件夹。"""
        have = set(self.lib.videos)
        cats = {}
        for f in self.netdisk_files():
            if f.get('isdir') or not f['path'].lower().endswith(VEXT):
                continue
            parts = f['path'].split('/')
            if len(parts) < 6: continue
            c = cats.setdefault(parts[4], {'name': parts[4], 'files': 0, 'gb': 0.0, 'indexed': 0, 'hours': 0.0})
            c['files'] += 1; c['gb'] += f.get('size', 0) / 1e9; c['indexed'] += f.get('md5') in have
        for c in cats.values(): c['gb'] = round(c['gb'], 1)
        folders = sorted({j['folder'] for j in self.jobs if j['kind'] == 'folder'})
        return {'netdisk': sorted(cats.values(), key=lambda c: c['name']), 'folders': folders,
                'netdisk_index': str(self.cfg.netdisk_data / 'index' / 'files.jsonl')}

    def _items_for(self, job):
        have = set(self.lib.videos)
        items = []
        if job['kind'] == 'netdisk':
            cats = job['cats']
            for f in self.netdisk_files():
                if f.get('isdir') or not f['path'].lower().endswith(VEXT): continue
                p = f['path'].split('/')
                if len(p) < 6 or p[4] not in cats: continue
                if f.get('md5') in have: continue
                items.append({'item': f['md5'], 'kind': 'netdisk', 'file': f, 'size': f.get('size', 0), 'name': p[-1],
                              'meta': {'source': '网盘纪录片', 'netdisk': f['path'], 'md5': f['md5'], 'category': p[4],
                                       'series': p[5] if len(p) > 6 else Path(p[-1]).stem, 'season': '/'.join(p[6:-1]) or None}})
            items.sort(key=lambda x: (cats.index(x['meta']['category']), x['meta']['netdisk']))
        else:
            root = Path(job['folder'])
            for dp, _, fs in os.walk(root):
                for n in sorted(fs):
                    if not n.lower().endswith(VEXT): continue
                    full = Path(dp) / n; rel = full.relative_to(root).parts
                    items.append({'item': 'local:' + str(full), 'kind': 'folder', 'path': str(full), 'size': full.stat().st_size, 'name': n,
                                  'meta': {'source': job.get('source_label') or '本地文件夹', 'category': job.get('category') or root.name,
                                           'series': rel[0] if len(rel) > 1 else root.name, 'season': '/'.join(rel[1:-1]) or None,
                                           'title': full.stem}})
        return items

    # ------------------------------------------------------------------ API
    def state(self):
        with self.lock:
            act = self.active()
            return {'jobs': [self._public(j) for j in self.jobs], 'active': act['id'] if act else None, 'checks': self.checks,
                    'worker': {'running': bool(self.worker and self.worker['proc'].poll() is None),
                               'ready': bool(self.worker and self.worker.get('ready')), 'inflight': list(self.inflight)},
                    'queue': {'ready': len(self.ready)}, 'lanes': self.lanes.snapshot(), 'download': self.download_state(),
                    'cache': {'used_gb': self.res.snapshot.get('cache', {}).get('used_gb'), 'limit_gb': self.cfg.settings['cache_limit_gb']},
                    'blockers': self.res.snapshot.get('blockers', [])}

    def post(self, path, body):
        parts = path.strip('/').split('/')          # api jobs [id|create|checks] [action]
        with self.lock:
            if parts[2:] == ['create']:
                return self.create(body)
            if parts[2:3] == ['checks']:
                return self.check_action(parts[3], parts[4] if len(parts) > 4 else '', body)
            job = next((j for j in self.jobs if j['id'] == parts[2]), None) if len(parts) > 2 else None
            if not job: raise KeyError('没有这个任务')
            act = parts[3] if len(parts) > 3 else ''
            if act == 'pause': self._pause(job, '手动：这集做完后暂停', auto=False)
            elif act == 'resume': self._resume(job)
            elif act == 'stop': self._stopjob(job)
            elif act == 'delete':
                if job['status'] in ('running', 'pausing', 'stopping'): raise ValueError('先停止再删除')
                self.jobs.remove(job)
            else: raise KeyError('没有这个操作')
            self._save(); self._pub('changed', id=job['id'])
            return self.state()

    def create(self, body):
        kind = body.get('kind')
        if kind == 'netdisk':
            cats = body.get('cats') or []
            if not cats: raise ValueError('至少选一个网盘分类')
            name = body.get('name') or '百度网盘 · ' + ' ＋ '.join(cats)
            job = {'kind': 'netdisk', 'cats': cats}
        elif kind == 'folder':
            folder = body.get('folder', '').strip()
            if not folder or not Path(folder).is_dir(): raise ValueError('文件夹不存在：' + folder)
            name = body.get('name') or '本地 · ' + Path(folder).name
            job = {'kind': 'folder', 'folder': folder, 'category': body.get('category'), 'source_label': body.get('source_label')}
        else:
            raise ValueError('kind 只能是 netdisk 或 folder')
        job.update({'id': uuid.uuid4().hex[:10], 'name': name, 'status': 'queued', 'created': time.time(),
                    'done': 0, 'skipped': 0, 'failed': 0, 'total': None, 'bytes_done': 0, 'pause_reason': None, 'auto_paused': False})
        items = self._items_for(job); job['total'] = len(items); job['total_gb'] = round(sum(i['size'] for i in items) / 1e9, 1)
        self.jobs.append(job); self._save(); self._pub('created', id=job['id'])
        return self.state()

    def check_action(self, item, act, body):
        c = next((c for c in self.checks if c['item'] == item), None)
        if not c: raise KeyError('入库检查里没有这一项')
        if act == 'dismiss':
            c['status'] = 'dismissed'; c['note'] = body.get('note', '')
        elif act == 'retry':
            c['status'] = 'retry'
        else:
            raise KeyError('没有这个操作')
        self._save(); return self.state()

    # ------------------------------------------------------------------ control
    def active(self):
        return next((j for j in self.jobs if j['status'] in ('running', 'pausing', 'stopping')), None)

    def _pause(self, job, why, auto):
        if job['status'] in ('running',):
            job['status'] = 'pausing'; job['pause_reason'] = why; job['auto_paused'] = auto
        elif job['status'] == 'queued':
            job['status'] = 'paused'; job['pause_reason'] = why; job['auto_paused'] = auto

    def _resume(self, job):
        if job['status'] in ('paused', 'stopped', 'error', 'done'):
            if job['status'] == 'done':
                items = self._items_for(job)
                if not items: return
            job['status'] = 'queued'; job['pause_reason'] = None; job['auto_paused'] = False

    def _stopjob(self, job):
        if job['status'] in ('running', 'pausing'):
            job['status'] = 'stopping'
        elif job['status'] in ('queued', 'paused'):
            job['status'] = 'stopped'

    # ------------------------------------------------------------------ worker
    def _start_worker(self):
        env = dict(os.environ, PYTHONIOENCODING='utf-8', HF_HOME=self.cfg.hf_home, HF_HUB_OFFLINE='1', TRANSFORMERS_VERBOSITY='error')
        py = self.cfg.python if Path(self.cfg.python).exists() else sys.executable
        cmd = [py, '-X', 'utf8', '-m', 'pipeline.worker', '--lib', str(self.cfg.lib), '--ffmpeg', self.cfg.ffmpeg, '--clip-model', self.cfg.clip_model, '--clip-dtype', getattr(self.cfg, 'clip_dtype', 'fp16')]
        if os.environ.get('BROLL_WORKER_CMD'):            # 测试用假工作进程
            cmd = json.loads(os.environ['BROLL_WORKER_CMD'])
        errlog = open(self.cfg.lib / 'worker.err.log', 'a', encoding='utf-8')
        proc = subprocess.Popen(cmd, cwd=str(Path(__file__).resolve().parents[1]), env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=errlog, text=True, encoding='utf-8', bufsize=1, creationflags=NOWIN)
        self.worker = {'proc': proc, 'ready': False, 'started': time.time(), 'err': errlog}
        threading.Thread(target=self._read_worker, args=(proc,), daemon=True, name='worker-out').start()
        self._pub('worker', state='starting')

    def _send(self, cmd):
        try:
            self.worker['proc'].stdin.write(json.dumps(cmd, ensure_ascii=False) + '\n'); self.worker['proc'].stdin.flush()
            return True
        except (OSError, ValueError, AttributeError):
            return False

    def _quit_worker(self):
        if self.worker and self.worker['proc'].poll() is None:
            self._send({'cmd': 'quit'})
            try:
                self.worker['proc'].wait(30)
            except subprocess.TimeoutExpired:
                self.worker['proc'].kill()
        if self.worker:
            for f in (self.worker['proc'].stdin, self.worker['err']):
                try:
                    f.close()
                except OSError:
                    pass
        self.worker = None
        self._pub('worker', state='stopped')

    def _read_worker(self, proc):
        for line in proc.stdout:
            try:
                ev = json.loads(line)
            except ValueError:
                continue
            try:
                self._on_event(ev)
            except Exception as e:
                self.events.publish('error', {'where': 'jobs', 'error': f'{type(e).__name__}: {e}'})
        rc = proc.wait()
        with self.lock:
            if self.worker and self.worker['proc'] is proc:
                for item, it in list(self.inflight.items()):      # 工作进程意外退出：在途的集记入库检查，缓存保留
                    for lane in LANES:
                        self.lanes.end(lane, item, 'fail')
                    self._fail(it, f'工作进程退出（代码 {rc}），缓存保留，主体跑完后重试')
                self.inflight.clear()
                self.worker['err'].close(); self.worker = None
                self._pub('worker', state='exited', rc=rc)

    def _on_event(self, ev):
        with self.lock:
            kind, item = ev.get('ev'), ev.get('item')
            if kind == 'ready':
                self.worker['ready'] = True; self._pub('worker', state='ready', seconds=ev.get('seconds'), vram=ev.get('vram')); return
            if kind == 'stage':
                it = self.inflight.get(item, {})
                if ev['state'] == 'start': self.lanes.start(ev['stage'], item, it.get('name', item), ev['t'])
                else: self.lanes.end(ev['stage'], item, 'ok' if ev['state'] == 'end' else 'fail', ev['t'], seconds=ev.get('seconds'))
                self.events.publish('stage', {'item': item, 'name': it.get('name'), 'stage': ev['stage'], 'state': ev['state'], 't': ev['t']})
                return
            it = self.inflight.pop(item, None)
            if it is None: return
            job = next((j for j in self.jobs if j['id'] == it['job']), None)
            if kind == 'skip':
                if job: job['skipped'] += 1
                self._cleanup(it)
            elif kind == 'done':
                self._verify(it, ev, job)
            elif kind in ('error', 'fatal'):
                self._fail(it, ev.get('error', '未知错误'))
            self._save()
            self._pub('progress', id=it['job'], item=item, result=kind)

    # ------------------------------------------------------------------ check & cleanup
    def _verify(self, it, ev, job):
        item = it['item']; md5 = ev.get('md5'); sp = self.lanes.start('入库检查', item, it['name'])
        problems = []
        try:
            con = sqlite3.connect(self.cfg.lib / 'broll.sqlite', timeout=30)
            try:
                v = con.execute('select duration, nshots from videos where md5=?', (md5,)).fetchone()
                rows = con.execute('select dur, thumb from shots where md5=?', (md5,)).fetchall()
            finally:
                con.close()
            if not v: problems.append('库里没有这集的记录')
            else:
                dur, n = v
                if not n or len(rows) != n: problems.append(f'镜头数不一致（记录 {n}，实际 {len(rows)}）')
                emb = self.cfg.lib / 'emb' / f'{md5}.npy'
                if not emb.exists(): problems.append('缺镜头向量')
                elif np.load(emb, mmap_mode='r').shape[0] != len(rows): problems.append('向量数和镜头数不一致')
                cover = sum(r[0] for r in rows) / dur if dur else 0
                if cover < 0.9: problems.append(f'镜头只覆盖 {cover:.0%} 时长（半截入库？）')
                per_min = len(rows) / (dur / 60) if dur else 0
                if dur and not 1.0 <= per_min <= 60: problems.append(f'镜头密度异常：{per_min:.1f} 个/分钟')
                from . import thumbs as _thumbs
                existing_thumbs = _thumbs.list_thumb_names(self.cfg.lib, md5)
                missing = sum(1 for r in rows for t in (r[1] or '').split(',') if t and t not in existing_thumbs)
                if missing: problems.append(f'缺 {missing} 张缩略图')
                it['density'] = round(per_min, 1); it['coverage'] = round(cover, 3)
        except Exception as e:
            problems.append(f'检查出错：{e}')
        self.lanes.end('入库检查', item, 'ok' if not problems else 'fail')
        if problems:
            self._fail(it, '；'.join(problems)); return
        if job:
            job['done'] += 1; job['bytes_done'] += it.get('size', 0)
        self._new_in_lib += 1
        self._cleanup(it)

    def _fail(self, it, why):
        job = next((j for j in self.jobs if j['id'] == it['job']), None)
        if job: job['failed'] += 1
        rec = {'item': it['item'], 'job': it['job'], 'name': it['name'], 'why': why, 'time': time.time(), 'status': 'open',
               'kept': it.get('path') if it['kind'] == 'netdisk' else None, 'meta': it.get('meta')}
        self.checks = [c for c in self.checks if c['item'] != it['item']] + [rec]
        self._pub('check', item=it['item'], why=why)

    def _cleanup(self, it):
        if it['kind'] != 'netdisk' or not it.get('path'):
            return                                       # 本地文件夹的原片永远不删
        sp = self.lanes.start('清缓存', it['item'], it['name'])
        p = Path(it['path'])
        try:
            if p.exists(): p.unlink()
            d = p.parent
            if d.parent == self.cfg.cache and d.exists(): shutil.rmtree(d, ignore_errors=True)
            self.lanes.end('清缓存', it['item'], 'ok')
        except OSError as e:
            self.lanes.end('清缓存', it['item'], 'fail', error=str(e))

    # ------------------------------------------------------------------ download
    def _netdisk(self):
        d = str(self.cfg.netdisk_tool.parent)               # 用仓库里的网盘工具（以前误用运行目录里 10-23 的旧副本）
        if d not in sys.path: sys.path.insert(0, d)
        import netdisk as N                               # noqa: E402
        if self._limiter is None:                         # 所有连接共用；每次现读设置，界面改了立即生效
            self._limiter = N.Limiter(lambda: float(self.cfg.settings.get('dl_limit_mbps') or 0) * 125000)
        return N

    def _meter(self, n):
        now = time.time()
        with self._mlock:
            self._samples.append((now, n))
            while self._samples and self._samples[0][0] < now - 5: self._samples.popleft()
            if self._dl: self._dl['got'] += n

    def download_state(self):
        now = time.time()
        with self._mlock:
            recent = [(t, n) for t, n in self._samples if t >= now - 3]
            dl = dict(self._dl) if self._dl else None
        span = min(3.0, max(1.0, now - recent[0][0])) if recent else 3.0
        bps = sum(n for _, n in recent) / span if recent else 0
        return {'active': bool(dl), 'name': dl and dl['name'], 'size': dl and dl['size'], 'got': dl and dl['got'],
                'mbps': round(bps * 8 / 1e6, 1), 'MBps': round(bps / 1e6, 2),
                'limit_mbps': self.cfg.settings.get('dl_limit_mbps', 0), 'conns': self.cfg.settings.get('dl_conns', 3)}

    def _download(self, job, it):
        N = self._netdisk()
        d = self.cfg.cache / it['item']; d.mkdir(parents=True, exist_ok=True)
        have = sum(p.stat().st_size for p in d.rglob('*') if p.is_file())       # 上次下了一半的接着算
        with self._mlock:
            self._dl = {'item': it['item'], 'name': it['name'], 'size': it.get('size', 0), 'got': have, 't0': time.time()}
        self.lanes.start('下载', it['item'], it['name'])
        stop = lambda: job['status'] != 'running' or self._stop.is_set()        # 暂停/停止：几秒内停下，不等这集下完
        err = '未知错误'
        try:
            for k in range(3):
                try:
                    r = N.download(it['file'], d, conns=int(self.cfg.settings.get('dl_conns') or 3),
                                   limiter=self._limiter, stop=stop, progress=self._meter)
                    it['path'] = r['saved']; self.lanes.end('下载', it['item'], 'ok')
                    with self.lock: self.ready.append(it)
                    return
                except N.Stopped:
                    self.lanes.end('下载', it['item'], 'paused'); return
                except BaseException as e:
                    err = repr(e)[:300]
                    if stop(): self.lanes.end('下载', it['item'], 'paused'); return
                    time.sleep(20)
            self.lanes.end('下载', it['item'], 'fail', error=err)
            with self.lock:
                it['job'] = job['id']; self._fail(it, '下载失败：' + err); self._save()
        finally:
            with self._mlock: self._dl = None

    def _downloader(self, job, items):
        for it in items:
            while True:
                with self.lock:
                    st = job['status']
                if st not in ('running',): return
                # 上次已下好（或下了一半）的这集已经占着缓存：直接续用，不等空间。
                # 否则重启后缓存被旧下载占满时，任务会一直等空间、永远不开工。
                cached = (self.cfg.cache / it['item']).is_dir()
                used = dir_size(self.cfg.cache) / 1e9 if self.cfg.cache.exists() else 0
                if (cached or used + it['size'] / 1e9 <= self.cfg.settings['cache_limit_gb']) and len(self.ready) < 4:
                    break
                time.sleep(10)
            it['job'] = job['id']
            self._download(job, it)

    # ------------------------------------------------------------------ main loop
    def _loop(self):
        while not self._stop.wait(2):
            try:
                self._tick()
            except Exception as e:
                self.events.publish('error', {'where': 'jobs.tick', 'error': f'{type(e).__name__}: {e}'})

    def _tick(self):
        if self._new_in_lib and time.time() - self._last_reload > 60:      # 新入库的镜头一分钟内可检索
            self._new_in_lib, self._last_reload = 0, time.time()
            threading.Thread(target=lambda: self.events.publish('library', self.lib.load()), daemon=True).start()
        with self.lock:
            blockers = self.res.snapshot.get('blockers') or []
            job = self.active()
            if job is None:
                for j in self.jobs:                      # 自动暂停的，让路程序关了就续跑
                    if j['status'] == 'paused' and j.get('auto_paused') and not blockers:
                        j['status'] = 'queued'; j['pause_reason'] = None; j['auto_paused'] = False
                nxt = next((j for j in self.jobs if j['status'] == 'queued'), None)
                if nxt and not blockers:
                    self._begin(nxt)
                elif self.worker and not self.inflight:
                    self._quit_worker()                 # 没活干就把显存还出去
                return
            if blockers and job['status'] == 'running':
                self._pause(job, '让路：' + '、'.join(blockers) + ' 已打开，这集做完后暂停', auto=True)
                self._pub('changed', id=job['id'])
            if job['status'] in ('pausing', 'stopping'):
                if not self.inflight:
                    job['status'] = 'paused' if job['status'] == 'pausing' else 'stopped'
                    self.ready = collections.deque(i for i in self.ready if i['job'] != job['id'])
                    self._quit_worker(); self._save(); self._pub('changed', id=job['id'])
                return
            # running：喂工作进程，在途最多 2 集（一集解码、一集建库）
            if self.worker is None:
                self._start_worker(); return
            if not self.worker.get('ready'):
                return
            if job['kind'] == 'folder':
                while len(self.ready) < 2 and job.get('_pending'):
                    it = job['_pending'].pop(0); it['job'] = job['id']; self.ready.append(it)
            while len(self.inflight) < 2 and self.ready:
                it = self.ready.popleft()
                self.inflight[it['item']] = it
                if not self._send({'cmd': 'index', 'item': it['item'], 'path': it['path'], 'meta': it['meta']}):
                    self.inflight.pop(it['item']); self.ready.appendleft(it); break
            dl_alive = job['kind'] == 'netdisk' and self.dl_threads.get(job['id']) and self.dl_threads[job['id']].is_alive()
            if not self.inflight and not self.ready and not dl_alive and not job.get('_pending'):
                job['status'] = 'done'; job['finished'] = time.time(); self._save(); self._pub('changed', id=job['id'])

    def _begin(self, job):
        items = self._items_for(job)
        retry = {c['item'] for c in self.checks if c['status'] == 'retry' and c['job'] == job['id']}
        self.checks = [c for c in self.checks if c['item'] not in retry]
        job['status'] = 'running'; job['started'] = job.get('started') or time.time(); job['total'] = job['done'] + job['skipped'] + len(items)
        open_fail = {c['item'] for c in self.checks if c['status'] == 'open'}
        items = [i for i in items if i['item'] not in open_fail]          # 待处理的先不重跑，主体跑完后再重试
        if job['kind'] == 'netdisk':
            th = threading.Thread(target=self._downloader, args=(job, items), daemon=True, name='download')
            self.dl_threads[job['id']] = th; th.start()
        else:
            job['_pending'] = items
        self._save(); self._pub('changed', id=job['id'])

    def close(self):
        self._stop.set()
        with self.lock:
            for j in self.jobs:
                if j['status'] in ('running', 'pausing', 'stopping'):
                    j['status'] = 'paused'; j['pause_reason'] = '服务退出'
            self._save()
        self._quit_worker()
