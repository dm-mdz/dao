"""Python 3 standard-library client for the fixed IndexTTS management API."""
import argparse
import json
import sys
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['status', 'start', 'stop', 'restart', 'wait'])
    parser.add_argument('--url', default='http://127.0.0.1:7861')
    parser.add_argument('--key-file', type=Path, default=Path(__file__).parent / 'access-token.txt')
    parser.add_argument('--request-id', help='Reuse this ID after a network failure; do not change the action.')
    parser.add_argument('--operation-id', help='Required for wait')
    parser.add_argument('--no-wait', action='store_true')
    parser.add_argument('--timeout', type=int, default=300)
    args = parser.parse_args()
    key = args.key_file.read_text(encoding='utf-8-sig').strip()
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def request(path, data=None):
        headers = {'Authorization': 'Bearer ' + key}
        body = None
        if data is not None:
            body = json.dumps(data).encode('utf-8')
            headers['Content-Type'] = 'application/json'
        req = urllib.request.Request(args.url.rstrip('/') + path, data=body, headers=headers)
        with opener.open(req, timeout=15) as response:
            return json.load(response)

    def show(value):
        print(json.dumps(value, ensure_ascii=False, indent=2), flush=True)

    if args.action == 'status':
        show(request('/status'))
        return 0
    if args.action == 'wait':
        if not args.operation_id:
            parser.error('--operation-id is required for wait')
        operation_id = args.operation_id
    else:
        request_id = args.request_id or uuid.uuid4().hex
        # Print before sending so a lost response can be recovered with the same ID.
        show({'request_id': request_id, 'action': args.action})
        job = request('/' + args.action, {'request_id': request_id})
        show(job)
        operation_id = job['id']
        if args.no_wait:
            return 0
    deadline = time.monotonic() + args.timeout
    while time.monotonic() < deadline:
        job = request('/operations/' + operation_id)
        if job['state'] not in ('running', 'queued'):
            show(job)
            return 0 if job['state'] == 'succeeded' else 1
        time.sleep(2)
    show({'error': 'Client wait timed out; server operation continues.', 'operation_id': operation_id})
    return 2


if __name__ == '__main__':
    try:
        sys.exit(main())
    except urllib.error.HTTPError as exc:
        print(json.dumps({'http_status': exc.code, 'response': exc.read().decode('utf-8', errors='replace')}, ensure_ascii=False))
        sys.exit(1)
    except (OSError, ValueError) as exc:
        print('Request failed: ' + str(exc), file=sys.stderr)
        sys.exit(1)
