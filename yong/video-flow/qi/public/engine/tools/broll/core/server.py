"""HTTP(S) 接口：桌面端、局域网网页、AI（MCP 转发）用同一套。

python -m core.server [--port 43210] [--no-tls]
接口一览见 GET /api（返回自描述）。"""
import argparse
import json
import mimetypes
import os
import ssl
import sys
import threading
import time
import urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from .config import Config
from .events import Events
from .gpu import TextModel
from .library import Library
from .resources import Resources
from .jobs import Jobs
from . import export, thumbs

WEB = Path(__file__).resolve().parents[1] / 'web' / 'dist'
API_DOC = {
    'GET /api/meta': '库与服务概况',
    'GET /api/search': 'q=中文描述 | like=md5:idx；type, series, nosub=1, nologo=1, good=1, mindur, maxdur, all=1, bad=1, limit, offset, holder',
    'GET /api/spot?series=&n=': '按系列随机抽镜头（人工抽查）',
    'GET /api/gpu': '检索显存状态（是否加载、持有者、几秒后兜底释放）',
    'POST /api/gpu/hold': '{name, id?} 持有显存（AI 进入选镜等重度使用阶段时调用），返回 id',
    'POST /api/gpu/release': '{id} 放掉自己的持有',
    'POST /api/gpu/release_all': '立即释放（清空持有者、卸载模型）',
    'GET /api/resources': '显卡、缓存、磁盘、让路程序',
    'GET /api/settings': '用户设置', 'POST /api/settings': '改设置（局部）',
    'POST /api/note': '{md5, idx, verdict: good|bad|"", tags?, note?, who?} 标注镜头',
    'POST /api/use': '{md5, idx, project?, pad?} 取片段到工程 source/broll',
    'POST /api/shutdown': '（仅本机）体面退出：运行中的任务改为暂停、还显存',
    'POST /api/project': '{project} 当前工程目录', 'POST /api/reload': '重新载入库',
    'GET /preview?md5=&idx=': '540p 预览片段', 'GET /thumb/<md5>/<file>': '缩略图',
    'GET /api/jobs': '建库任务、泳道（每道工序最近 30 分钟的区间和忙碌比例）、入库检查',
    'GET /api/sources': '网盘各分类（视频数、大小、已入库）和建过的本地文件夹',
    'POST /api/jobs/create': '{kind: netdisk, cats: [..]} 或 {kind: folder, folder, category?}',
    'POST /api/jobs/<id>/pause|resume|stop|delete': '暂停 = 这集做完后暂停（之后退出工作进程、还显存）',
    'POST /api/jobs/checks/<item>/retry|dismiss': '入库检查项：重试或忽略（写理由）',
    'GET /api/events': '服务端推送（SSE）：gpu / resources / yield / job / stage / error',
}


class App:
    def __init__(self, cfg, read_only=False):
        self.cfg = cfg
        self.read_only = bool(read_only)
        self.events = Events()
        self.lib = Library(cfg.lib, read_only=self.read_only)
        self.gpu = TextModel(cfg, self.events)
        self.res = Resources(cfg, self.events)
        self.project = ''
        self.started = time.time()
        self.jobs = None if self.read_only else Jobs(cfg, self.lib, self.res, self.events)

    def meta(self):
        return {'service': 'broll-core', 'version': 1, 'read_only': self.read_only, 'started': self.started, 'project': self.project,
                'library': self.lib.stats(), 'config': self.cfg.public(), 'gpu': self.gpu.state()}

    def search(self, qs):
        g = lambda k, d='': qs.get(k, [d])[0]
        q, like = g('q').strip(), g('like')
        qvec = self.gpu.embed_text(q, g('holder') or None) if q and not like else None
        like_t = tuple(like.split(':')) if like else None
        r = self.lib.search(qvec=qvec, like=like_t, types=[t for t in g('type').split(',') if t], series=g('series'),
                            nosub=g('nosub') == '1', nologo=g('nologo') == '1', mindur=float(g('mindur') or 0),
                            maxdur=float(g('maxdur') or 0), show_hidden=g('all') == '1', show_bad=g('bad') == '1', only_good=g('good') == '1',
                            limit=min(500, int(g('limit') or 60)), offset=int(g('offset') or 0))
        r['query'] = q or like
        return r


def make_handler(app):
    class H(BaseHTTPRequestHandler):
        protocol_version = 'HTTP/1.1'

        def log_message(self, *a):
            pass

        def send(self, code, body, ctype='application/json; charset=utf-8', extra=None):
            b = body if isinstance(body, bytes) else json.dumps(body, ensure_ascii=False).encode('utf-8')
            self.send_response(code)
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(b)))
            self.send_header('Access-Control-Allow-Origin', '*')
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(b)

        def file(self, path, ctype=None, cache=False):
            if not path.exists() or not path.is_file():
                return self.send(404, {'error': '没有这个文件'})
            ctype = ctype or mimetypes.guess_type(path.name)[0] or 'application/octet-stream'
            return self.send(200, path.read_bytes(), ctype, {'Cache-Control': 'max-age=86400'} if cache else None)

        def do_OPTIONS(self):
            self.send_response(204)
            for k, v in {'Access-Control-Allow-Origin': '*', 'Access-Control-Allow-Methods': 'GET,POST,OPTIONS',
                         'Access-Control-Allow-Headers': 'Content-Type', 'Content-Length': '0'}.items():
                self.send_header(k, v)
            self.end_headers()

        def do_GET(self):
            u = urllib.parse.urlparse(self.path); qs = urllib.parse.parse_qs(u.query); p = u.path
            try:
                if p == '/api': return self.send(200, API_DOC)
                if p == '/api/meta': return self.send(200, app.meta())
                if p == '/api/search': return self.send(200, app.search(qs))
                if p == '/api/gpu': return self.send(200, app.gpu.state())
                if p == '/api/resources': return self.send(200, app.res.snapshot)
                if p == '/api/settings': return self.send(200, app.cfg.settings)
                if p == '/api/jobs': return self.send(200, app.jobs.state() if app.jobs else {'read_only': True, 'jobs': []})
                if p == '/api/sources': return self.send(200, app.jobs.sources() if app.jobs else {'read_only': True, 'sources': []})
                if p == '/api/spot': return self.send(200, app.lib.spot(qs.get('series', [''])[0], int(qs.get('n', ['24'])[0])))
                if p == '/api/events': return self.stream(int(qs.get('since', ['0'])[0] or 0))
                if p.startswith('/thumb/'):
                    rel = urllib.parse.unquote(p[7:]).strip('/')
                    parts = [seg for seg in rel.split('/') if seg]
                    if len(parts) != 2 or not (thumbs.is_safe_segment(parts[0]) and thumbs.is_safe_segment(parts[1])):
                        return self.send(403, {'error': '路径不允许'})
                    data = thumbs.read_thumb_bytes(app.cfg.lib, parts[0], parts[1])
                    if data is None:
                        return self.send(404, {'error': '没有这个文件'})
                    ctype = mimetypes.guess_type(parts[1])[0] or 'image/jpeg'
                    return self.send(200, data, ctype, {'Cache-Control': 'max-age=86400'})
                if p == '/preview':
                    return self.file(export.preview(app.cfg, app.lib, qs['md5'][0], int(qs['idx'][0])), 'video/mp4', cache=True)
                return self.static(p)
            except KeyError as e:
                return self.send(404, {'error': str(e)})
            except Exception as e:
                return self.send(500, {'error': f'{type(e).__name__}: {e}'})

        def static(self, p):
            root = WEB if (WEB / 'index.html').exists() else None
            if root is None:
                return self.send(200, '<meta charset=utf-8><p>broll-core 已启动。界面还没构建：见 /api。</p>'.encode(), 'text/html; charset=utf-8')
            f = (root / p.lstrip('/')).resolve() if p != '/' else root / 'index.html'
            if root.resolve() not in f.parents and f != root / 'index.html':
                return self.send(403, {'error': '路径不允许'})
            if not f.exists():
                f = root / 'index.html'            # 前端路由
            return self.file(f, cache=f.name != 'index.html')

        def stream(self, since):
            q = app.events.subscribe(since)
            self.send_response(200)
            self.send_header('Content-Type', 'text/event-stream; charset=utf-8')
            self.send_header('Cache-Control', 'no-cache')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.send_header('Connection', 'keep-alive')
            self.end_headers()
            try:
                self.wfile.write(b': hello\n\n'); self.wfile.flush()
                while True:
                    try:
                        ev = q.get(timeout=15)
                        self.wfile.write(app.events.sse(ev))
                    except Exception:
                        self.wfile.write(b': ping\n\n')   # 保活
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            finally:
                app.events.unsubscribe(q)
                self.close_connection = True

        def do_POST(self):
            u = urllib.parse.urlparse(self.path); p = u.path
            try:
                n = int(self.headers.get('Content-Length') or 0)
                body = json.loads(self.rfile.read(n) or b'{}') if n else {}
                if p == '/api/gpu/hold': return self.send(200, {'id': app.gpu.hold(body.get('name', ''), body.get('id')), 'gpu': app.gpu.state()})
                if p == '/api/gpu/release': return self.send(200, {'released': app.gpu.release(body.get('id', '')), 'gpu': app.gpu.state()})
                if p == '/api/gpu/release_all': app.gpu.release_all(body.get('why') or '手动立即释放'); return self.send(200, app.gpu.state())
                if p == '/api/settings':
                    if app.read_only: return self.send(403, {'error': '只读检索模式禁止修改设置'})
                    s = app.cfg.update_settings(body); app.events.publish('settings', s); return self.send(200, s)
                if p == '/api/note':
                    if app.read_only: return self.send(403, {'error': '只读检索模式禁止标注写入共享盘主索引'})
                    return self.send(200, app.lib.note(body['md5'], body['idx'], body.get('verdict'), body.get('tags'), body.get('note'), body.get('who', '')))
                if p == '/api/project': app.project = (body.get('project') or '').strip(); return self.send(200, {'project': app.project})
                if p == '/api/use': return self.send(200, {'saved': export.use(app.cfg, app.lib, body['md5'], body['idx'], body.get('project') or app.project, float(body.get('pad', 0.5)))})
                if p == '/api/reload': return self.send(200, app.lib.load())
                if p == '/api/shutdown':
                    if self.client_address[0] != '127.0.0.1': return self.send(403, {'error': '只允许本机'})
                    def bye():
                        time.sleep(0.3)
                        if app.jobs: app.jobs.close()
                        app.gpu.close(); app.res.close(); os._exit(0)
                    threading.Thread(target=bye, daemon=True).start()
                    return self.send(200, {'bye': True, 'note': '运行中的建库任务已改为暂停，下次启动后可续跑'})
                if p.startswith('/api/jobs'):
                    if app.read_only or not app.jobs: return self.send(403, {'error': '只读检索模式禁止建库任务'})
                    return self.send(200, app.jobs.post(p, body))
                return self.send(404, {'error': '没有这个接口'})
            except (KeyError, ValueError) as e:
                return self.send(400, {'error': str(e)})
            except Exception as e:
                return self.send(500, {'error': f'{type(e).__name__}: {e}'})
    return H


def serve(cfg, use_tls=True, read_only=False):
    app = App(cfg, read_only=read_only)
    httpd = ThreadingHTTPServer((cfg.host, cfg.port), make_handler(app))
    httpd.daemon_threads = True
    scheme = 'http'
    if use_tls and cfg.tls:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cfg.tls['cert'], cfg.tls['key'])
        httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True, do_handshake_on_connect=False)   # 握手放到处理线程里，慢客户端不堵住 accept
        scheme = 'https'
    mode = ' [READ-ONLY]' if read_only else ''
    print(f'broll-core{mode} {scheme}://{cfg.host}:{cfg.port}/  库 {app.lib.stats()["videos"]} 部 {app.lib.stats()["shots"]} 镜', flush=True)
    return app, httpd


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--host'); ap.add_argument('--port', type=int); ap.add_argument('--lib')
    ap.add_argument('--no-tls', action='store_true')
    ap.add_argument('--read-only', action='store_true', help='严格只读检索模式（SQLite mode=ro&immutable=1，禁止写库与建库）')
    ap.add_argument('--local-port', type=int, default=0, help='另开一个只给本机桌面端用的 http 端口（127.0.0.1，免证书）')
    a = ap.parse_args(argv)
    over = {}
    if a.host: over['host'] = a.host
    if a.port: over['port'] = a.port
    if a.lib: over['library_dir'] = a.lib
    app, httpd = serve(Config(over), use_tls=not a.no_tls, read_only=a.read_only)
    if a.local_port:
        local = ThreadingHTTPServer(('127.0.0.1', a.local_port), make_handler(app)); local.daemon_threads = True
        threading.Thread(target=local.serve_forever, daemon=True, name='local-http').start()
        print(f'本机桌面端 http://127.0.0.1:{a.local_port}/', flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        if app.jobs: app.jobs.close()
        app.gpu.close(); app.res.close()


if __name__ == '__main__':
    sys.exit(main())
