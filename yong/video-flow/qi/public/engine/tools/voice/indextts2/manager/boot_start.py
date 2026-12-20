"""Boot entry: start only the LAN manager; load TTS explicitly when needed."""
import json
import socket
import subprocess
import time
import urllib.error
import urllib.request
from datetime import datetime
from pathlib import Path

WORK = Path(__file__).resolve().parent
ROOT = WORK.parent
HIDDEN = subprocess.CREATE_NO_WINDOW


def main():
    config = json.loads((WORK / 'manager-config.json').read_text(encoding='utf-8-sig'))
    key = Path(config['token_file']).read_text(encoding='utf-8-sig').strip()
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    base = f"http://{config['host']}:{config['manager_port']}"
    receipt = {'started_at': datetime.now().astimezone().isoformat(), 'status': 'starting',
               'expected_voice': 'user_voice_v1', 'mode': 'manager_only'}
    log = ROOT / 'reports' / 'autostart-latest.json'

    def save():
        log.write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding='utf-8')

    def request(path):
        headers = {'Authorization': 'Bearer ' + key}
        req = urllib.request.Request(base + path, headers=headers)
        with opener.open(req, timeout=10) as response:
            return json.load(response)

    def validate(status):
        if status.get('voice', {}).get('model') != 'user_voice_v1':
            raise RuntimeError('Unexpected voice; automatic model switching is not permitted.')
        if status['service']['state'] == 'safety_blocked':
            raise RuntimeError('Service identity check blocked startup.')

    try:
        save()
        deadline = time.monotonic() + 300
        while True:
            try:
                with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
                    sock.bind((config['host'], 0))
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise RuntimeError('Configured LAN address did not become available.')
                time.sleep(3)
        try:
            current = request('/status')
        except urllib.error.HTTPError:
            raise
        except (OSError, TimeoutError):
            # Existing helper uses WMI so the manager outlives this scheduled task.
            started = subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive',
                '-ExecutionPolicy', 'Bypass', '-File', str(WORK / 'Start-Manager-Detached.ps1')],
                cwd=str(WORK), capture_output=True, timeout=60, creationflags=HIDDEN)
            if started.returncode:
                raise RuntimeError('Manager launch helper failed.')
            deadline = time.monotonic() + 90
            while True:
                try:
                    current = request('/status')
                    break
                except urllib.error.HTTPError:
                    raise
                except (OSError, TimeoutError):
                    if time.monotonic() >= deadline:
                        raise RuntimeError('Manager did not become available.')
                    time.sleep(3)
        validate(current)
        # Boot never starts or stops inference. Explicit /start and /stop requests
        # retain their existing behavior for a caller's complete generation batch.
        receipt.update(status='ready', service=current['service'], voice=current['voice'],
                       tts_url=current['tts_url'], manager_url=base)
    except Exception as exc:
        receipt.update(status='failed', error=type(exc).__name__ + ': ' + str(exc))
        raise
    finally:
        receipt['finished_at'] = datetime.now().astimezone().isoformat()
        save()


if __name__ == '__main__':
    main()
