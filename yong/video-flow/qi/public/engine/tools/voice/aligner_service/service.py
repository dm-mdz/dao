"""Local WhisperX service. Prepare downloads explicitly; serve/infer use prepared files only."""
import argparse
import gc
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib.metadata
import importlib.util
import json
import math
import os
from pathlib import Path
import re
import sys
import threading
import uuid
import wave
import zipfile

VOICE = Path(__file__).resolve().parents[1]
if str(VOICE) not in sys.path: sys.path.insert(0, str(VOICE))
from align import wav_identity
from projection import digest, read_json, require, write_new


def configuration(path):
    config = read_json(path)
    require(config.get('schema') == 'local-aligner-config/1', 'service: unsupported configuration')
    root = Path(config['runtime_dir']).resolve()
    repository = VOICE.parents[4]
    require(root.is_absolute() and not root.is_relative_to(repository), 'service: runtime must be outside repository')
    if os.name == 'nt': require(root.drive.upper() != 'C:', 'service: use an external non-C runtime for model caches')
    require(config.get('device', 'cpu') in ('cpu', 'cuda'), 'service: unsupported device')
    require(config.get('compute', 'int8') in ('int8', 'float32', 'float16'), 'service: unsupported precision')
    require(isinstance(config.get('language'), str) and config['language'], 'service: explicit language required')
    require(config.get('host', '127.0.0.1') in ('127.0.0.1', 'localhost', '::1') or config.get('token_env'), 'service: LAN binding requires a token environment variable')
    config['runtime_dir'] = str(root)
    return config


def environment(config, offline):
    root = Path(config['runtime_dir']); root.mkdir(parents=True, exist_ok=True)
    for name, relative in {'HF_HOME': 'hf', 'HF_HUB_CACHE': 'hf/hub', 'TORCH_HOME': 'torch', 'NLTK_DATA': 'nltk',
                           'MPLCONFIGDIR': 'matplotlib', 'XDG_CACHE_HOME': 'cache'}.items():
        value = root / relative; value.mkdir(parents=True, exist_ok=True); os.environ[name] = str(value)
    os.environ['HF_HUB_OFFLINE'] = os.environ['TRANSFORMERS_OFFLINE'] = '1' if offline else '0'
    if config.get('hf_endpoint'): os.environ['HF_ENDPOINT'] = config['hf_endpoint']


def prepare(config):
    environment(config, False)
    from huggingface_hub import snapshot_download
    import nltk
    root = Path(config['runtime_dir'])
    manifest = {'schema': 'local-aligner-prepared/1', 'whisperx_version': importlib.metadata.version('whisperx'),
                'model': config['model'], 'alignment_model': config['alignment_model'], 'language': config['language']}
    for name in ('model', 'alignment_model'):
        manifest[name + '_path'] = snapshot_download(config[name], revision=config.get(name + '_revision', 'main'),
                                                    cache_dir=str(root / 'hf/hub'),
                                                    allow_patterns=['*.json', '*.bin', '*.safetensors', '*.txt', '*.model'])
        manifest[name + '_revision'] = Path(manifest[name + '_path']).name
    if config.get('nltk_archive'):
        archive = Path(config['nltk_archive'])
        require(hashlib.sha256(archive.read_bytes()).hexdigest() == config.get('nltk_archive_sha256'), 'prepare: sentence data archive hash mismatch')
        target = root / 'nltk/tokenizers'
        with zipfile.ZipFile(archive) as source:
            require(all(not Path(name).is_absolute() and '..' not in Path(name).parts and name.startswith('punkt_tab/') for name in source.namelist()), 'prepare: unsafe sentence data archive path')
            source.extractall(target)
        manifest['nltk_archive_sha256'] = config['nltk_archive_sha256']
    else:
        require(nltk.download('punkt_tab', download_dir=str(root / 'nltk'), quiet=False), 'prepare: sentence data download failed')
    # Write a new manifest only after every dependency is prepared. A failed prepare is never ready.
    write_new(root / 'prepared.json', manifest)
    return manifest


class Engine:
    def __init__(self, config):
        self.config = config; self.asr = self.aligner = self.metadata = None
        self.lock = threading.Lock()
        environment(config, True)

    def identity(self):
        path = Path(self.config['runtime_dir']) / 'prepared.json'
        return {'schema': 'local-aligner-status/1', 'installed': importlib.util.find_spec('whisperx') is not None,
                'prepared': path.is_file(), 'running': self.asr is not None, 'state': 'running' if self.asr is not None else 'stopped',
                'model': self.config['model'], 'language': self.config['language'], 'device': self.config.get('device', 'cpu'),
                'compute': self.config.get('compute', 'int8'), 'maxConcurrency': 1, 'busy': self.lock.locked()}

    def _start(self):
        if self.asr is not None: return
        manifest = read_json(Path(self.config['runtime_dir']) / 'prepared.json')
        require(all(manifest[k] == self.config[k] for k in ('model', 'alignment_model', 'language')), 'service: prepared configuration changed')
        require(importlib.metadata.version('whisperx') == manifest['whisperx_version'], 'service: dependency changed; re-prepare in a fresh runtime')
        import whisperx
        import nltk
        nltk.data.path.insert(0, os.environ['NLTK_DATA'])
        nltk.data.find('tokenizers/punkt_tab')
        device = self.config.get('device', 'cpu')
        # Bundled pyannote VAD avoids torch.hub downloading an implicit Silero dependency.
        asr = whisperx.load_model(manifest['model_path'], device, compute_type=self.config.get('compute', 'int8'),
                                  language=self.config['language'], local_files_only=True, vad_method='pyannote',
                                  download_root=str(Path(self.config['runtime_dir']) / 'hf/hub'))
        aligner, metadata = whisperx.load_align_model(self.config['language'], device, model_name=manifest['alignment_model_path'], model_cache_only=True)
        self.asr, self.aligner, self.metadata = asr, aligner, metadata

    def control(self, action):
        require(self.lock.acquire(blocking=False), 'service: busy; cannot release another active request')
        try:
            if action in ('stop', 'restart'):
                self.asr = self.aligner = self.metadata = None; gc.collect()
                if self.config.get('device') == 'cuda':
                    import torch
                    torch.cuda.empty_cache()
            if action in ('start', 'restart'): self._start()
            return self.identity()
        finally: self.lock.release()

    def validate_input(self, request):
        path = Path(request['audio_path']).resolve()
        root = Path(self.config['input_root']).resolve()
        require(path.is_file() and path.is_relative_to(root), 'service: audio must be within configured input root')
        identity = wav_identity(path)
        require(request.get('audio_sha256') == identity['audio_sha256'], 'service: audio fingerprint mismatch')
        with wave.open(str(path), 'rb') as audio:
            require(audio.getframerate() == 16000 and audio.getnchannels() == 1 and audio.getsampwidth() == 2,
                    'service: 16 kHz mono PCM16 WAV required; no implicit clock conversion')
        require(identity['sample_count'] / 16000 <= self.config.get('max_duration_seconds', 600), 'service: audio exceeds duration limit')
        return path, identity

    def infer(self, request):
        require(self.lock.acquire(blocking=False), 'service: busy')
        try:
            path, identity = self.validate_input(request)
            self._start()
            import numpy as np
            import whisperx
            with wave.open(str(path), 'rb') as audio:
                samples = np.frombuffer(audio.readframes(audio.getnframes()), dtype='<i2').astype(np.float32) / 32768
            transcript = self.asr.transcribe(samples, batch_size=1, language=self.config['language'])
            raw = whisperx.align(transcript['segments'], self.aligner, self.metadata, samples,
                                 self.config.get('device', 'cpu'), interpolate_method='ignore', return_char_alignments=True)
            words = []
            for segment in raw['segments']:
                # Character times are acoustic evidence; missing times remain absent. Do not accept upstream interpolation.
                entries = segment.get('chars') if self.config['language'] in ('zh', 'ja') else segment.get('words')
                for entry in entries or []:
                    text = entry.get('char', entry.get('word', ''))
                    if not text.strip(): continue
                    item = {'text': text}
                    start, end, score = entry.get('start'), entry.get('end'), entry.get('score')
                    if all(type(v) in (int, float) and math.isfinite(v) for v in (start, end)) and 0 <= start < end:
                        item.update(start=start, end=end)
                    if type(score) in (int, float) and math.isfinite(score) and 0 <= score <= 1: item['score'] = score
                    words.append(item)
            require(wav_identity(path) == identity, 'service: audio changed during inference')
            return {'schema': 'voice-evidence/1', **identity, 'words': words, 'language': self.config['language'],
                    'producer': {'tool': 'WhisperX', 'version': importlib.metadata.version('whisperx'), 'model': self.config['model'],
                                 'device': self.config.get('device', 'cpu'), 'compute': self.config.get('compute', 'int8')},
                    'human_listened': False, 'pronunciation_correct': None}
        finally: self.lock.release()


class Jobs:
    def __init__(self, engine):
        self.engine = engine; self.lock = threading.Lock(); self.root = Path(engine.config['runtime_dir']) / 'jobs'
        self.root.mkdir(parents=True, exist_ok=True); self.items = {}; self.operations = {}
        for path in self.root.glob('*.receipt.json'):
            item = read_json(path)
            if item['status'] in ('queued', 'running'): item['status'] = 'unknown'
            self.items[item['id']] = item

    def save(self, item):
        path = self.root / (item['id'] + '.receipt.json'); temporary = path.with_suffix('.tmp')
        temporary.write_text(json.dumps(item, ensure_ascii=False, indent=2), encoding='utf-8'); os.replace(temporary, path)

    def submit(self, request):
        require(isinstance(request.get('requestId'), str) and re.fullmatch(r'[A-Za-z0-9_.-]{1,100}', request['requestId']), 'service: requestId required')
        payload = request.get('inputs', request)
        data = {k: payload[k] for k in ('audio_path', 'audio_sha256')}; signature = digest(data)
        with self.lock:
            existing = next((x for x in self.items.values() if x['requestId'] == request['requestId']), None)
            if existing:
                require(existing['request_sha256'] == signature, 'service: requestId reused for different audio')
                return existing
            require(not any(x['status'] in ('queued', 'running', 'unknown') for x in self.items.values()), 'service: capacity occupied, including unknown jobs')
            require(not any(x['status'] in ('queued', 'running', 'unknown') for x in self.operations.values()), 'service: capacity occupied by management operation')
            self.engine.validate_input(data)
            item = {'id': uuid.uuid4().hex, 'requestId': request['requestId'], 'request_sha256': signature, 'status': 'queued'}
            self.items[item['id']] = item; self.save(item)
        def run():
            item['status'] = 'running'; self.save(item)
            try:
                output = self.engine.infer(data); write_new(self.root / (item['id'] + '.json'), output)
                item.update(status='completed', outputUrl='/outputs/' + item['id'] + '.json')
            except Exception as exc:
                item.update(status='failed', error=type(exc).__name__ + ': ' + str(exc))
            self.save(item)
        threading.Thread(target=run, daemon=True).start()
        return item


def server(config, engine=None):
    engine = engine or Engine(config); jobs = Jobs(engine)
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args): pass
        def send(self, value, code=200):
            if isinstance(value, dict) and value.get('status') in ('queued', 'running', 'completed', 'failed', 'unknown'):
                value = {**value, 'state': {'completed': 'succeeded'}.get(value['status'], value['status'])}
            data = json.dumps(value, ensure_ascii=False, allow_nan=False).encode()
            self.send_response(code); self.send_header('Content-Type', 'application/json'); self.send_header('Content-Length', str(len(data)))
            self.end_headers(); self.wfile.write(data)
        def authorized(self):
            name = config.get('token_env')
            return not name or (os.environ.get(name) and self.headers.get('Authorization') == 'Bearer ' + os.environ[name])
        def rejected(self, post=False):
            # Local tools call this service directly. Browser pages add Origin, may
            # use a rebinding Host, or send simple text/plain bodies; refuse all three.
            if self.headers.get('Origin') is not None: return 403, 'origin not allowed'
            host = (self.headers.get('Host') or '').strip().lower()
            name = host[:host.find(']') + 1] if host.startswith('[') else host.rsplit(':', 1)[0]
            bound = str(config.get('host', '127.0.0.1')).lower()
            allowed = {'127.0.0.1', 'localhost', '[::1]', '[' + bound + ']' if ':' in bound else bound}
            allowed |= {str(x).lower() for x in config.get('allowed_hosts', [])}
            if name not in allowed - {'0.0.0.0', '[::]'}: return 403, 'host not allowed'
            if post and (self.headers.get('Content-Type') or '').split(';')[0].strip().lower() != 'application/json':
                return 415, 'content type must be application/json'
            return None
        def do_GET(self):
            if (bad := self.rejected()): return self.send({'error': bad[1]}, bad[0])
            if not self.authorized(): return self.send({'error': 'unauthorized'}, 401)
            if self.path in ('/health', '/status'): return self.send(engine.identity())
            if self.path.startswith('/jobs/'):
                item = jobs.items.get(self.path[6:]); return self.send(item or {'error': 'not found'}, 200 if item else 404)
            if self.path.startswith('/operations/'):
                item = jobs.operations.get(self.path[12:]); return self.send(item or {'error': 'not found'}, 200 if item else 404)
            match = re.fullmatch(r'/outputs/([a-f0-9]{32})\.json', self.path)
            if match and jobs.items.get(match[1], {}).get('status') == 'completed':
                return self.send(read_json(jobs.root / (match[1] + '.json')))
            self.send({'error': 'not found'}, 404)
        def do_POST(self):
            if (bad := self.rejected(post=True)): return self.send({'error': bad[1]}, bad[0])
            if not self.authorized(): return self.send({'error': 'unauthorized'}, 401)
            try:
                size = int(self.headers.get('Content-Length', 0)); require(0 < size <= 65536, 'service: request size invalid')
                data = json.loads(self.rfile.read(size))
                if self.path == '/jobs': return self.send(jobs.submit(data), 202)
                require(self.path in ('/start', '/stop', '/restart'), 'service: unknown operation')
                request_id = data.get('requestId', data.get('request_id'))
                require(isinstance(request_id, str) and request_id, 'service: requestId required')
                with jobs.lock:
                    require(not any(x['status'] in ('queued', 'running', 'unknown') for x in jobs.items.values()), 'service: active or unknown job prevents control')
                    opid = digest({'action': self.path, 'requestId': request_id})[:32]
                    if opid not in jobs.operations:
                        require(not any(x['status'] in ('queued', 'running', 'unknown') for x in jobs.operations.values()), 'service: management operation prevents control')
                        operation = {'id': opid, 'operationId': opid, 'status': 'queued'}
                        jobs.operations[opid] = operation
                        action = self.path[1:]
                        def run_control():
                            operation['status'] = 'running'
                            try:
                                engine.control(action); operation['status'] = 'completed'
                            except Exception as exc:
                                operation.update(status='failed', error=str(exc))
                        threading.Thread(target=run_control, daemon=True).start()
                self.send(jobs.operations[opid])
            except (ValueError, TypeError, KeyError, OSError, ImportError) as exc:
                self.send({'error': str(exc)}, 409 if 'busy' in str(exc) or 'capacity' in str(exc) or 'prevents' in str(exc) else 400)
    return ThreadingHTTPServer((config.get('host', '127.0.0.1'), config.get('port', 8769)), Handler)


def main():
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('command', choices=['prepare', 'status', 'infer', 'serve'])
    p.add_argument('--config', required=True); p.add_argument('--audio'); p.add_argument('--output'); args = p.parse_args()
    try:
        config = configuration(args.config)
        if args.command == 'prepare': result = prepare(config)
        elif args.command == 'serve': server(config).serve_forever(); return 0
        else:
            engine = Engine(config)
            if args.command == 'status': result = engine.identity()
            else:
                require(args.audio and args.output, 'infer: --audio and --output required')
                result = engine.infer({'audio_path': args.audio, 'audio_sha256': wav_identity(args.audio)['audio_sha256']})
                write_new(args.output, result); engine.control('stop')
        print(json.dumps(result, ensure_ascii=False)); return 0
    except (ValueError, KeyError, OSError, ImportError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)})); return 1


if __name__ == '__main__': raise SystemExit(main())
