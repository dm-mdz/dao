"""百度网盘官方开放平台工具（仅标准库）。说明见同目录 README.md。
用法：
  netdisk.py auth-start                     # 设备码授权第一步：打印给用户的网址和验证码
  netdisk.py auth-poll                      # 用户点“允许”后取令牌
  netdisk.py whoami
  netdisk.py ls <网盘目录>
  netdisk.py search <关键词> [目录]
  netdisk.py meta <网盘文件路径>             # 含 dlink 是否拿得到
  netdisk.py get <网盘文件路径> <本地目录或文件> [--bytes N] [--conns 8] [--limit-mbps 0]   # 多连接分段下载，断点续传；--limit-mbps 限总速度（0=不限）
  netdisk.py index [网盘根目录] [--name 名]   # 递归扫描建目录索引（默认本机配置的 default_root），覆盖旧索引；--name 另存一份（如整盘 / 存 all）
  netdisk.py dupes [--name 名] [--min-mb 100] [--json 输出]   # 按 md5+大小找重复文件（只读，不删）
  netdisk.py find <词1> [词2 ...] [--ext mp4] [--live]   # 先查本地索引（所有词都要命中），查不到自动改用网盘实时搜索
  netdisk.py pull <本地目录> <网盘路径或关键词> [...]      # 批量下到工程目录；关键词须在索引里唯一命中；已存在同大小文件跳过
  netdisk.py clip <网盘文件路径> <开始 hh:mm:ss> <结束> <输出.mp4>   # 只取一段（ffmpeg 直接读网盘，不下整集）
"""
import importlib.util, json, os, platform, shutil, sys, time, urllib.parse, urllib.request
# 经验（2026-10-23）：filemanager 批量异步删除多个大文件夹会整体失败（taskquery task_errno 4）；改成每次一个、async=0 就成功。移动同理每批 3–5 项。
from pathlib import Path
# 本机路径取自 qi/private/config/<电脑名>.json 的 "netdisk" 段（secrets_dir、data_dir、default_root），
# 并通过 ti/qi/public/dao_paths.py 展开全局根变量；也可用环境变量 NETDISK_SECRETS / NETDISK_DATA 覆盖。凭证与令牌只放 secrets_dir，永不进仓库。
REPO = Path(__file__).resolve().parents[5]


def _read_machine_json(path: Path):
    for p in Path(__file__).resolve().parents:
        mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
        if mod_path.is_file():
            spec = importlib.util.spec_from_file_location('_dao_paths_netdisk', mod_path)
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                cfg, _ = mod.load_config(path)
                return cfg
    return json.loads(path.read_text(encoding='utf-8-sig'))


def machine_config():
    explicit = os.environ.get('DAO_PATHS') or os.environ.get('VW3_PATHS')
    if explicit and Path(explicit).is_file():
        return _read_machine_json(Path(explicit))
    folder = REPO / 'qi/private/config'
    host = (os.environ.get('COMPUTERNAME') or platform.node()).strip().upper()
    own = folder / f'{host}.json'
    if not own.is_file():
        c = sorted(folder.glob('*.json')) if folder.is_dir() else []
        own = c[0] if len(c) == 1 else None
    return _read_machine_json(own) if own else {}
MC = machine_config(); NC = MC.get('netdisk', {})
SEC = Path(os.environ.get('NETDISK_SECRETS') or NC.get('secrets_dir') or sys.exit('未配置 netdisk.secrets_dir（qi/private/config/<电脑名>.json）'))
DATA = Path(os.environ.get('NETDISK_DATA') or NC.get('data_dir') or SEC.parent / 'netdisk')
CFG = json.loads((SEC / 'baidu_netdisk.json').read_text(encoding='utf-8'))
TOK = SEC / 'baidu_netdisk_token.json'
UA = {'User-Agent': 'pan.baidu.com'}
op = urllib.request.build_opener(urllib.request.ProxyHandler({}))

def http(url, params=None, data=None, headers=None, timeout=60, raw=False):
    if params: url += ('&' if '?' in url else '?') + urllib.parse.urlencode(params)
    req = urllib.request.Request(url, data=urllib.parse.urlencode(data).encode() if isinstance(data, dict) else data, headers={**UA, **(headers or {})})
    if raw: return op.open(req, timeout=timeout)
    with op.open(req, timeout=timeout) as r:
        return json.loads(r.read().decode('utf-8'))

def save_tok(j):
    j['obtained_at'] = int(time.time()); TOK.write_text(json.dumps(j, ensure_ascii=False), encoding='utf-8')

def token():
    t = json.loads(TOK.read_text(encoding='utf-8'))
    if time.time() > t['obtained_at'] + t.get('expires_in', 0) - 86400:
        j = http('https://openapi.baidu.com/oauth/2.0/token', {'grant_type': 'refresh_token', 'refresh_token': t['refresh_token'], 'client_id': CFG['app_key'], 'client_secret': CFG['secret_key']})
        if 'access_token' not in j: sys.exit('refresh failed: ' + json.dumps(j))
        save_tok(j); t = j
    return t['access_token']

def api(path, params, data=None):
    j = http('https://pan.baidu.com' + path, {**params, 'access_token': token()}, data)
    if j.get('errno', 0) not in (0, None): print(json.dumps({'errno': j.get('errno'), 'msg': j.get('errmsg') or j.get('show_msg')}, ensure_ascii=False))
    return j

IDX = DATA / 'index'
DEFAULT_ROOT = NC.get('default_root', '/')
def load_index(name=None):
    d = IDX / name if name else IDX
    p = d / 'files.jsonl'
    if not p.exists(): return [], None
    meta = json.loads((d / 'meta.json').read_text(encoding='utf-8'))
    return [json.loads(l) for l in p.read_text(encoding='utf-8').splitlines() if l], meta
def build_index(root, name=None):
    # 按文件类型递归列文件（categorylist，1~7 类覆盖全部文件，每次 1000 个，与文件夹数量无关；整盘 10 万文件约 4 分钟）。
    # 递归列目录 listall 只允许 /apps（errno 20020），逐层 list 太慢（每个文件夹一次请求），都不用。
    out, t0, calls = {}, time.time(), 0
    for cat in range(1, 8):
        start = 0
        while True:
            for attempt in range(6):
                try:
                    j = http('https://pan.baidu.com/rest/2.0/xpan/multimedia', {'method': 'categorylist', 'category': cat, 'parent_path': root, 'recursion': 1, 'start': start, 'limit': 1000, 'show_dir': 0, 'access_token': token()}, timeout=60); calls += 1
                except Exception as e:
                    j = {'errno': -9, 'net': str(e)[:80]}
                if j.get('errno', 0) == 0: break
                time.sleep(3 * (attempt + 1))
            if j.get('errno', 0) != 0: sys.exit(f"categorylist errno {j.get('errno')} cat={cat} start={start}")
            for x in j.get('info') or j.get('list') or []:
                out[x['fs_id']] = {'path': x['path'], 'size': x.get('size', 0), 'isdir': 0, 'fs_id': x['fs_id'], 'mtime': x.get('server_mtime'), 'md5': x.get('md5', ''), 'cat': cat}
            if not j.get('has_more'): break
            start = j.get('cursor', start + 1000)
        print(f'  类型 {cat} 完成，累计 {len(out)} 个文件', flush=True)
    out = list(out.values())
    dirs = sorted({x['path'].rsplit('/', 1)[0] for x in out} - {root.rstrip('/')})
    out += [{'path': p, 'size': 0, 'isdir': 1, 'fs_id': 0, 'mtime': None, 'md5': ''} for p in dirs]
    d = IDX / name if name else IDX; d.mkdir(parents=True, exist_ok=True)
    tmp = d / 'files.jsonl.tmp'
    tmp.write_text('\n'.join(json.dumps(x, ensure_ascii=False) for x in out), encoding='utf-8'); os.replace(tmp, d / 'files.jsonl')
    meta = {'root': root, 'built_at': time.strftime('%Y-%m-%d %H:%M'), 'built_ts': int(time.time()), 'files': sum(1 for x in out if not x['isdir']), 'dirs': sum(1 for x in out if x['isdir']), 'bytes': sum(x['size'] for x in out), 'secs': round(time.time() - t0)}
    (d / 'meta.json').write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding='utf-8')
    return meta
def find(terms, ext=None, live=False):
    rows, meta = ([], None) if live else load_index()
    terms = [t.lower() for t in terms]
    hits = [x for x in rows if not x['isdir'] and all(t in x['path'].lower() for t in terms) and (not ext or x['path'].lower().endswith('.' + ext.lower()))]
    if hits: return hits, 'index ' + meta['built_at']
    j = api('/rest/2.0/xpan/file', {'method': 'search', 'key': terms[0], 'recursion': 1, 'num': 500, 'dir': (meta or {}).get('root', DEFAULT_ROOT)})
    hits = [{'path': x['path'], 'size': x.get('size', 0), 'isdir': x.get('isdir', 0), 'fs_id': x['fs_id']} for x in j.get('list', [])]
    hits = [x for x in hits if not x['isdir'] and all(t in x['path'].lower() for t in terms) and (not ext or x['path'].lower().endswith('.' + ext.lower()))]
    return hits, 'live'
def file_by_path(path):
    rows, _ = load_index()
    f = next((x for x in rows if x['path'] == path), None)
    if f: return f
    parent = path.rsplit('/', 1)[0] or '/'
    lst = api('/rest/2.0/xpan/file', {'method': 'list', 'dir': parent, 'limit': 1000}).get('list', [])
    return next((x for x in lst if x['path'] == path), None)
def dlink(f):
    m = api('/rest/2.0/xpan/multimedia', {'method': 'filemetas', 'fsids': json.dumps([f['fs_id']]), 'dlink': 1})
    dl = (m.get('list') or [{}])[0].get('dlink')
    if not dl: sys.exit('no dlink for ' + f['path'])
    return dl + '&access_token=' + urllib.parse.quote(token())
class Limiter:
    """多个连接共用的限速器（令牌桶）。get_bps() 每次现取，返回每秒字节数，0 或负数 = 不限速；改设置立即生效。"""
    def __init__(self, get_bps):
        import threading
        self.get_bps, self.lock, self.tokens, self.t = get_bps, threading.Lock(), 0.0, time.time()
    def take(self, n):
        bps = self.get_bps() or 0
        with self.lock:
            now = time.time()
            if bps <= 0:
                self.tokens, self.t = 0.0, now; return
            self.tokens = min(bps * 0.25, self.tokens + (now - self.t) * bps)   # 最多攒 0.25 秒的量，不突发
            self.t = now; self.tokens -= n; wait = -self.tokens / bps if self.tokens < 0 else 0
        if wait > 0: time.sleep(wait)
class Stopped(Exception):
    """下载被叫停（暂停/停止）。已下的分段留着，下次同一命令续传。"""
def download(f, dst, lim=None, conns=8, limiter=None, stop=None, progress=None):
    """多连接分段下载，断点续传（分段内也续传）。limiter：Limiter，限总速度；stop()：返回真就尽快停下（抛 Stopped）；
    progress(n)：每收到 n 字节回调一次（测速用）。"""
    import threading
    dst = Path(dst); dst = dst / f['path'].rsplit('/', 1)[1] if dst.is_dir() else dst
    total = lim or int(f.get('size') or 0)
    if total <= 0: sys.exit('unknown size')
    if not lim and dst.exists() and dst.stat().st_size == total:
        return {'saved': str(dst), 'bytes': total, 'skipped': 'exists'}
    url = dlink(f); part = Path(str(dst) + '.part'); t0 = time.time()
    chunk = max(8 << 20, -(-total // 32))     # 分段大小与连接数无关（旧版按 8 连接切成 32 段），改连接数后旧缓存照样续传
    ranges = [(i, min(i + chunk, total) - 1) for i in range(0, total, chunk)]
    segdir = Path(str(dst) + '.segs'); segdir.mkdir(parents=True, exist_ok=True)
    errs = []; lock = threading.Lock(); queue = list(enumerate(ranges)); halt = threading.Event()
    def worker():
        while not halt.is_set():
            with lock:
                if not queue: return
                k, (b0, b1) = queue.pop(0)
            seg = segdir / f'{k:05d}'; need = b1 - b0 + 1
            if seg.exists() and seg.stat().st_size == need: continue
            tmp = segdir / f'{k:05d}.part'
            for attempt in range(5):
                try:
                    have = tmp.stat().st_size if tmp.exists() else 0
                    if have > need: tmp.unlink(); have = 0
                    if have < need:
                        r = http(url, headers={'Range': f'bytes={b0 + have}-{b1}'}, timeout=120, raw=True)
                        try:
                            with open(tmp, 'ab') as out:
                                while True:
                                    if halt.is_set() or (stop and stop()): halt.set(); return
                                    buf = r.read(256 << 10)
                                    if not buf: break
                                    out.write(buf)
                                    if limiter: limiter.take(len(buf))
                                    if progress: progress(len(buf))
                        finally:
                            r.close()
                    if tmp.stat().st_size != need: raise IOError(f'short {tmp.stat().st_size}/{need}')
                    os.replace(tmp, seg); break
                except Exception as e:
                    if attempt == 4:
                        with lock: errs.append(f'{k}: {e}')
                    elif not halt.is_set(): time.sleep(2 * (attempt + 1))
    th = [threading.Thread(target=worker, daemon=True) for _ in range(conns)]
    [t.start() for t in th]; [t.join() for t in th]
    if halt.is_set(): raise Stopped('下载已叫停，已下分段保留，续跑时接着下')
    if errs: sys.exit('segments failed (重跑同一命令可续传): ' + '; '.join(errs[:5]))
    with open(part, 'wb') as out:
        for k in range(len(ranges)): out.write((segdir / f'{k:05d}').read_bytes())
    n = part.stat().st_size
    if n != total: sys.exit(f'size mismatch {n} != {total}')
    os.replace(part, dst)
    for p in segdir.iterdir(): p.unlink()
    segdir.rmdir(); dt = time.time() - t0
    return {'saved': str(dst), 'bytes': n, 'secs': round(dt, 1), 'MBps': round(n / 1e6 / max(dt, 1e-3), 1), 'conns': conns}
FFMPEG = (str(Path(MC['workbench']['ffmpeg_directory']) / 'ffmpeg') if MC.get('workbench', {}).get('ffmpeg_directory') else None) or shutil.which('ffmpeg') or 'ffmpeg'
def main():
    a = sys.argv[1:]; cmd = a[0] if a else ''
    if cmd == 'auth-start':
        j = http('https://openapi.baidu.com/oauth/2.0/device/code', {'response_type': 'device_code', 'client_id': CFG['app_key'], 'scope': 'basic,netdisk'})
        (SEC / 'baidu_netdisk_device.json').write_text(json.dumps(j), encoding='utf-8')
        print(json.dumps({k: j.get(k) for k in ('verification_url', 'user_code', 'qrcode_url', 'expires_in', 'interval')}, ensure_ascii=False))
    elif cmd == 'auth-poll':
        d = json.loads((SEC / 'baidu_netdisk_device.json').read_text())
        for _ in range(int(a[1]) if len(a) > 1 else 60):
            try: j = http('https://openapi.baidu.com/oauth/2.0/token', {'grant_type': 'device_token', 'code': d['device_code'], 'client_id': CFG['app_key'], 'client_secret': CFG['secret_key']})
            except urllib.error.HTTPError as e: j = json.loads(e.read().decode())
            if 'access_token' in j: save_tok(j); print('authorized; expires_in', j.get('expires_in'), 'scope', j.get('scope')); return
            if j.get('error') not in ('authorization_pending', 'slow_down'): sys.exit(json.dumps(j))
            time.sleep(max(5, d.get('interval', 5)))
        print('still pending')
    elif cmd == 'whoami':
        u = api('/rest/2.0/xpan/nas', {'method': 'uinfo'}); print(json.dumps({k: u.get(k) for k in ('baidu_name', 'netdisk_name', 'vip_type', 'uk')}, ensure_ascii=False))
    elif cmd == 'ls':
        j = api('/rest/2.0/xpan/file', {'method': 'list', 'dir': a[1], 'limit': 1000, 'order': 'name'})
        for x in j.get('list', []): print(('D ' if x['isdir'] else 'F ') + f"{x.get('size', 0)/1e6:9.1f}MB  {x['server_filename']}  fs_id={x['fs_id']}")
    elif cmd == 'search':
        p = {'method': 'search', 'key': a[1], 'recursion': 1, 'num': 200}
        if len(a) > 2: p['dir'] = a[2]
        j = api('/rest/2.0/xpan/file', p)
        for x in j.get('list', []): print(f"{x.get('size', 0)/1e6:9.1f}MB  {x['path']}  fs_id={x['fs_id']}")
    elif cmd in ('meta', 'get'):
        f = file_by_path(a[1])
        if not f: sys.exit('not found: ' + a[1])
        if cmd == 'meta':
            print(json.dumps({'fs_id': f['fs_id'], 'size': f.get('size'), 'dlink': bool(dlink(f))}, ensure_ascii=False)); return
        lim = int(a[a.index('--bytes') + 1]) if '--bytes' in a else None
        conns = int(a[a.index('--conns') + 1]) if '--conns' in a else 8
        mbps = float(a[a.index('--limit-mbps') + 1]) if '--limit-mbps' in a else 0
        print(json.dumps(download(f, a[2], lim, conns, limiter=Limiter(lambda: mbps * 125000) if mbps > 0 else None), ensure_ascii=False))
    elif cmd == 'index':
        name = a[a.index('--name') + 1] if '--name' in a else None
        pos = [t for i, t in enumerate(a[1:], 1) if not t.startswith('--') and a[i - 1] != '--name']
        print(json.dumps(build_index(pos[0] if pos else DEFAULT_ROOT, name), ensure_ascii=False))
    elif cmd == 'dupes':
        name = a[a.index('--name') + 1] if '--name' in a else None
        mn = float(a[a.index('--min-mb') + 1]) if '--min-mb' in a else 100
        rows, meta = load_index(name)
        if not rows: sys.exit('没有索引，先运行 index')
        files = [x for x in rows if not x['isdir'] and x['size'] >= mn * 1e6]
        groups = {}
        for x in files:
            k = ('md5', x['md5'], x['size']) if x.get('md5') else ('name', x['path'].rsplit('/', 1)[1], x['size'])
            groups.setdefault(k, []).append(x)
        byname = {}
        for x in files: byname.setdefault((x['path'].rsplit('/', 1)[1], x['size']), []).append(x)
        res = []
        for k, v in groups.items():
            if len(v) > 1: res.append({'basis': '内容相同(md5+大小)' if k[0] == 'md5' else '同名同大小', 'size': v[0]['size'], 'copies': len(v), 'waste': v[0]['size'] * (len(v) - 1), 'paths': sorted(x['path'] for x in v)})
        seen = {tuple(r['paths']) for r in res}
        for k, v in byname.items():
            if len(v) > 1 and tuple(sorted(x['path'] for x in v)) not in seen and len({x.get('md5') for x in v}) > 1:
                res.append({'basis': '同名同大小但 md5 不同（可能是同一文件，需核对）', 'size': v[0]['size'], 'copies': len(v), 'waste': 0, 'paths': sorted(x['path'] for x in v)})
        res.sort(key=lambda r: -r['waste'])
        out = a[a.index('--json') + 1] if '--json' in a else None
        if out: Path(out).write_text(json.dumps({'index': meta, 'min_mb': mn, 'groups': res}, ensure_ascii=False, indent=1), encoding='utf-8')
        print(f"# 索引 {meta['root']}（{meta['built_at']}），≥{mn:g}MB 的重复 {sum(1 for r in res if r['waste'])} 组，可省 {sum(r['waste'] for r in res)/1e9:.1f} GB")
        for r in res[:50]: print(f"{r['waste']/1e9:7.2f}GB  ×{r['copies']}  {r['basis']}  " + ' | '.join(r['paths']))
    elif cmd == 'find':
        ext = a[a.index('--ext') + 1] if '--ext' in a else None
        terms = [t for i, t in enumerate(a[1:], 1) if not t.startswith('--') and a[i - 1] != '--ext']
        hits, src = find(terms, ext, '--live' in a)
        _, meta = load_index()
        if meta and time.time() - meta['built_ts'] > 7 * 86400: print(f"# 提示：索引建于 {meta['built_at']}，已超过 7 天，可运行 index 刷新")
        print(f'# {len(hits)} 个结果（来源：{src}）')
        for x in hits[:200]: print(f"{x['size']/1e6:9.1f}MB  {x['path']}")
    elif cmd == 'pull':
        dst = Path(a[1]); dst.mkdir(parents=True, exist_ok=True); bad = []
        for q in a[2:]:
            if q.startswith('/'): f = file_by_path(q); hits = [f] if f else []
            else: hits, _ = find(q.split())
            if len(hits) != 1:
                bad.append(f'{q}: {len(hits)} 个匹配' + ('' if not hits else ' → ' + ' | '.join(h['path'].rsplit('/', 1)[1] for h in hits[:5]))); continue
            print(json.dumps(download(hits[0], dst), ensure_ascii=False), flush=True)
        if bad: print('未下载：\n  ' + '\n  '.join(bad)); sys.exit(2)
    elif cmd == 'clip':
        import subprocess
        f = file_by_path(a[1])
        if not f: sys.exit('not found: ' + a[1])
        url = dlink(f); t0 = time.time()
        r = subprocess.run([FFMPEG, '-hide_banner', '-loglevel', 'error', '-y', '-user_agent', 'pan.baidu.com', '-ss', a[2], '-to', a[3], '-i', url, '-c', 'copy', '-avoid_negative_ts', 'make_zero', a[4]])
        if r.returncode: sys.exit('ffmpeg failed')
        print(json.dumps({'saved': a[4], 'bytes': Path(a[4]).stat().st_size, 'secs': round(time.time() - t0, 1)}, ensure_ascii=False))
    else:
        print(__doc__)

if __name__ == '__main__':
    main()
