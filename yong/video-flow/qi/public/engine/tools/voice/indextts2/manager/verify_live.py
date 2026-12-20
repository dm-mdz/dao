"""Explicit local validation: one restart of an idle owned service; leave it running."""
import hashlib
import json
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path

import psutil
from indextts_manager import load_config, now, write_json

work = Path(__file__).resolve().parent
cfg = load_config(work / 'manager-config.json')
base = f'http://{cfg.host}:{cfg.manager_port}'
opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
proof = {'started_at': now(), 'generation_submitted': False, 'checks': {}}


def request(path, data=None, auth=True):
    headers = {'Authorization': 'Bearer ' + cfg.token} if auth else {}
    if data is not None:
        headers['Content-Type'] = 'application/json'
        data = json.dumps(data).encode()
    req = urllib.request.Request(base + path, data=data, headers=headers)
    try:
        reply = opener.open(req, timeout=15)
    except urllib.error.HTTPError as exc:
        reply = exc
    with reply:
        body = reply.read()
        assert cfg.token.encode() not in body
        return reply.status, body, dict(reply.headers)


def value(path, data=None):
    code, body, _ = request(path, data)
    assert code in (200, 202), (code, body)
    return json.loads(body)


def wait(job):
    deadline = time.monotonic() + 270
    while time.monotonic() < deadline:
        job = value('/operations/' + job['id'])
        if job['state'] not in ('running', 'queued'):
            assert job['state'] == 'succeeded', job
            return job
        time.sleep(2)
    raise AssertionError('Operation timeout: ' + job['id'])


for route in ('/', '/app.js', '/style.css'):
    code, _, headers = request(route, auth=False)
    assert code == 200
    assert headers['Cache-Control'] == 'no-store'
    assert "frame-ancestors 'none'" in headers['Content-Security-Policy']
proof['checks']['public_ui_assets'] = True
assert request('/status', auth=False)[0] == 401
assert request('/start', {}, auth=False)[0] == 401
proof['checks']['unauthorized_api_blocked'] = True
before = value('/status')
assert before['service']['state'] == 'running', before['service']
assert before['service']['phase'] == 'idle' and before['service']['waiting_jobs'] == 0, before['service']
old_pid = before['service']['pid']
manager_pid = before['manager']['pid']
old_process = psutil.Process(old_pid)
proof['old_pid'] = old_pid
print('Service is idle; validating duplicate start and one restart.', flush=True)
request_id = 'validation-start-' + uuid.uuid4().hex
first = wait(value('/start', {'request_id': request_id}))
assert first['result']['already_running'] and first['result']['service_pid'] == old_pid
assert value('/start', {'request_id': request_id})['id'] == first['id']
proof['checks']['start_and_replay_keep_same_pid'] = True
before = value('/status')
assert before['service']['phase'] == 'idle' and before['service']['waiting_jobs'] == 0
restart = value('/restart', {'request_id': 'validation-restart-' + uuid.uuid4().hex})
proof['restart_operation_id'] = restart['id']
write_json(work / 'verification.json', proof)
print('Restart accepted; operation ' + restart['id'], flush=True)
assert value('/status')['manager']['pid'] == manager_pid
assert value('/operations/' + restart['id'])['action'] == 'restart'
proof['checks']['manager_independent_during_restart'] = True
restart = wait(restart)
assert restart['result']['stop']['service_process_exited']
assert not restart['result']['stop']['port_listening']
assert not old_process.is_running()
assert restart['result']['start']['reference_sha256'] == hashlib.sha256(cfg.reference.read_bytes()).hexdigest()
time.sleep(2.1)
after = value('/status')
assert after['service']['state'] == 'running' and after['service']['http_available'], after
assert after['service']['pid'] != old_pid
assert after['manager']['pid'] == manager_pid
assert not restart['result']['start']['inference_test_submitted']
proof.update({'finished_at': now(), 'new_pid': after['service']['pid'],
              'manager_pid': manager_pid, 'manager_rss_mib': round(psutil.Process(manager_pid).memory_info().rss / 1048576, 1),
              'restart_result': restart['result'], 'final_status': after})
proof['checks']['guarded_stop_port_release_and_same_voice_start'] = True
write_json(work / 'verification.json', proof)
print(json.dumps(proof, ensure_ascii=False, indent=2), flush=True)
