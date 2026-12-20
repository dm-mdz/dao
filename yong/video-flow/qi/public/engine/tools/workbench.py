"""Manage the pinned workbench using external machine configuration and data."""
import argparse
import hashlib
import importlib.util
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
ENGINE = ROOT / 'qi/public/engine'
MODULE = ENGINE / 'tools/workbench'
_background_spec = importlib.util.spec_from_file_location('workbench_background', ENGINE / 'tools/windows_background.py')
_background = importlib.util.module_from_spec(_background_spec)
_background_spec.loader.exec_module(_background)
no_window = _background.no_window
_boundary_spec = importlib.util.spec_from_file_location('workbench_source_boundary', ENGINE / 'source_boundary.py')
_boundary = importlib.util.module_from_spec(_boundary_spec)
_boundary_spec.loader.exec_module(_boundary)


def verify_module(module=MODULE):
    module = Path(module).resolve()
    lock = json.loads((module / 'UPSTREAM.json').read_text(encoding='utf-8'))
    if lock.get('schema_version') != 1 or not re.fullmatch('[a-f0-9]{40}', lock.get('source_commit', '')):
        raise ValueError('Workbench release provenance is not finalized')
    expected = lock['files']
    for rel, digest in expected.items():
        p = module / rel
        if p.is_symlink() or not p.resolve().is_relative_to(module) or not p.is_file():
            raise ValueError('Workbench source is missing or linked: ' + rel)
        if hashlib.sha256(p.read_bytes()).hexdigest() != digest:
            raise ValueError('Workbench source differs from reviewed release: ' + rel)
    actual = {p.relative_to(module).as_posix() for p in module.rglob('*') if p.is_file()
              and '__pycache__' not in p.parts and p.suffix != '.pyc' and p.name != 'UPSTREAM.json'}
    if actual != set(expected):
        raise ValueError('Workbench inventory differs from reviewed release')
    return {'status': 'verified', 'source_commit': lock['source_commit'], 'files': len(expected)}


def project_roots(machine):
    """Expand explicit roots and library channels without moving or creating data."""
    storage = machine.get('project_storage', {})
    if not isinstance(storage, dict) or not isinstance(storage.get('roots', {}), dict):
        raise ValueError('Invalid project_storage roots')
    roots = dict(storage.get('roots', {}))
    def add(root_id, value):
        if root_id in roots and (not isinstance(roots[root_id], str) or
                                 Path(roots[root_id]).resolve() != Path(value).resolve()):
            raise ValueError('Conflicting project storage root ID')
        roots[root_id] = value
    for root_id in ('primary', 'fallback'):
        if root_id + '_root' in storage:
            add(root_id, storage[root_id + '_root'])
    library = machine.get('library_storage', {})
    if not isinstance(library, dict) or not isinstance(library.get('channels', {}), dict):
        raise ValueError('Invalid library_storage channels')
    channels = library.get('channels', {})
    if channels:
        raw = library.get('library_root')
        if not isinstance(raw, str) or not Path(raw).is_absolute() or '..' in Path(raw).parts:
            raise ValueError('Invalid library_storage.library_root')
        _boundary.require_external(raw, 'Library storage must be separate from source', source_root=ROOT)
        for root_id, channel in channels.items():
            if (not isinstance(channel, str) or not channel or channel != channel.strip() or
                    channel.startswith('.') or channel.endswith('.') or len(channel) > 100 or
                    any(c in channel for c in '/\\:\0<>|?*"') or
                    any(ord(c) < 32 or ord(c) == 127 for c in channel) or
                    re.fullmatch(r'(?:con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³])(?:\..*)?', channel, re.I)):
                raise ValueError('Invalid library_storage channel')
            add(root_id, str(Path(raw) / '视频制作库' / channel / '各期工程'))
    normalized = set()
    for root_id, value in roots.items():
        if (not isinstance(root_id, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,127}', root_id) or
                not isinstance(value, str) or not value or not Path(value).is_absolute()):
            raise ValueError('Invalid project_storage roots')
        path = _boundary.require_external(value, 'Project storage must be separate from source', source_root=ROOT)
        key = str(path).lower()
        if key in normalized:
            raise ValueError('Project storage roots must be distinct')
        normalized.add(key)
    if set(roots) - set(channels) and 'fallback' not in roots:
        raise ValueError('A fallback root is required for existing project binding claims')
    return roots


def project_libraries(machine):
    """Only startup configuration can authorize a channel and its shared asset IDs."""
    project_roots(machine)
    library = machine.get('library_storage', {})
    channels = library.get('channels', {})
    assets = library.get('shared_assets', {})
    if not isinstance(assets, dict) or set(assets) - set(channels):
        raise ValueError('Invalid library_storage shared_assets')
    result = {}
    for root_id, channel in channels.items():
        registered = assets.get(root_id, {})
        if not isinstance(registered, dict):
            raise ValueError('Invalid shared asset registry')
        for asset_id, relative in registered.items():
            if (not isinstance(asset_id, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,127}', asset_id) or
                    not isinstance(relative, str) or not relative or
                    any(c in relative for c in '\\\0:') or relative.startswith('/') or
                    any(not p or p.startswith('.') or p.endswith((' ', '.')) for p in relative.split('/'))):
                raise ValueError('Invalid shared asset registry')
        value = {'libraryRoot': library['library_root'], 'channel': channel, 'assets': registered}
        if 'library_id' in library:
            value['libraryId'] = library['library_id']
        result[root_id] = value
    return result


def _load_machine_json(file: Path):
    import importlib.util
    for p in Path(__file__).resolve().parents:
        mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
        if mod_path.is_file():
            spec = importlib.util.spec_from_file_location('_dao_paths_wb', mod_path)
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                cfg, _ = mod.load_config(file)
                return cfg
    return json.loads(file.read_text(encoding='utf-8-sig'))


def configuration(filename):
    file = Path(filename).resolve()
    if file.is_relative_to(ROOT) and not file.is_relative_to(ROOT / 'qi/private'):
        raise ValueError('Machine configuration must be external or within qi/private')
    machine = _load_machine_json(file)
    cfg = machine.get('workbench')
    if not isinstance(cfg, dict) or not isinstance(cfg.get('runtime_root'), str):
        raise ValueError('Configure workbench.runtime_root in the explicit machine config')
    raw = Path(cfg['runtime_root'])
    if not raw.is_absolute():
        raise ValueError('workbench.runtime_root must be absolute')
    runtime = _boundary.require_external(raw, 'Workbench runtime must be separate from source', source_root=ROOT)
    port = cfg.get('port', 43127)
    if isinstance(port, bool) or not isinstance(port, int) or not 1024 <= port <= 65535 or port in [7860, 7861, 8766, *range(8827, 8835)]:
        raise ValueError('Invalid or reserved workbench port')
    node = cfg.get('node_executable') or shutil.which('node')
    if not isinstance(node, str) or not Path(node).is_file():
        raise ValueError('Install Node.js 24 or configure workbench.node_executable')
    version = subprocess.run([node, '--version'], capture_output=True, text=True, timeout=10, check=True, **no_window()).stdout.strip()
    if not version.startswith('v') or int(version[1:].split('.')[0]) < 24:
        raise ValueError('Node.js 24 or newer is required')
    env = dict(os.environ)
    # Do not inherit another workbench instance's data/port/engine settings.
    env.update(WORKBENCH_RUNTIME_ROOT=str(raw), WORKBENCH_DATA=str(raw / 'app'), WORKBENCH_PORT=str(port), WORKBENCH_MANAGED='1')
    roots = project_roots(machine)
    if roots:
        env['WORKBENCH_PROJECT_ROOTS'] = json.dumps(roots, ensure_ascii=False)
    else:
        env.pop('WORKBENCH_PROJECT_ROOTS', None)
    libraries = project_libraries(machine)
    if libraries:
        env['WORKBENCH_PROJECT_LIBRARIES'] = json.dumps(libraries, ensure_ascii=False)
    else:
        env.pop('WORKBENCH_PROJECT_LIBRARIES', None)
    if cfg.get('ffmpeg_directory'):
        ffmpeg = Path(cfg['ffmpeg_directory'])
        if not ffmpeg.is_absolute() or not ffmpeg.is_dir():
            raise ValueError('Invalid workbench.ffmpeg_directory')
        env['PATH'] = str(ffmpeg) + os.pathsep + env.get('PATH', '')
    if cfg.get('chrome_executable'):
        chrome = Path(cfg['chrome_executable'])
        if not chrome.is_absolute() or not chrome.is_file():
            raise ValueError('Invalid workbench.chrome_executable')
        env['WORKBENCH_CHROME'] = str(chrome)
    return node, port, env


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', type=Path, help='Explicit machine config, external or within qi/private')
    parser.add_argument('command', choices=('verify', 'start', 'status', 'stop', 'api', 'install-engines', 'lan-enable', 'lan-disable'))
    parser.add_argument('arguments', nargs=argparse.REMAINDER)
    args = parser.parse_args(argv)
    try:
        verified = verify_module()
        if args.command == 'verify':
            if args.arguments:
                raise ValueError('verify takes no additional arguments')
            print(json.dumps(verified)); return 0
        if not args.config:
            raise ValueError('--config is required; see qi/public/reference/WORKBENCH.md')
        node, port, env = configuration(args.config)
        if args.command in ('start', 'status'):
            # Show the selected identity, never the configuration contents or credentials.
            print(json.dumps({'sourceRoot': str(ROOT), 'machineConfig': str(args.config.resolve()),
                              'reviewedInventorySha256': hashlib.sha256((MODULE / 'UPSTREAM.json').read_bytes()).hexdigest(),
                              'runtimeRoot': env['WORKBENCH_RUNTIME_ROOT'], 'port': port,
                              'projectSelection': 'Use the explicit projectId in the page or API request'}, ensure_ascii=True),
                  file=sys.stderr, flush=True)
        if args.command in ('lan-enable', 'lan-disable'):
            if len(args.arguments) != (1 if args.command == 'lan-enable' else 0):
                raise ValueError('lan-enable requires one assigned IPv4 address; lan-disable takes no arguments')
            command = [node, str(MODULE / 'scripts/lan.mjs'), args.command, *args.arguments]
        elif args.command == 'api':
            if not args.arguments:
                raise ValueError('api requires a command; use api --help')
            command = [node, str(MODULE / 'scripts/api.mjs'), '--port', str(port), *args.arguments]
        else:
            if args.arguments:
                raise ValueError('Unexpected additional arguments')
            if args.command == 'install-engines' and (Path(env['WORKBENCH_DATA']) / '.workbench.lock').exists():
                raise ValueError('Stop the configured workbench before changing render dependencies')
            command = [node, str(MODULE / ('src/render/install.mjs' if args.command == 'install-engines' else 'scripts/start.mjs'))]
            if args.command != 'install-engines': command.append(args.command)
        result = subprocess.run(command, cwd=MODULE, env=env, shell=False,
                                stdin=sys.stdin, stdout=sys.stdout, stderr=sys.stderr, **no_window()).returncode
        if result == 0 and args.command == 'install-engines':
            _background.install(Path(env['WORKBENCH_RUNTIME_ROOT']) / 'engines/node_modules/hyperframes/bin/hyperframes.mjs')
        return result
    except (OSError, ValueError, KeyError, subprocess.SubprocessError):
        # Configuration can contain credentials. Never echo JSON or arbitrary exception values.
        print('Workbench command failed: check reviewed source inventory, external workbench configuration and installed Node.js; no fallback source was used.', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
