"""Create one video project at the configured primary or offline fallback root."""
import argparse
import hashlib
import json
import os
import re
import unicodedata
from pathlib import Path


_DEVICE = re.compile(r'^(?:con|prn|aux|nul|com[0-9]|lpt[0-9])(?:\..*)?$', re.I)


def _roots(config):
    storage = config.get('project_storage') if isinstance(config, dict) else None
    if not isinstance(storage, dict):
        raise ValueError('PROJECT_STORAGE_CONFIG_REQUIRED')
    result = {}
    for key in ('primary', 'fallback'):
        value = storage.get(key + '_root')
        if not isinstance(value, str) or not Path(value).is_absolute():
            raise ValueError('PROJECT_STORAGE_ROOT_INVALID')
        result[key] = Path(value)
    if result['primary'] == result['fallback']:
        raise ValueError('PROJECT_STORAGE_ROOT_INVALID')
    return result


def _name(name):
    if (not isinstance(name, str) or not name or len(name) > 100 or
            name != name.strip() or name.endswith('.') or name in ('.', '..') or name.startswith('.') or
            any(c in name for c in '/\\:\0<>|?*') or _DEVICE.fullmatch(name) or
            any(ord(c) < 32 for c in name)):
        raise ValueError('PROJECT_NAME_INVALID')
    return name


def _available(root):
    return root.is_dir() and not root.is_symlink() and os.access(root, os.W_OK)


def create_project(config, name):
    name = _name(name)
    roots = _roots(config)
    root_id = next((key for key in ('primary', 'fallback') if _available(roots[key])), None)
    if root_id is None:
        raise ValueError('PROJECT_ROOT_OFFLINE')
    # Claims live on the local fallback disk, so an offline primary cannot make
    # an already allocated name look new. A stranded claim fails closed.
    claims = roots['fallback'] / '.project-storage-bindings'
    try:
        claims.mkdir(exist_ok=True)
    except OSError as exc:
        raise ValueError('PROJECT_ROOT_OFFLINE') from exc
    claim = claims / (hashlib.sha256(unicodedata.normalize('NFC', name).upper().encode('utf-8')).hexdigest() + '.json')
    if claim.exists() or any(_available(root) and (root / name).exists() for root in roots.values()):
        raise FileExistsError('PROJECT_EXISTS')
    root = roots[root_id]
    directory = root / name
    try:
        with claim.open('x', encoding='utf-8') as handle:
            json.dump({'name': name, 'rootId': root_id, 'directory': name}, handle, ensure_ascii=False)
            handle.flush()
            os.fsync(handle.fileno())
    except FileExistsError as exc:
        raise FileExistsError('PROJECT_EXISTS') from exc
    try:
        directory.mkdir()
        (directory / '发布').mkdir()
    except FileExistsError as exc:
        claim.unlink(missing_ok=True)
        raise FileExistsError('PROJECT_EXISTS') from exc
    except Exception:
        if directory.is_dir() and not any(directory.iterdir()):
            directory.rmdir()
        claim.unlink(missing_ok=True)
        raise
    return {'rootId': root_id, 'projectDir': str(directory), 'publishDir': str(directory / '发布'),
            'binding': {'rootId': root_id, 'directory': name}}


def inspect_binding(config, binding):
    roots = _roots(config)
    if not isinstance(binding, dict) or binding.get('rootId') not in roots:
        raise ValueError('PROJECT_BINDING_INVALID')
    name = _name(binding.get('directory'))
    root = roots[binding['rootId']]
    if not _available(root) or not (root / name).is_dir():
        raise ValueError('PROJECT_ROOT_OFFLINE')
    if (root / name).is_symlink() or (root / name).resolve().parent != root.resolve():
        raise ValueError('PROJECT_BINDING_INVALID')
    return {'rootId': binding['rootId'], 'projectDir': str(root / name),
            'publishDir': str(root / name / '发布'), 'binding': {'rootId': binding['rootId'], 'directory': name}}


def _load_config_json(path: Path):
    import importlib.util
    for p in Path(__file__).resolve().parents:
        mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
        if mod_path.is_file():
            spec = importlib.util.spec_from_file_location('_dao_paths_proj', mod_path)
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                cfg, _ = mod.load_config(path)
                return cfg
    return json.loads(path.read_text(encoding='utf-8-sig'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', type=Path, required=True, help='External machine configuration JSON')
    sub = parser.add_subparsers(dest='action', required=True)
    sub.add_parser('create').add_argument('--name', required=True)
    sub.add_parser('inspect').add_argument('--binding', type=Path, required=True)
    args = parser.parse_args()
    config = _load_config_json(args.config)
    try:
        result = create_project(config, args.name) if args.action == 'create' else inspect_binding(
            config, json.loads(args.binding.read_text(encoding='utf-8-sig')))
    except (ValueError, FileExistsError) as exc:
        parser.exit(2, str(exc) + '\n')
    print(json.dumps(result, ensure_ascii=False))


if __name__ == '__main__':
    main()
