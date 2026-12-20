import importlib.util
from dataclasses import replace
import json
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path

try:
    import indextts_manager as mod
except ModuleNotFoundError as exc:
    if exc.name != 'indextts_manager':
        raise
    mod = None


class ManagerTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(mod, 'The approved management API has not been implemented yet')
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.cfg = mod.Config(self.root, '127.0.0.1', 17860, 17861,
                              ('127.0.0.0/8',), 'test-secret-' + 'x' * 32)
        self.record = {'pid': 200, 'create_time': 10.25,
                       'executable': str(self.root / 'runtime/python/python.exe')}
        self.snapshot = dict(self.record, cmdline=[self.record['executable']] + self.cfg.tts_args,
                             cwd=str(self.root / 'trainer'))

    def test_reused_pid_cannot_be_stopped(self):
        changed = dict(self.snapshot, create_time=22.5)
        with self.assertRaises(mod.SafetyError):
            mod.verify_identity(self.cfg, self.record, changed)

    def test_same_runtime_running_other_script_is_not_owned(self):
        changed = dict(self.snapshot, cmdline=[self.record['executable'], 'train.py'])
        with self.assertRaises(mod.SafetyError):
            mod.verify_identity(self.cfg, self.record, changed)

    def test_different_model_or_binding_is_not_owned(self):
        for index, replacement in ((3, '0.0.0.0'), (-1, 'another-model.pth')):
            args = self.snapshot['cmdline'].copy()
            args[index] = replacement
            with self.assertRaises(mod.SafetyError):
                mod.verify_identity(self.cfg, self.record, dict(self.snapshot, cmdline=args))

    def test_different_working_directory_is_not_owned(self):
        with self.assertRaises(mod.SafetyError):
            mod.verify_identity(self.cfg, self.record, dict(self.snapshot, cwd=str(self.root)))

    def test_valid_owned_process_passes(self):
        mod.verify_identity(self.cfg, self.record, self.snapshot)

    def test_cuda_fault_is_distinguished_from_http_reachability(self):
        phase = mod.classify_logs('>> start inference...\n',
                                  'torch.AcceleratorError: CUDA error: an illegal instruction was encountered')
        self.assertEqual(phase['phase'], 'faulted')
        self.assertEqual(phase['error_code'], 'cuda_illegal_instruction')

    def test_zero_waiting_jobs_does_not_mark_started_inference_idle(self):
        self.assertEqual(mod.classify_logs('>> start inference...\n', '')['phase'], 'generating')

    def test_finished_output_is_idle(self):
        result = mod.classify_logs('>> start inference...\n>> wav file saved to: outputs/a.wav\n', '')
        self.assertEqual(result['phase'], 'idle')

    def test_non_sensitive_error_summary_does_not_leak_raw_log(self):
        result = mod.classify_logs('', 'ValueError: secret-token=user-voice-transcript')
        self.assertNotIn('secret-token', json.dumps(result))

    def test_operations_serialize_and_request_id_deduplicates(self):
        entered, release = threading.Event(), threading.Event()
        def work():
            entered.set()
            release.wait(3)
            return {'ok': True}
        ops = mod.Operations(self.root / 'ops.json')
        first = ops.submit('start', 'request-1', work)
        self.assertTrue(entered.wait(1))
        self.assertEqual(ops.submit('start', 'request-1', work)['id'], first['id'])
        with self.assertRaises(mod.ConflictError):
            ops.submit('stop', 'request-2', work)
        with self.assertRaises(mod.ConflictError):
            ops.submit('restart', 'request-1', work)
        release.set()
        for _ in range(100):
            if ops.get(first['id'])['state'] == 'succeeded':
                break
            time.sleep(.01)
        self.assertEqual(ops.get(first['id'])['state'], 'succeeded')


class StubController:
    def __init__(self):
        self.state = 'stopped'
    def status(self):
        return {'service': {'state': self.state}, 'secret_free': True}
    def perform(self, action):
        self.state = 'stopped' if action == 'stop' else 'running'
        return {'state': self.state}


class HttpTests(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(mod, 'The approved management API has not been implemented yet')
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.cfg = mod.Config(Path(self.tmp.name), '127.0.0.1', 17860, 0,
                              ('127.0.0.0/8',), 'test-secret-' + 'x' * 32)
        self.ctrl = StubController()
        self.ops = mod.Operations(Path(self.tmp.name) / 'ops.json')
        self.server = mod.make_server(self.cfg, self.ctrl, self.ops)
        self.port = self.server.server_address[1]
        self.base = f'http://127.0.0.1:{self.port}'
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def request(self, path, *, method='GET', token=True, body=None, origin=None):
        headers = {}
        if token:
            headers['Authorization'] = 'Bearer ' + self.cfg.token
        if body is not None:
            body = json.dumps(body).encode()
            headers['Content-Type'] = 'application/json'
        if origin:
            headers['Origin'] = origin
        req = urllib.request.Request(self.base + path, data=body, method=method, headers=headers)
        try:
            response = self.opener.open(req, timeout=3)
        except urllib.error.HTTPError as e:
            response = e
        with response:
            return response.status, response.read()

    def test_no_credentials_cannot_read_status_or_change_service(self):
        self.assertEqual(self.request('/status', token=False)[0], 401)
        self.assertEqual(self.request('/start', method='POST', token=False, body={})[0], 401)
        self.assertEqual(self.ctrl.state, 'stopped')

    def test_foreign_origin_cannot_stop_even_with_token(self):
        self.ctrl.state = 'running'
        result = self.request('/stop', method='POST', body={}, origin='https://untrusted.example')
        self.assertEqual(result[0], 403)
        self.assertEqual(self.ctrl.state, 'running')

    def test_second_manager_cannot_bind_same_address(self):
        with self.assertRaises(OSError):
            mod.make_server(replace(self.cfg, manager_port=self.port), self.ctrl, self.ops)

    def test_foreign_host_is_rejected(self):
        request = urllib.request.Request(self.base + '/status', headers={
            'Host': 'attacker.example', 'Authorization': 'Bearer ' + self.cfg.token})
        with self.assertRaises(urllib.error.HTTPError) as caught:
            self.opener.open(request, timeout=3)
        self.assertEqual(caught.exception.code, 403)

    def test_lan_restriction_is_enforced_even_with_valid_key(self):
        restricted = replace(self.cfg, allowed_networks=('192.0.2.0/24',))
        server = mod.make_server(restricted, self.ctrl, self.ops)
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        req = urllib.request.Request(f'http://127.0.0.1:{server.server_address[1]}/status',
                                     headers={'Authorization': 'Bearer ' + self.cfg.token})
        with self.assertRaises(urllib.error.HTTPError) as caught:
            self.opener.open(req, timeout=3)
        self.assertEqual(caught.exception.code, 403)

    def test_get_does_not_mutate_and_cannot_serve_arbitrary_files(self):
        self.assertEqual(self.request('/start')[0], 405)
        self.assertEqual(self.request('/../access-token.txt')[0], 404)
        self.assertEqual(self.ctrl.state, 'stopped')

    def test_unknown_command_fields_are_rejected(self):
        result = self.request('/start', method='POST', body={'command': 'calc.exe'})
        self.assertEqual(result[0], 400)
        self.assertEqual(self.ctrl.state, 'stopped')

    def test_operation_survives_client_response_closing(self):
        code, raw = self.request('/start', method='POST', body={'request_id': 'http-start'})
        self.assertEqual(code, 202)
        job = json.loads(raw)
        for _ in range(100):
            code, raw = self.request('/operations/' + job['id'])
            if json.loads(raw)['state'] == 'succeeded':
                break
            time.sleep(.01)
        self.assertEqual(json.loads(raw)['state'], 'succeeded')
        self.assertEqual(self.ctrl.state, 'running')
        code, raw = self.request('/status')
        self.assertEqual(json.loads(raw)['service']['state'], 'running')
        self.assertNotIn(self.cfg.token, raw.decode())


if __name__ == '__main__':
    unittest.main()
