import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
import wave

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from align import wav_identity
spec = importlib.util.spec_from_file_location('local_aligner_service', Path(__file__).resolve().parents[1] / 'aligner_service/service.py')
service = importlib.util.module_from_spec(spec); spec.loader.exec_module(service)


class ServiceTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.config = {'runtime_dir': str(self.root), 'input_root': str(self.root / 'inputs'), 'model': 'test',
                       'language': 'zh', 'host': '127.0.0.1', 'port': 0}
        (self.root / 'inputs').mkdir(); self.audio = self.root / 'inputs/test.wav'
        with wave.open(str(self.audio), 'wb') as w: w.setparams((1, 2, 16000, 0, 'NONE', '')); w.writeframes(b'\0\0' * 16000)

    def test_input_fingerprint_format_and_boundary(self):
        engine = service.Engine(self.config)
        data = {'audio_path': str(self.audio), 'audio_sha256': wav_identity(self.audio)['audio_sha256']}
        self.assertEqual(engine.validate_input(data)[1]['sample_rate'], 16000)
        data['audio_sha256'] = '0' * 64
        with self.assertRaises(ValueError): engine.validate_input(data)
        data['audio_path'] = str(self.root / 'outside.wav')
        with self.assertRaises(ValueError): engine.validate_input(data)

    def test_http_jobs_idempotency_busy_release_and_json_artifact(self):
        owner = self
        class FakeEngine:
            config = owner.config
            def __init__(self): self.ready = threading.Event(); self.calls = 0; self.stops = 0
            def identity(self): return {'state': 'running', 'maxConcurrency': 1}
            def validate_input(self, data): return None
            def infer(self, data):
                self.calls += 1; self.ready.wait(2)
                return {'schema': 'voice-evidence/1', 'audio_sha256': data['audio_sha256'], 'words': []}
            def control(self, action): self.stops += action == 'stop'; return self.identity()
        engine = FakeEngine(); server = service.server(self.config, engine)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close); self.addCleanup(server.shutdown)
        base = 'http://127.0.0.1:' + str(server.server_port)
        def request(path, data=None):
            req = urllib.request.Request(base + path, data=None if data is None else json.dumps(data).encode(), headers={'Content-Type': 'application/json'})
            with urllib.request.urlopen(req, timeout=5) as response: return json.load(response)
        payload = {'requestId': 'one', 'audio_path': str(self.audio), 'audio_sha256': 'a' * 64}
        job = request('/jobs', payload)
        self.assertIn(job['state'], ('queued', 'running'))
        self.assertEqual(request('/jobs', payload)['id'], job['id'])
        with self.assertRaises(urllib.error.HTTPError): request('/stop', {'requestId': 'stop-busy'})
        with self.assertRaises(urllib.error.HTTPError): request('/jobs', {**payload, 'requestId': 'two'})
        engine.ready.set()
        for _ in range(100):
            state = request('/jobs/' + job['id'])
            if state['state'] == 'succeeded': break
            time.sleep(.01)
        self.assertEqual(request(state['outputUrl'])['schema'], 'voice-evidence/1')
        stopped = request('/stop', {'requestId': 'stop-free'})
        self.assertEqual(stopped['state'], 'succeeded')
        self.assertEqual(request('/operations/' + stopped['operationId'])['state'], 'succeeded')
        self.assertEqual(engine.stops, 1); self.assertEqual(engine.calls, 1)

    def test_browser_origin_rebinding_host_and_simple_body_are_refused(self):
        class FakeEngine:
            config = self.config
            def identity(self): return {'state': 'running', 'maxConcurrency': 1}
        server = service.server(self.config, FakeEngine())
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close); self.addCleanup(server.shutdown)
        base = 'http://127.0.0.1:' + str(server.server_port)
        def status(path, data=None, headers=None):
            req = urllib.request.Request(base + path, data=data, headers=headers or {})
            try:
                with urllib.request.urlopen(req, timeout=5) as response: return response.status
            except urllib.error.HTTPError as error: return error.code
        self.assertEqual(status('/health'), 200)
        self.assertEqual(status('/health', headers={'Origin': 'http://example.invalid'}), 403)
        self.assertEqual(status('/health', headers={'Host': 'attacker.example:' + str(server.server_port)}), 403)
        body = json.dumps({'requestId': 'x'}).encode()
        self.assertEqual(status('/stop', body, {'Content-Type': 'text/plain'}), 415)
        self.assertEqual(status('/stop', body, {'Content-Type': 'application/json', 'Origin': 'null'}), 403)

    def test_restart_unknown_receipt_retains_capacity(self):
        engine = service.Engine(self.config); jobs = service.Jobs(engine)
        item = {'id': 'a' * 32, 'requestId': 'old', 'request_sha256': 'x', 'status': 'running'}
        jobs.save(item); restored = service.Jobs(engine)
        self.assertEqual(restored.items[item['id']]['status'], 'unknown')
        with self.assertRaisesRegex(ValueError, 'capacity occupied'): restored.submit({'requestId': 'new', 'audio_path': str(self.audio), 'audio_sha256': 'a' * 64})


if __name__ == '__main__': unittest.main()
