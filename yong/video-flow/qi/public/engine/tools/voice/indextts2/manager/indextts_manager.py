"""Small authenticated LAN supervisor. Never imports torch or accepts shell commands."""
from __future__ import annotations

import argparse
import csv
import hashlib
import hmac
import ipaddress
import json
import os
import re
import secrets
import socket
import subprocess
import threading
import time
import urllib.request
import uuid
from dataclasses import dataclass
from datetime import datetime
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import psutil
from resource_status import ResourceSampler


class SafetyError(RuntimeError):
    pass


class ConflictError(RuntimeError):
    pass


def now():
    return datetime.now().astimezone().isoformat()


def read_json(path):
    return json.loads(Path(path).read_text(encoding='utf-8-sig'))


def write_json(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_name(path.name + '.' + uuid.uuid4().hex + '.tmp')
    temp.write_text(json.dumps(value, ensure_ascii=False, indent=2), encoding='utf-8')
    os.replace(temp, path)


def same_path(a, b):
    return os.path.normcase(str(Path(a).resolve())) == os.path.normcase(str(Path(b).resolve()))


@dataclass(frozen=True)
class Config:
    root: Path
    host: str
    tts_port: int
    manager_port: int
    allowed_networks: tuple[str, ...]
    token: str

    @property
    def model(self):
        return self.root / 'models/user_voice_v1/gpt.pth'

    @property
    def reference(self):
        return self.root / 'data/recordings_v1/reference.wav'

    @property
    def tts_args(self):
        return ['..\\run_webui.py', '--host', self.host, '--port', str(self.tts_port),
                '--is_fp16', '--gpt_checkpoint', str(self.model)]

    @property
    def tts_url(self):
        return f'http://{self.host}:{self.tts_port}'

    @property
    def work(self):
        return self.root / 'manager'


def snapshot(process):
    return {'pid': process.pid, 'create_time': process.create_time(), 'executable': process.exe(),
            'cmdline': process.cmdline(), 'cwd': process.cwd()}


def verify_identity(cfg, record, actual):
    """A PID or executable name alone is never authority to terminate a process."""
    if record['pid'] != actual['pid'] or abs(record['create_time'] - actual['create_time']) > .01:
        raise SafetyError('PID was reused or its creation time changed; no process was stopped.')
    exe = Path(actual['executable']).resolve()
    if not exe.is_relative_to((cfg.root / 'runtime/python').resolve()):
        raise SafetyError('Executable is outside this installation; no process was stopped.')
    if not same_path(exe, record['executable']):
        raise SafetyError('Recorded executable does not match the process.')
    args = actual['cmdline']
    if len(args) != len(cfg.tts_args) + 1 or args[1:-1] != cfg.tts_args[:-1] or not same_path(args[-1], cfg.model):
        raise SafetyError('Process arguments, model or binding do not match this service.')
    if not same_path(actual['cwd'], cfg.root / 'trainer'):
        raise SafetyError('Working directory does not match this service.')


def classify_logs(stdout, stderr):
    if 'CUDA error: an illegal instruction was encountered' in stderr:
        return {'phase': 'faulted', 'error_code': 'cuda_illegal_instruction',
                'error': 'CUDA 非法指令：网页可能在线，但当前进程无法继续推理，需要重启本服务。'}
    if 'CUDA error: an illegal memory access' in stderr:
        return {'phase': 'faulted', 'error_code': 'cuda_illegal_memory_access',
                'error': 'CUDA 非法内存访问，当前推理进程需要恢复。'}
    if 'CUDA out of memory' in stderr or 'OutOfMemoryError' in stderr:
        return {'phase': 'unknown', 'error_code': 'cuda_out_of_memory',
                'error': '本进程日志曾出现显存不足；请检查资源和最近请求。'}
    started = stdout.rfind('>> start inference')
    saved = stdout.rfind('>> wav file saved to:')
    phase = 'generating' if started > saved else ('idle' if saved >= 0 else 'idle')
    if 'Traceback (most recent call last)' in stderr or re.search(r'\w*Error:', stderr):
        return {'phase': 'unknown', 'error_code': 'generation_error',
                'error': '日志存在生成异常；原始日志留在本机，未通过接口公开。'}
    return {'phase': phase, 'error_code': None, 'error': None}


HIDDEN = subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0


def run(command, timeout=10):
    return subprocess.run(command, stdin=subprocess.DEVNULL, capture_output=True,
                          text=True, encoding='utf-8', errors='replace', timeout=timeout,
                          creationflags=HIDDEN)


def listeners(port):
    result = run(['netstat', '-ano', '-p', 'tcp'], 5)
    if result.returncode:
        raise SafetyError('Cannot inspect listening ports safely.')
    pattern = rf'^\s*TCP\s+(\S+:{port})\s+\S+\s+LISTENING\s+(\d+)'
    return [(m.group(1), int(m.group(2))) for m in re.finditer(pattern, result.stdout, re.M)]


def file_tail(path, limit=131072):
    with Path(path).open('rb') as handle:
        handle.seek(0, 2)
        handle.seek(max(0, handle.tell() - limit))
        return handle.read().decode('utf-8', errors='replace')


class Controller:
    def __init__(self, cfg):
        self.cfg = cfg
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        self.cache_lock = threading.Lock()
        self.cached = None
        self.cached_at = 0
        self.resource_sampler = ResourceSampler(cfg.root)
        self.resource_sampler.start()

    def owned(self):
        try:
            record = read_json(self.cfg.root / 'webui_process.json')
        except FileNotFoundError:
            return None
        try:
            process = psutil.Process(record['pid'])
            actual = snapshot(process)
        except psutil.NoSuchProcess:
            return None
        except psutil.AccessDenied:
            raise SafetyError('Process identity is not readable; no action is permitted.')
        verify_identity(self.cfg, record, actual)
        return process

    def fetch(self, path):
        with self.opener.open(self.cfg.tts_url + path, timeout=2) as response:
            return json.load(response)

    def service_logs(self, pid):
        matches = []
        for path in (self.cfg.root / 'reports').glob('*.status.json'):
            try:
                info = read_json(path)
                if info.get('service_pid') == pid and info.get('stdout') and info.get('stderr'):
                    matches.append((path.stat().st_mtime, info))
            except (OSError, ValueError):
                continue
        if not matches:
            return '', '', False
        info = max(matches, key=lambda x: x[0])[1]
        for key in ('stdout', 'stderr'):
            if not Path(info[key]).resolve().is_relative_to((self.cfg.root / 'reports').resolve()):
                raise SafetyError('Untrusted log mapping.')
        return file_tail(info['stdout']), file_tail(info['stderr']), True

    def resources(self, service_pid=None):
        return self.resource_sampler.snapshot(service_pid)

    def status(self):
        with self.cache_lock:
            if self.cached and time.monotonic() - self.cached_at < 2:
                return self.cached
            service = {'state': 'stopped', 'pid': None, 'http_available': False,
                       'inference_health': 'not_tested', 'waiting_jobs': None,
                       'phase': 'stopped', 'error_code': None, 'error': None}
            try:
                process = self.owned()
                port_users = listeners(self.cfg.tts_port)
                if process:
                    if any(pid != process.pid or addr != f'{self.cfg.host}:{self.cfg.tts_port}'
                           for addr, pid in port_users):
                        raise SafetyError('Port is owned by a different process or binding.')
                    service.update({'state': 'running', 'pid': process.pid, 'phase': 'unknown'})
                    try:
                        config = self.fetch('/config')
                        service['http_available'] = config.get('title') == 'IndexTTS Demo'
                        service['waiting_jobs'] = self.fetch('/gradio_api/queue/status').get('queue_size')
                    except (OSError, ValueError):
                        pass
                    out, err, found = self.service_logs(process.pid)
                    if found:
                        service.update(classify_logs(out, err))
                        service['inference_health'] = 'faulted' if service['phase'] == 'faulted' else 'not_tested'
                        completed = re.findall(r'>> Total inference time: ([\d.]+) seconds\s*>> Generated audio length: ([\d.]+) seconds', out)
                        if completed:
                            service['last_completed'] = {'compute_seconds': float(completed[-1][0]),
                                                         'audio_seconds': float(completed[-1][1])}
                    if service['phase'] == 'idle' and not service['http_available']:
                        service['phase'] = 'loading_or_unresponsive'
                elif port_users:
                    raise SafetyError('Port is occupied by an unowned process; actions are blocked.')
            except (SafetyError, OSError, ValueError, KeyError, psutil.Error) as exc:
                service.update({'state': 'safety_blocked', 'phase': 'unknown', 'error': str(exc)[:250]})
            self.cached = {'checked_at': now(), 'manager': {'state': 'running', 'pid': os.getpid()},
                           'service': service, 'resources': self.resources(service['pid'] if service['state'] == 'running' else None),
                           'voice': {'model': 'user_voice_v1'}, 'tts_url': self.cfg.tts_url,
                           'note': 'Queue size excludes active generation. HTTP success is not a synthesis health test.'}
            self.cached_at = time.monotonic()
            return self.cached

    def invalidate(self):
        with self.cache_lock:
            self.cached = None

    def start(self):
        current = self.owned()
        occupied = listeners(self.cfg.tts_port)
        if current:
            if any(pid != current.pid for _, pid in occupied):
                raise SafetyError('Port conflict; no duplicate service started.')
            return {'already_running': True, 'service_pid': current.pid,
                    'note': 'Use status to check inference faults; start does not restart a live process.'}
        if occupied:
            raise SafetyError('Port is occupied; no process started.')
        # Also catch a model that is still loading and has not bound its port yet.
        for item in psutil.process_iter(['pid', 'name']):
            if 'python' not in (item.info['name'] or '').lower():
                continue
            try:
                args = item.cmdline()
                if any(Path(arg).name.lower() == 'run_webui.py' for arg in args[1:]) and same_path(item.cwd(), self.cfg.root / 'trainer'):
                    raise SafetyError('An IndexTTS launcher is already running; no duplicate service started.')
            except (psutil.NoSuchProcess, psutil.AccessDenied):
                continue
        if not self.cfg.model.is_file() or not self.cfg.reference.is_file():
            raise SafetyError('Original model or reference audio is missing.')
        ref_hash = hashlib.sha256(self.cfg.reference.read_bytes()).hexdigest()
        expected = read_json(self.cfg.work / 'manager-config.json')['reference_sha256']
        if ref_hash != expected:
            raise SafetyError('Reference audio changed; launch blocked to preserve the selected voice.')
        stamp = datetime.now().strftime('%Y%m%d-%H%M%S') + '-' + uuid.uuid4().hex[:6]
        base = self.cfg.root / 'reports' / ('manager-tts-' + stamp)
        receipt_path = base.with_suffix('.status.json')
        out_path, err_path = base.with_suffix('.stdout.log'), base.with_suffix('.stderr.log')
        receipt = {'service': 'IndexTTS2', 'status': 'starting', 'started_at': now(),
                   'url': self.cfg.tts_url, 'model': str(self.cfg.model), 'reference_sha256': ref_hash,
                   'stdout': str(out_path), 'stderr': str(err_path), 'generation_submitted': False}
        command = ['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                   str(self.cfg.work / 'Launch-TTS.ps1'), '-ListenAddress', self.cfg.host,
                   '-Port', str(self.cfg.tts_port)]
        with out_path.open('wb') as out, err_path.open('wb') as err:
            launcher = subprocess.Popen(command, cwd=str(self.cfg.root / 'trainer'),
                                        stdin=subprocess.DEVNULL, stdout=out, stderr=err,
                                        creationflags=HIDDEN)
        receipt['launcher_pid'] = launcher.pid
        write_json(receipt_path, receipt)
        try:
            deadline = time.monotonic() + 240
            while time.monotonic() < deadline:
                if launcher.poll() is not None:
                    raise SafetyError('Startup process exited. Inspect local startup logs; no retry attempted.')
                try:
                    process = self.owned()
                    if process:
                        receipt['service_pid'] = process.pid
                        write_json(receipt_path, receipt)
                        config = self.fetch('/config')
                        if listeners(self.cfg.tts_port) != [(f'{self.cfg.host}:{self.cfg.tts_port}', process.pid)]:
                            raise SafetyError('New listener identity mismatch.')
                        reference = next(c['props']['value']['path'] for c in config['components']
                                         if c.get('props', {}).get('key') == 'prompt_audio')
                        if hashlib.sha256(Path(reference).read_bytes()).hexdigest() != expected:
                            raise SafetyError('Loaded reference hash does not match the configured voice.')
                        if not any(d.get('api_name') == 'gen_single' for d in config.get('dependencies', [])):
                            raise SafetyError('Generation API not found.')
                        receipt.update({'status': 'running-http-api-verified', 'verified_at': now(),
                                        'http_config_status': 200, 'loaded_reference_sha256': expected})
                        write_json(receipt_path, receipt)
                        return {'service_pid': process.pid, 'http_available': True,
                                'reference_sha256': expected, 'inference_test_submitted': False}
                except (OSError, ValueError, psutil.NoSuchProcess):
                    pass
                time.sleep(2)
            raise SafetyError('Startup check timed out. No repeated restart was attempted; inspect status before acting again.')
        except Exception:
            receipt['status'] = 'startup-not-verified'
            write_json(receipt_path, receipt)
            raise

    def stop(self):
        process = self.owned()
        occupied = listeners(self.cfg.tts_port)
        if not process:
            if occupied:
                raise SafetyError('Port belongs to another process; nothing stopped.')
            return {'already_stopped': True, 'port_listening': False}
        if any(pid != process.pid or addr != f'{self.cfg.host}:{self.cfg.tts_port}' for addr, pid in occupied):
            raise SafetyError('Unexpected listener; no process stopped.')
        parent = process.parent()
        owned_parent = None
        if parent:
            try:
                cmd = parent.cmdline()
                if same_path(cmd[0], self.cfg.root / 'trainer/.venv/Scripts/python.exe') and cmd[1:] == self.cfg.tts_args:
                    owned_parent = parent
            except (psutil.Error, IndexError):
                pass
        # Revalidate immediately before calling the existing guarded stop script.
        if self.owned().pid != process.pid:
            raise SafetyError('Service changed during stop; no action taken.')
        result = run(['powershell.exe', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
                      str(self.cfg.root / 'Stop-IndexTTS2.ps1')], 30)
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            exited = not process.is_running()
            parent_exited = owned_parent is None or not owned_parent.is_running()
            occupied = listeners(self.cfg.tts_port)
            if exited and parent_exited and not occupied:
                break
            time.sleep(.5)
        verified = result.returncode == 0 and exited and parent_exited and not occupied
        proof = {'stop_script_exit_code': result.returncode, 'service_pid': process.pid,
                 'service_process_exited': exited, 'launcher_process_exited': parent_exited,
                 'port_listening': bool(occupied), 'verified_at': now()}
        for path in (self.cfg.root / 'reports').glob('*.status.json'):
            try:
                item = read_json(path)
                if item.get('service_pid') == process.pid:
                    item.update(proof)
                    item['status'] = 'stopped-verified' if verified else 'stop-verification-incomplete'
                    write_json(path, item)
            except (OSError, ValueError):
                continue
        if not verified:
            raise SafetyError('Service or port did not exit cleanly. No second process was started.')
        return proof

    def perform(self, action):
        try:
            if action == 'restart':
                stopped = self.stop()
                started = self.start()
                return {'stop': stopped, 'start': started}
            return self.start() if action == 'start' else self.stop()
        finally:
            self.invalidate()


class Operations:
    def __init__(self, path):
        self.path, self.lock, self.jobs = Path(path), threading.RLock(), {}
        if self.path.exists():
            for job in read_json(self.path).get('operations', []):
                if job['state'] in ('running', 'queued'):
                    job.update({'state': 'interrupted', 'error': 'Manager restarted; inspect service status before another action.'})
                self.jobs[job['id']] = job

    def save(self):
        write_json(self.path, {'operations': list(self.jobs.values())[-64:]})

    def get(self, identifier):
        with self.lock:
            if identifier not in self.jobs:
                raise KeyError(identifier)
            return dict(self.jobs[identifier])

    def latest(self):
        with self.lock:
            return dict(next(reversed(self.jobs.values()))) if self.jobs else None

    def submit(self, action, request_id, work):
        with self.lock:
            for job in self.jobs.values():
                if job['request_id'] == request_id:
                    if job['action'] != action:
                        raise ConflictError('request_id was already used for a different action.')
                    return dict(job)
            if any(j['state'] in ('queued', 'running') for j in self.jobs.values()):
                raise ConflictError('Another service operation is still running; query its operation ID.')
            job = {'id': uuid.uuid4().hex, 'request_id': request_id, 'action': action,
                   'state': 'running', 'started_at': now()}
            self.jobs[job['id']] = job
            while len(self.jobs) > 64:
                self.jobs.pop(next(iter(self.jobs)))
            self.save()
            def worker():
                try:
                    value = work()
                    update = {'state': 'succeeded', 'result': value}
                except Exception as exc:
                    update = {'state': 'failed', 'error': str(exc)[:350], 'error_type': type(exc).__name__}
                with self.lock:
                    job.update(update, finished_at=now())
                    self.save()
            threading.Thread(target=worker, name='tts-' + action, daemon=True).start()
            return dict(job)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 16
    allow_reuse_address = False

    def server_bind(self):
        if hasattr(socket, 'SO_EXCLUSIVEADDRUSE'):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def make_server(cfg, controller, operations):
    networks = [ipaddress.ip_network(n) for n in cfg.allowed_networks]
    class Handler(BaseHTTPRequestHandler):
        server_version = 'IndexTTS-Manager'
        sys_version = ''

        def setup(self):
            super().setup()
            self.connection.settimeout(10)

        def log_message(self, *_):
            pass  # Never log tokens, URL query strings or request bodies.

        def reply(self, code, payload, content_type='application/json; charset=utf-8'):
            body = payload if isinstance(payload, bytes) else json.dumps(payload, ensure_ascii=False).encode('utf-8')
            self.send_response(code)
            self.send_header('Content-Type', content_type)
            self.send_header('Content-Length', str(len(body)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('X-Content-Type-Options', 'nosniff')
            self.send_header('X-Frame-Options', 'DENY')
            self.send_header('Referrer-Policy', 'no-referrer')
            self.send_header('Content-Security-Policy', "default-src 'self'; script-src 'self'; style-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'")
            self.end_headers()
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def authorize(self, require_token=True):
            if not any(ipaddress.ip_address(self.client_address[0]) in n for n in networks):
                self.reply(403, {'error': 'Client address is outside the configured LAN.'})
                return False
            host = f'{cfg.host}:{self.server.server_address[1]}'
            if self.headers.get('Host') != host:
                self.reply(403, {'error': 'Host header does not match the configured management address.'})
                return False
            origin = self.headers.get('Origin')
            if origin and origin != 'http://' + host:
                self.reply(403, {'error': 'Cross-origin requests are not allowed.'})
                return False
            auth = self.headers.get('Authorization', '')
            if require_token and not hmac.compare_digest(auth.encode(), ('Bearer ' + cfg.token).encode()):
                self.reply(401, {'error': 'A valid Bearer access key is required.'})
                return False
            return True

        def do_GET(self):
            assets = {'/': ('index.html', 'text/html; charset=utf-8'),
                      '/app.js': ('app.js', 'text/javascript; charset=utf-8'),
                      '/style.css': ('style.css', 'text/css; charset=utf-8')}
            if self.path in assets:
                if not self.authorize(False):
                    return
                name, mime = assets[self.path]
                self.reply(200, (Path(__file__).parent / name).read_bytes(), mime)
                return
            if not self.authorize():
                return
            if self.path == '/status':
                value = dict(controller.status())
                value['operation'] = operations.latest()
                self.reply(200, value)
            elif self.path.startswith('/operations/'):
                try:
                    self.reply(200, operations.get(self.path.rsplit('/', 1)[-1]))
                except KeyError:
                    self.reply(404, {'error': 'Unknown operation ID.'})
            elif self.path in ('/start', '/stop', '/restart'):
                self.reply(405, {'error': 'Use POST for service operations.'})
            else:
                self.reply(404, {'error': 'Not found.'})

        def do_POST(self):
            if not self.authorize():
                return
            if self.path not in ('/start', '/stop', '/restart'):
                self.reply(404, {'error': 'Not found.'})
                return
            try:
                length = int(self.headers.get('Content-Length', '0'))
                if length < 0 or length > 2048 or self.headers.get('Transfer-Encoding'):
                    raise ValueError('Invalid body size')
                if self.headers.get('Content-Type', '').split(';')[0] != 'application/json':
                    raise ValueError('Expected application/json')
                data = json.loads(self.rfile.read(length))
                if not isinstance(data, dict) or set(data) - {'request_id'}:
                    raise ValueError('Only request_id is accepted; commands, paths and model overrides are not allowed.')
                request_id = data.get('request_id', uuid.uuid4().hex)
                if not isinstance(request_id, str) or not re.fullmatch(r'[A-Za-z0-9_.:-]{1,128}', request_id):
                    raise ValueError('Invalid request_id')
                action = self.path[1:]
                job = operations.submit(action, request_id, lambda: controller.perform(action))
                self.reply(202, job)
            except ConflictError as exc:
                self.reply(409, {'error': str(exc), 'operation': operations.latest()})
            except (ValueError, TimeoutError) as exc:
                self.reply(400, {'error': str(exc)})

    return Server((cfg.host, cfg.manager_port), Handler)


def load_config(path):
    data = read_json(path)
    token = Path(data['token_file']).read_text(encoding='utf-8').strip()
    if len(token) < 32:
        raise ValueError('Access key must contain at least 32 characters.')
    return Config(Path(data['root']).resolve(), data['host'], data['tts_port'],
                  data['manager_port'], tuple(data['allowed_networks']), token)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--config', type=Path, default=Path(__file__).parent / 'manager-config.json')
    args = parser.parse_args()
    cfg = load_config(args.config)
    ops = Operations(cfg.work / 'operations.json')
    server = make_server(cfg, Controller(cfg), ops)
    process = psutil.Process()
    write_json(cfg.work / 'manager-process.json', {'pid': process.pid, 'create_time': process.create_time(),
               'executable': process.exe(), 'script': str(Path(__file__).resolve()),
               'host': cfg.host, 'port': cfg.manager_port, 'started_at': now()})
    print(f'IndexTTS manager ready at http://{cfg.host}:{cfg.manager_port}; no voice model loaded.', flush=True)
    try:
        server.serve_forever(poll_interval=.5)
    finally:
        server.server_close()


if __name__ == '__main__':
    main()
