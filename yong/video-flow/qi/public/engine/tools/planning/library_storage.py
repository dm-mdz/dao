"""Create new, uniquely bound episodes in an explicitly configured media library.

Layout: <library_root>/视频制作库/<channel>/{共用素材,各期工程/<episode>}
and <library_root>/发布/<channel>/<episode>. Episode names are preserved verbatim.
No fallback, migration, existing-directory adoption, runtime service, or media
copy is performed. The root must already exist. Configuration may live in a
private checkout; it is data, not executable code.

New bindings use a stable libraryId, validated against
视频制作库/.library-identity.json, and resolve paths from this machine's config.
Version 1 bindings retain their strict original-root rule. Library identity is
an explicit filesystem identity, not proof that two copies cannot exist.

The episode directory is an exclusive mkdir claim. A durable binding is written
only after all required directories exist. A failed/interrupted create leaves
its directories for explicit inspection; create never reuses or deletes them.
Links and Windows reparse points are rejected throughout the layout, including
root ancestors. This is for cooperative local/shared filesystems with atomic
mkdir, not a sandbox against a hostile process replacing ancestors mid-write.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import stat
import time
import uuid
from pathlib import Path, PurePosixPath

_boundary_spec = importlib.util.spec_from_file_location(
    'library_source_boundary', Path(__file__).resolve().parents[2] / 'source_boundary.py')
_boundary = importlib.util.module_from_spec(_boundary_spec)
_boundary_spec.loader.exec_module(_boundary)


BINDING_FILENAME = '.library-binding.json'
IDENTITY_FILENAME = '.library-identity.json'
LAYOUT = 'video-library-v1'
_DEVICE = re.compile(r'^(?:con|prn|aux|nul|com[0-9¹²³]|lpt[0-9¹²³])(?:\..*)?$', re.I)
_BINDING_KEYS = {'schemaVersion', 'layout', 'projectId', 'channel', 'episode'}


def _library_id(value):
    if not isinstance(value, str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]{0,127}', value):
        raise ValueError('LIBRARY_ID_INVALID')
    return value


def _configured_id(config):
    settings = config.get('library_storage', config) if isinstance(config, dict) else None
    if not isinstance(settings, dict) or 'library_id' not in settings:
        return None
    return _library_id(settings['library_id'])


def _name(value, label):
    if (not isinstance(value, str) or not value or len(value) > 100 or
            value != value.strip() or value.startswith('.') or value.endswith('.') or
            any(char in value for char in '/\\:\0<>|?*"') or _DEVICE.fullmatch(value) or
            any(ord(char) < 32 or ord(char) == 127 for char in value)):
        raise ValueError('LIBRARY_' + label.upper() + '_INVALID')
    return value


def _plain_stat(path):
    """lstat, not exists(): a dangling link must also fail closed."""
    info = path.lstat()
    if (stat.S_ISLNK(info.st_mode) or
            getattr(info, 'st_file_attributes', 0) & getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400)):
        raise ValueError('LIBRARY_PATH_UNSAFE')
    return info


def _load_config_json(path: Path):
    import importlib.util
    for p in Path(__file__).resolve().parents:
        mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
        if mod_path.is_file():
            spec = importlib.util.spec_from_file_location('_dao_paths_lib', mod_path)
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                cfg, _ = mod.load_config(path)
                return cfg
    return json.loads(path.read_text(encoding='utf-8-sig'))


def _root(config):
    if not isinstance(config, dict):
        raise ValueError('LIBRARY_ROOT_INVALID')
    # Accept a standalone config or a section in a larger machine config.
    settings = config.get('library_storage', config)
    value = settings.get('library_root') if isinstance(settings, dict) else None
    if isinstance(value, str) and '${' in value:
        import importlib.util
        for p in Path(__file__).resolve().parents:
            mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
            if mod_path.is_file():
                spec = importlib.util.spec_from_file_location('_dao_paths_lib_inline', mod_path)
                if spec and spec.loader:
                    mod = importlib.util.module_from_spec(spec)
                    spec.loader.exec_module(mod)
                    vs = mod.build_vars(local_vars=config.get('vars') if isinstance(config.get('vars'), dict) else None, repo_root=p)
                    value = mod.expand_str(value, vs)
                break
    if not isinstance(value, str) or not value or '\0' in value:
        raise ValueError('LIBRARY_ROOT_INVALID')
    root = Path(value)
    if not root.is_absolute() or '..' in root.parts:
        raise ValueError('LIBRARY_ROOT_INVALID')
    try:
        # Check ancestors too: resolve() alone would silently approve an alias.
        for path in reversed((root, *root.parents)):
            if not stat.S_ISDIR(_plain_stat(path).st_mode):
                raise ValueError('LIBRARY_ROOT_OFFLINE')
        return _boundary.require_external(root.resolve(strict=True), 'LIBRARY_SOURCE_OVERLAP')
    except OSError as exc:
        raise ValueError('LIBRARY_ROOT_OFFLINE') from exc


def _safe_path(root, path, kind='any'):
    """Check each existing component; return False for a missing component."""
    try:
        parts = path.relative_to(root).parts
    except ValueError as exc:
        raise ValueError('LIBRARY_PATH_UNSAFE') from exc
    current = root
    for index in range(len(parts) + 1):
        try:
            info = _plain_stat(current)
        except FileNotFoundError:
            if index == 0:
                raise ValueError('LIBRARY_ROOT_OFFLINE') from None
            return False
        is_last = index == len(parts)
        if not is_last or kind == 'dir':
            if not stat.S_ISDIR(info.st_mode):
                raise ValueError('LIBRARY_PATH_UNSAFE')
        elif kind == 'file' and not stat.S_ISREG(info.st_mode):
            raise ValueError('LIBRARY_PATH_UNSAFE')
        if not is_last:
            current /= parts[index]
    return True


def _paths(root, channel, episode):
    channel = _name(channel, 'channel')
    episode = _name(episode, 'episode')
    projects = root / '视频制作库' / channel / '各期工程'
    return {
        'projectDir': projects / episode,
        'publishDir': root / '发布' / channel / episode,
        'sharedAssetsDir': projects.parent / '共用素材',
        'bindingFile': projects / episode / BINDING_FILENAME,
    }


def _ensure_directory(root, directory):
    """Shared parents may be created concurrently; episode leaves may not."""
    current = root
    for part in directory.relative_to(root).parts:
        current /= part
        if not _safe_path(root, current, 'dir'):
            try:
                current.mkdir()
            except FileExistsError:
                pass  # Another creator may have made this shared parent.
            if not _safe_path(root, current, 'dir'):
                raise ValueError('LIBRARY_LAYOUT_INCOMPLETE')


def _write_json_exclusive(path, value):
    with path.open('x', encoding='utf-8') as handle:
        json.dump(value, handle, ensure_ascii=False, indent=2)
        handle.write('\n')
        handle.flush()
        os.fsync(handle.fileno())


def _read_identity(root, wait_for_creator=False):
    path = root / '视频制作库' / IDENTITY_FILENAME
    # Concurrent first creators can observe the exclusive file before its
    # writer has flushed. Only create waits briefly; inspect never repairs it.
    for attempt in range(25 if wait_for_creator else 1):
        if not _safe_path(root, path, 'file'):
            raise ValueError('LIBRARY_IDENTITY_MISSING')
        try:
            identity = json.loads(path.read_text(encoding='utf-8-sig'))
            break
        except (ValueError, UnicodeError) as exc:
            if wait_for_creator and attempt < 24:
                time.sleep(0.02)
                continue
            raise ValueError('LIBRARY_IDENTITY_INVALID') from exc
    if (not isinstance(identity, dict) or set(identity) != {'schemaVersion', 'libraryId'} or
            type(identity.get('schemaVersion')) is not int or identity['schemaVersion'] != 1):
        raise ValueError('LIBRARY_IDENTITY_INVALID')
    try:
        return _library_id(identity['libraryId'])
    except ValueError as exc:
        raise ValueError('LIBRARY_IDENTITY_INVALID') from exc


def _ensure_identity(root, configured_id):
    path = root / '视频制作库' / IDENTITY_FILENAME
    if not _safe_path(root, path, 'file'):
        _ensure_directory(root, path.parent)
        try:
            _write_json_exclusive(path, {'schemaVersion': 1,
                                        'libraryId': configured_id or str(uuid.uuid4())})
        except FileExistsError:
            pass  # Another process owns creation; never replace its identity.
    actual_id = _read_identity(root, wait_for_creator=True)
    if configured_id is not None and actual_id != configured_id:
        raise ValueError('LIBRARY_IDENTITY_MISMATCH')
    return actual_id


def _check_identity(root, binding, configured_id):
    if binding['schemaVersion'] == 1 and configured_id is None:
        return  # Original v1 contract: exact absolute root, no identity file.
    actual_id = _read_identity(root)
    if ((configured_id is not None and actual_id != configured_id) or
            (binding['schemaVersion'] == 2 and actual_id != binding['libraryId'])):
        raise ValueError('LIBRARY_IDENTITY_MISMATCH')


def _validate_binding(binding, root, channel=None, episode=None):
    if (not isinstance(binding, dict) or
            type(binding.get('schemaVersion')) is not int or binding['schemaVersion'] not in (1, 2) or
            binding.get('layout') != LAYOUT):
        raise ValueError('LIBRARY_BINDING_INVALID')
    version = binding['schemaVersion']
    if set(binding) != _BINDING_KEYS | ({'libraryRoot'} if version == 1 else {'libraryId'}):
        raise ValueError('LIBRARY_BINDING_INVALID')
    try:
        project_id = binding['projectId']
        if not isinstance(project_id, str) or str(uuid.UUID(project_id)) != project_id:
            raise ValueError()
        _name(binding['channel'], 'channel')
        _name(binding['episode'], 'episode')
        if version == 1:
            if not isinstance(binding['libraryRoot'], str) or not Path(binding['libraryRoot']).is_absolute():
                raise ValueError()
        else:
            _library_id(binding['libraryId'])
    except (ValueError, AttributeError) as exc:
        raise ValueError('LIBRARY_BINDING_INVALID') from exc
    if version == 1 and Path(binding['libraryRoot']) != root:
        raise ValueError('LIBRARY_BINDING_MISMATCH')
    if ((channel is not None and binding['channel'] != channel) or
            (episode is not None and binding['episode'] != episode)):
        raise ValueError('LIBRARY_BINDING_INVALID')


def _result(paths, binding):
    return {'projectId': binding['projectId'], **{key: str(path) for key, path in paths.items()},
            'binding': dict(binding)}


def _inspect(root, channel, episode, configured_id=None):
    paths = _paths(root, channel, episode)
    if not _safe_path(root, paths['bindingFile'], 'file'):
        raise ValueError('LIBRARY_BINDING_MISSING')
    try:
        binding = json.loads(paths['bindingFile'].read_text(encoding='utf-8-sig'))
    except (ValueError, UnicodeError) as exc:
        raise ValueError('LIBRARY_BINDING_INVALID') from exc
    _validate_binding(binding, root, channel, episode)
    _check_identity(root, binding, configured_id)
    for key in ('projectDir', 'publishDir', 'sharedAssetsDir'):
        if not _safe_path(root, paths[key], 'dir'):
            raise ValueError('LIBRARY_LAYOUT_INCOMPLETE')
    return _result(paths, binding)


def create_project(config, channel, episode):
    """Create a NEW episode; any existing project/publish leaf is an error."""
    # Reject bad names even if the root is unavailable, without filesystem writes.
    channel, episode = _name(channel, 'channel'), _name(episode, 'episode')
    configured_id = _configured_id(config)
    root = _root(config)
    paths = _paths(root, channel, episode)
    for key in ('projectDir', 'publishDir'):
        if _safe_path(root, paths[key]):
            raise FileExistsError('PROJECT_EXISTS')
    _safe_path(root, paths['sharedAssetsDir'], 'dir')
    library_id = _ensure_identity(root, configured_id)
    for directory in (paths['projectDir'].parent, paths['publishDir'].parent,
                      paths['sharedAssetsDir']):
        _ensure_directory(root, directory)
    for key in ('projectDir', 'publishDir'):
        directory = paths[key]
        _safe_path(root, directory.parent, 'dir')
        try:
            directory.mkdir()  # Atomic exclusive claim, never exist_ok=True.
        except FileExistsError as exc:
            raise FileExistsError('PROJECT_EXISTS') from exc
        if not _safe_path(root, directory, 'dir'):
            raise ValueError('LIBRARY_LAYOUT_INCOMPLETE')
    binding = {'schemaVersion': 2, 'layout': LAYOUT, 'projectId': str(uuid.uuid4()),
               'libraryId': library_id, 'channel': channel, 'episode': episode}
    _safe_path(root, paths['bindingFile'])
    _write_json_exclusive(paths['bindingFile'], binding)
    return _inspect(root, channel, episode, configured_id)


def inspect_project(config, channel, episode):
    """Read and validate an existing binding. Never create or repair directories."""
    return _inspect(_root(config), channel, episode, _configured_id(config))


def inspect_binding(config, binding):
    """Resolve by library/project identity; v1 still requires its original root."""
    root = _root(config)
    configured_id = _configured_id(config)
    _validate_binding(binding, root)
    _check_identity(root, binding, configured_id)
    result = _inspect(root, binding['channel'], binding['episode'], configured_id)
    if result['binding'] != binding:
        raise ValueError('LIBRARY_BINDING_MISMATCH')
    return result


def resolve_asset_candidate(config, catalog, asset_id):
    """Verify one indexed original. Does not copy, adopt, or mutate a project."""
    if not isinstance(catalog, dict) or _configured_id(config) != catalog.get('libraryId'):
        raise ValueError('LIBRARY_ID_MISMATCH')
    rows = [x for x in catalog.get('sharedAssetCandidates', []) if isinstance(x, dict) and x.get('id') == asset_id]
    if len(rows) != 1:
        raise ValueError('ASSET_ID_INVALID')
    asset = rows[0]
    source = catalog.get('sharedAssetCandidateSource', {})
    projects = [x for x in catalog.get('entries', []) if isinstance(x, dict) and x.get('libraryProjectId') == source.get('libraryProjectId')]
    if len(projects) != 1 or not source.get('libraryProjectId'):
        raise ValueError('ASSET_PROJECT_INVALID')
    entry = projects[0]
    root = _root(config)
    project = inspect_project(config, entry.get('channel'), entry.get('episode'))
    relative = str(Path(project['projectDir']).relative_to(root)).replace('\\', '/')
    if project['projectId'] != source['libraryProjectId'] or source.get('projectRelative') != relative or entry.get('projectRelative') != relative:
        raise ValueError('ASSET_PROJECT_INVALID')
    raw = asset.get('assetRelative')
    if not isinstance(raw, str) or not raw or any(x in raw for x in ('\\', ':', '\0')):
        raise ValueError('ASSET_PATH_INVALID')
    path = PurePosixPath(raw)
    if path.is_absolute() or '..' in path.parts or path.as_posix() != raw:
        raise ValueError('ASSET_PATH_INVALID')
    file = Path(project['projectDir']).joinpath(*path.parts)
    if not _safe_path(root, file, 'file'):
        raise ValueError('ASSET_SOURCE_MISSING')
    expected = asset.get('sha256')
    if not isinstance(expected, str) or not re.fullmatch('[a-f0-9]{64}', expected):
        raise ValueError('ASSET_VERSION_INVALID')
    digest = hashlib.sha256()
    size = 0
    with file.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
            size += len(chunk)
    if digest.hexdigest() != expected or size != asset.get('bytes'):
        raise ValueError('ASSET_VERSION_MISMATCH')
    return {'assetId': asset_id, 'libraryId': catalog['libraryId'], 'sourceProjectId': project['projectId'],
            'path': str(file), 'relativePath': relative + '/' + raw, 'sha256': expected, 'bytes': size,
            'purpose': asset.get('purpose', ''), 'accepted': False, 'imported': False}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--config', type=Path, required=True,
                        help='JSON with library_root and optional library_id, directly or under library_storage')
    sub = parser.add_subparsers(dest='action', required=True)
    create = sub.add_parser('create', help='Create a new episode; refuses existing directories')
    create.add_argument('--channel', required=True)
    create.add_argument('--episode', required=True)
    inspect = sub.add_parser('inspect', help='Read a saved binding without filesystem changes')
    inspect.add_argument('--channel')
    inspect.add_argument('--episode')
    inspect.add_argument('--binding', type=Path, help='Saved binding JSON instead of channel and episode')
    asset = sub.add_parser('resolve-asset', help='Read-only verification of one indexed candidate original')
    asset.add_argument('--catalog', type=Path, required=True)
    asset.add_argument('--asset-id', required=True)
    args = parser.parse_args(argv)
    if args.action == 'inspect':
        if args.binding and (args.channel or args.episode):
            parser.error('--binding cannot be combined with --channel/--episode')
        if not args.binding and (not args.channel or not args.episode):
            parser.error('inspect requires --binding or both --channel and --episode')
    try:
        config = _load_config_json(args.config)
        if args.action == 'create':
            result = create_project(config, args.channel, args.episode)
        elif args.action == 'resolve-asset':
            result = resolve_asset_candidate(config, json.loads(args.catalog.read_text(encoding='utf-8-sig')), args.asset_id)
        elif args.binding:
            result = inspect_binding(config, json.loads(args.binding.read_text(encoding='utf-8-sig')))
        else:
            result = inspect_project(config, args.channel, args.episode)
    except (OSError, ValueError) as exc:
        parser.exit(2, str(exc) + '\n')
    # ASCII escaping keeps CLI output valid JSON under legacy Windows codepages.
    print(json.dumps(result, ensure_ascii=True))


if __name__ == '__main__':
    main()
