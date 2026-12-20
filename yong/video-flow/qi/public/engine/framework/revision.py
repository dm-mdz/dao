"""Read-only verification of actual assets and recorded build dependencies."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def asset_path(root, value):
    root = Path(root).resolve()
    if not isinstance(value, str) or Path(value).is_absolute():
        raise ValueError('Asset paths must be project-relative')
    path = (root / value).resolve()
    if not path.is_relative_to(root):
        raise ValueError('Asset escapes project root')
    return path


def index(document):
    if not isinstance(document, dict): raise ValueError('Asset manifest object required')
    if document.get('schema') != 'revision-assets/1':
        raise ValueError('Unsupported revision schema')
    items = document.get('assets')
    if not isinstance(items, list) or not items:
        raise ValueError('Assets required')
    result = {}
    for item in items:
        if not isinstance(item, dict): raise ValueError('Asset object required')
        key = item.get('id')
        if not isinstance(key, str) or not key or key in result:
            raise ValueError('Unique non-empty asset IDs required')
        if not re.fullmatch('[0-9a-f]{64}', str(item.get('sha256', ''))):
            raise ValueError('Asset SHA256 required: ' + key)
        if not isinstance(item.get('inputs'), dict):
            raise ValueError('Recorded input hashes required: ' + key)
        result[key] = item
    if document.get('output') not in result:
        raise ValueError('Output asset missing')
    visiting, done = set(), set()

    def visit(key):
        if key in visiting: raise ValueError('Dependency cycle')
        if key in done: return
        visiting.add(key)
        for parent, digest in result[key]['inputs'].items():
            if parent not in result: raise ValueError('Unknown input: ' + parent)
            if not re.fullmatch('[0-9a-f]{64}', str(digest)):
                raise ValueError('Invalid input hash')
            visit(parent)
        visiting.remove(key); done.add(key)
    for key in result: visit(key)
    return result


def descendants(items, changed):
    stale = set(changed)
    while True:
        added = {key for key, item in items.items() if set(item['inputs']) & stale}
        if added <= stale: return sorted(stale)
        stale |= added


def verify(document, root):
    items = index(document); issues = []; changed = set()
    for key, item in items.items():
        path = asset_path(root, item['path'])
        if not path.is_file() or sha(path) != item['sha256']:
            issues.append({'asset': key, 'reason': 'file_missing_or_changed'}); changed.add(key)
        for parent, digest in item['inputs'].items():
            if digest != items[parent]['sha256']:
                issues.append({'asset': key, 'input': parent, 'reason': 'stale_build_input'}); changed.add(key)
    return {'schema': 'revision-check/1', 'ok': not issues, 'issues': issues,
            'stale': descendants(items, changed), 'output': document['output'], 'assets': items,
            'human_acceptance': 'not_inferred',
            'limit': 'Verifies files and recorded dependencies, not truthful production or subjective quality'}


def impact(previous, current):
    old, new = index(previous), index(current)
    changed = {key for key in old.keys() | new.keys()
               if key not in old or key not in new or
               (old[key]['sha256'], old[key]['inputs']) != (new[key]['sha256'], new[key]['inputs'])}
    # Include old edges too: removing a dependency must invalidate its former consumer.
    merged = {key: {'inputs': {**old.get(key, {}).get('inputs', {}), **new.get(key, {}).get('inputs', {})}}
              for key in old.keys() | new.keys()}
    return descendants(merged, changed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['verify', 'compare'])
    parser.add_argument('manifest', type=Path)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--previous', type=Path)
    args = parser.parse_args()
    try:
        document = json.loads(args.manifest.read_text(encoding='utf-8-sig'))
        report = verify(document, args.root)
        report['manifest_sha256'] = sha(args.manifest)
        if args.command == 'compare':
            if args.previous is None: raise ValueError('--previous required')
            report['affected'] = impact(json.loads(args.previous.read_text(encoding='utf-8-sig')), document)
        print(json.dumps(report, ensure_ascii=False))
        return 0 if report['ok'] else 1
    except (ValueError, KeyError, TypeError, OSError) as error:
        print(json.dumps({'ok': False, 'error': str(error)}, ensure_ascii=False)); return 1


if __name__ == '__main__': raise SystemExit(main())
