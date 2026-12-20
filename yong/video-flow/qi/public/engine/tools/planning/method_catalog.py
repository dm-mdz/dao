"""Read active public/limited methods; private may hold values, not methods."""
import json
import hashlib
import re
import stat
import subprocess
from datetime import datetime
from pathlib import Path, PureWindowsPath

METHOD_LIMIT = 4 * 1024 * 1024


def relative_method_path(raw):
    if (not isinstance(raw, str) or not raw or '\\' in raw or ':' in raw or
            Path(raw).is_absolute() or PureWindowsPath(raw).drive or
            any(p in ('', '.', '..') for p in raw.split('/'))):
        raise ValueError('method: safe relative path required')
    return raw


def _bounded_file(root, relative):
    path = Path(root) / relative_method_path(relative)
    for part in [path, *path.parents]:
        if part.exists() or part.is_symlink():
            info = part.lstat()
            if part.is_symlink() or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                raise ValueError('method: linked paths are not permitted')
    if not path.resolve().is_relative_to(Path(root).resolve()) or not path.is_file():
        raise ValueError('method: readable body within its declared root required')
    if path.stat().st_size > METHOD_LIMIT:
        raise ValueError('method: body exceeds the small method snapshot limit')
    return path.read_bytes()


def _git_body(root, commit, relative):
    if not isinstance(commit, str) or not re.fullmatch(r'[0-9a-f]{40}|[0-9a-f]{64}', commit):
        raise ValueError('method: exact Git commit required; branches and tags are mutable')
    relative_method_path(relative)
    def git(*args):
        run = subprocess.run(['git', '--no-replace-objects', '-c', 'safe.directory=' + root.as_posix(),
                              '-C', str(root), *args], capture_output=True, timeout=15,
                             creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if run.returncode:
            raise ValueError('method: exact adopted Git content unavailable; provide its project snapshot')
        return run.stdout
    if Path(git('rev-parse', '--show-toplevel').decode('utf-8').strip()).resolve() != root:
        raise ValueError('method: Git repository identity does not match the installed framework')
    if git('cat-file', '-t', commit).strip() != b'commit':
        raise ValueError('method: Git identity must name a commit')
    tree = git('ls-tree', '-z', commit, '--', relative)
    if not tree or tree.split(b' ', 1)[0] not in (b'100644', b'100755'):
        raise ValueError('method: historical body must be a regular file, not a link')
    obj = commit + ':' + relative
    if int(git('cat-file', '-s', obj)) > METHOD_LIMIT:
        raise ValueError('method: historical body exceeds the small method snapshot limit')
    if git('cat-file', '-t', obj).strip() != b'blob':
        raise ValueError('method: historical body is not a file')
    return git('cat-file', 'blob', obj)


def _route(methods, entry):
    by_path = {e['path']: e for e in methods}
    chain, locator = [], None
    while True:
        if entry['path'] in {e['path'] for e in chain}:
            raise ValueError('method: canonical route cycle')
        chain.append(entry)
        target = entry.get('canonical_method')
        if target is None: return chain, locator
        if not isinstance(target, str): raise ValueError('method: invalid canonical route')
        path, _, locator = target.partition('#')
        relative_method_path(path)
        entry = by_path.get(path)
        if entry is None: raise ValueError('method: canonical route target is not registered')


def _check_installed(root, chain):
    for entry in chain:
        if hashlib.sha256(_bounded_file(root, entry['path'])).hexdigest() != entry.get('sha256'):
            raise ValueError('method: current installation differs from its registered fingerprint')


def resolve_method(root, source):
    """Return adoption fields for an ID/path, preserving an alias as entry provenance."""
    root = Path(root).resolve(); methods, _ = load_methods(root)
    entry = next((e for e in methods if source in (e['id'], e['path'], *e.get('legacy_paths', []))), None)
    if entry is None: raise ValueError('method: registered method ID or source path required')
    chain, locator = _route(methods, entry); _check_installed(root, chain)
    body = chain[-1]
    resolved = {'source': body['path'], 'source_sha256': body['sha256'], 'catalog_id': body['id']}
    if locator: resolved['locator'] = locator
    if len(chain) > 1: resolved.update(entry_source=entry['path'], entry_id=entry['id'])
    return resolved


def validate_adopted_methods(root, selected, episode_root=None):
    """Validate installation first, then exact project-adopted content, never hash history alone."""
    root = Path(root).resolve()
    methods, unavailable = load_methods(root)
    entries = {path: e for e in methods for path in (e['path'], *e.get('legacy_paths', []))}
    results = []
    for item in selected:
        relative = relative_method_path(item.get('source'))
        entry = entries.get(relative)
        if entry is None:
            raise ValueError('method: stale/unpinned method definition; current registration missing')
        chain, locator = _route(methods, entry); _check_installed(root, chain)
        current = entry['sha256']
        provenance = None
        if item.get('entry_source') is not None:
            entry_path = relative_method_path(item['entry_source']); original = entries.get(entry_path)
            optional = any(entry_path.startswith('shu/' + tier + '/') for tier in unavailable)
            if original is None and optional and isinstance(item.get('entry_id'), str) and item['entry_id'].strip():
                provenance = {'entry_source': entry_path, 'entry_id': item['entry_id'], 'entry_status': 'optional_unavailable'}
            else:
                if original is None or original['id'] != item.get('entry_id'):
                    raise ValueError('method: entry identity is not registered')
                entry_chain, _ = _route(methods, original); _check_installed(root, entry_chain)
                if entry_chain[-1]['path'] != entry['path']:
                    raise ValueError('method: entry canonical source does not match adopted body')
                provenance = {'entry_source': entry_path, 'entry_id': original['id'], 'entry_status': 'verified',
                              'current_entry_source': original['path']}
        adopted = item.get('source_sha256')
        if not isinstance(adopted, str) or not re.fullmatch('[0-9a-f]{64}', adopted):
            raise ValueError('method: adopted fingerprint required')
        version = item.get('source_version')
        result = {'id': item.get('id'), 'source': relative, 'adopted_sha256': adopted,
                  'current_sha256': current, 'status': 'current' if adopted == current else 'adopted_older'}
        if provenance: result.update(provenance)
        if len(chain) > 1:
            result['current_method'] = {'source': chain[-1]['path'], 'sha256': chain[-1]['sha256']}
            if adopted == current:
                raise ValueError('method: compatibility route is not a method body; resolve canonical_method before adoption')
        if adopted == current and version is None:
            results.append(result); continue
        if not isinstance(version, dict):
            raise ValueError('method: stale/unpinned method definition; exact adopted body required')
        if version.get('kind') == 'git':
            body = _git_body(root, version.get('commit'), relative)
            tier = relative.split('/')[1]
            raw_index = _git_body(root, version['commit'], 'shu/' + tier + '/methods/index.json')
            historical = json.loads(raw_index.decode('utf-8-sig'))
            if not isinstance(historical, dict) or historical.get('schema_version') != 1 or historical.get('tier') != tier:
                raise ValueError('method: historical registration invalid')
            matches = [e for e in historical.get('entries', []) if isinstance(e, dict) and e.get('path') == relative]
            if len(matches) != 1 or matches[0].get('sha256') != adopted or matches[0].get('id') != entry['id']:
                raise ValueError('method: historical method identity/fingerprint mismatch')
            if matches[0].get('canonical_method'):
                raise ValueError('method: historical route is not a method body; adopt its canonical source')
        elif version.get('kind') == 'snapshot':
            if episode_root is None or not isinstance(version.get('reason'), str) or not version['reason'].strip():
                raise ValueError('method: project root and snapshot adoption reason required')
            try:
                captured = datetime.fromisoformat(version.get('captured_at', ''))
                if captured.tzinfo is None: raise ValueError()
            except (ValueError, TypeError):
                raise ValueError('method: snapshot capture time with timezone required') from None
            body = _bounded_file(Path(episode_root), version.get('path'))
        else:
            raise ValueError('method: exact Git content or explicit project snapshot required')
        if hashlib.sha256(body).hexdigest() != adopted:
            raise ValueError('method: adopted body fingerprint mismatch')
        result['source_version'] = version.copy()
        results.append(result)
    return results


def load_methods(root):
    root = Path(root).resolve()
    entries, ids, paths, unavailable = [], set(), set(), []
    for tier in ('public', 'protected', 'private'):
        folder = root / 'shu' / tier
        index = folder / 'methods/index.json'
        if not index.resolve().is_relative_to(folder):
            raise ValueError('Method index escapes its tier')
        if not index.is_file() and tier != 'public':
            unavailable.append(tier)
            continue
        document = json.loads(index.read_text(encoding='utf-8-sig'))
        if not isinstance(document, dict) or document.get('schema_version') != 1 or document.get('tier') != tier or not isinstance(document.get('entries'), list):
            raise ValueError('Invalid method index')
        if tier == 'private' and document['entries']:
            raise ValueError('Classification error: private stores actual configuration, not method definitions')
        for item in document['entries']:
            if not isinstance(item, dict):
                raise ValueError('Invalid method entry')
            ident, raw = item.get('id'), item.get('path')
            if not isinstance(ident, str) or not ident or ident in ids:
                raise ValueError('Missing or duplicate method ID')
            if (not isinstance(raw, str) or not raw or Path(raw).is_absolute() or
                    PureWindowsPath(raw).drive or '..' in Path(raw.replace('\\', '/')).parts):
                raise ValueError('Invalid method path')
            path = (root / raw).resolve()
            if not path.is_relative_to(folder) or raw in paths:
                raise ValueError('Method path escapes its tier or is duplicated')
            aliases = item.get('legacy_paths', [])
            if not isinstance(aliases, list):
                raise ValueError('Method legacy paths must be an array')
            claimed = [raw]
            for alias in aliases:
                relative_method_path(alias)
                parts = alias.split('/')
                if len(parts) < 4 or parts[0] != 'shu' or parts[1] not in ('public', 'protected'):
                    raise ValueError('Method legacy path must identify a public or protected definition')
                claimed.append(alias)
            if len(set(claimed)) != len(claimed) or any(p in paths for p in claimed):
                raise ValueError('Method path or legacy alias is duplicated')
            ids.add(ident)
            paths.update(claimed)
            entries.append(item)
    return entries, unavailable


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description='Resolve a registered method or compatibility entry without changing project facts.')
    parser.add_argument('command', choices=['resolve'])
    parser.add_argument('source', help='Registered method ID or repository-relative path')
    parser.add_argument('--root', type=Path, default=Path(__file__).resolve().parents[5])
    args = parser.parse_args()
    try:
        print(json.dumps(resolve_method(args.root, args.source), ensure_ascii=False))
    except (ValueError, OSError, TypeError, KeyError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)}, ensure_ascii=False)); raise SystemExit(1)
