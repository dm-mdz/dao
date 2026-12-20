"""Run a pinned HyperFrames CLI quietly, or protect its installed entry point.

This changes console visibility only. It does not detach jobs, swallow output,
upgrade engines, set global NODE_OPTIONS, or modify a production project.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

ROOT = Path(__file__).resolve().parents[4]
HOOK = ROOT / 'qi/public/engine/tools/runtime/windows-background.cjs'
MARKER = 'import "./video-workflow-windows-background.cjs"; // video-workflow background v1\n'


def no_window():
    return {'creationflags': subprocess.CREATE_NO_WINDOW} if os.name == 'nt' else {}


def checked_cli(raw):
    cli = Path(raw).absolute()
    if not cli.is_file() or cli.is_symlink() or cli.resolve() != cli:
        raise ValueError('CLI must be an existing regular file without linked ancestors')
    package = cli.parent.parent
    metadata = json.loads((package / 'package.json').read_text(encoding='utf-8'))
    bins = metadata.get('bin', {})
    entry = bins if isinstance(bins, str) else bins.get('hyperframes', '')
    if (metadata.get('name') != 'hyperframes' or not entry or
            (package / entry).resolve() != cli or cli.parent.name != 'bin' or
            cli.suffix != '.mjs'):
        raise ValueError('Expected the declared HyperFrames .mjs CLI entry')
    return cli, metadata['version']


def atomic_write(path, data):
    temporary = path.with_name(path.name + '.tmp-' + uuid.uuid4().hex)
    try:
        with temporary.open('xb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def install(raw):
    cli, version = checked_cli(raw)
    before = cli.read_bytes()
    marker = MARKER.encode()
    original = before.replace(marker, b'', 1) if marker in before else before
    if b'../dist/cli.js' not in original or before.count(marker) > 1:
        raise ValueError('Unrecognized CLI layout; preserve it for review')
    backup = cli.with_name(cli.name + '.video-workflow-original')
    hook = cli.parent / 'video-workflow-windows-background.cjs'
    if hook.is_symlink() or backup.is_symlink():
        raise ValueError('Linked runtime support files are not supported')
    if backup.exists() and backup.read_bytes() != original:
        raise ValueError('CLI changed since backup; review the new engine before applying')
    if not backup.exists():
        # Exclusive creation preserves a previous baseline, including concurrent installs.
        with backup.open('xb') as stream:
            stream.write(original)
            stream.flush()
            os.fsync(stream.fileno())
    split = original.find(b'\n') + 1 if original.startswith(b'#!') else 0
    patched = original[:split] + marker + original[split:]
    payload = HOOK.read_bytes()
    changed = before != patched or not hook.exists() or hook.read_bytes() != payload
    if not hook.exists() or hook.read_bytes() != payload:
        atomic_write(hook, payload)
    if cli.read_bytes() != before:
        raise ValueError('CLI changed concurrently; entry was not replaced')
    if before != patched:
        atomic_write(cli, patched)
    if cli.read_bytes() != patched or hook.read_bytes() != payload:
        raise ValueError('Background entry verification failed')
    return {'status': 'protected', 'version': version, 'changed': changed,
            'original_sha256': hashlib.sha256(original).hexdigest(),
            'hook_sha256': hashlib.sha256(payload).hexdigest()}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    patch = sub.add_parser('install', help='Protect an existing installed HyperFrames CLI, preserving its original')
    patch.add_argument('--cli', required=True, type=Path)
    run = sub.add_parser('run', help='Run a specific installed CLI with its console subprocesses hidden')
    run.add_argument('--cli', required=True, type=Path)
    run.add_argument('--node', default=shutil.which('node'))
    run.add_argument('arguments', nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)
    if args.command == 'install':
        print(json.dumps(install(args.cli))); return 0
    cli, _ = checked_cli(args.cli)
    if not args.node:
        raise ValueError('Node.js executable is required')
    arguments = args.arguments[1:] if args.arguments[:1] == ['--'] else args.arguments
    return subprocess.run([args.node, '--require', str(HOOK), str(cli), *arguments],
                          shell=False, stdin=sys.stdin, stdout=sys.stdout, stderr=sys.stderr,
                          **no_window()).returncode


if __name__ == '__main__':
    raise SystemExit(main())
