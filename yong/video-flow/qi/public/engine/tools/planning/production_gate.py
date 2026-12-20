"""Default full-production handoff: derive / check / deliver, using public file APIs."""
import argparse
import hashlib
import json
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

from production_contract import adopted, canonical_hash, derive, load_profile, require, structure, validate
from review_bundle import validate as validate_review
from method_catalog import validate_adopted_methods
from anchor_clock import resolve_plan, rebind_report

REPO = Path(__file__).resolve().parents[5]


def read(path):
    return json.loads(path.read_text(encoding='utf-8-sig'))


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def no_links(path):
    for part in [path, *path.parents]:
        if part.exists() or part.is_symlink():
            info = part.lstat()
            require(not part.is_symlink() and not (getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT),
                    'path: symlink/reparse point not permitted')


def inside(path, root):
    path = path.absolute()
    no_links(path)
    require(path.resolve().is_relative_to(root), 'path: must stay within episode root')
    return path


def methods_current(contract, episode_root=None):
    return validate_adopted_methods(REPO, contract.get('methods', []), episode_root)


def verified(args):
    command = [sys.executable, '-B', '-X', 'utf8', str(REPO / 'qi/public/engine/framework/revision.py'),
               'verify', str(args.assets), '--root', str(args.root)]
    checked = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', timeout=120)
    require(checked.returncode == 0, 'assets: public dependency check failed; run qi/public/engine/framework/revision.py verify for details')
    report = json.loads(checked.stdout)
    require(report['ok'], 'assets: dependency check failed')
    # Additional strict file-boundary check; do not write/read linked episode paths.
    for a in report['assets'].values():
        inside(args.root / a['path'], args.root)
    for key, path in [('production_plan', args.contract), ('review_plan', args.plan),
                      ('receipt', args.receipt), ('review_source', args.reviews)]:
        require(report['assets'].get(key, {}).get('sha256') == sha(path), 'assets: input not bound as ' + key)
    return report


def ancestors(assets, key):
    found = set()
    def visit(k):
        for parent in assets[k]['inputs']:
            if parent not in found:
                found.add(parent); visit(parent)
    visit(key)
    return found


def check(args, contract, plan):
    alignment_path = getattr(args, 'alignment', None)
    alignment = read(alignment_path) if alignment_path is not None else None
    plan = resolve_plan(plan, alignment)
    if 'resolved_alignment_sha256' in plan:
        require(read(args.plan) == plan, 'clock: derive and register --resolved-plan-output before check/deliver; source or alignment changed')
    settings = plan.get('production')
    require(isinstance(settings, dict), 'contract: linked review plan must bind production contract/receipt/reviews')
    for key in ('contract', 'receipt', 'reviews'):
        require(isinstance(settings.get(key), str) and not Path(settings[key]).is_absolute()
                and (args.root / settings[key]).resolve() == getattr(args, key).resolve(),
                'contract: linked review production binding mismatch')
    report = verified(args)
    assets, output = report['assets'], report['output']
    if alignment is not None:
        aid = contract.get('alignment_asset_id')
        require(aid in assets and assets[aid]['sha256'] == sha(alignment_path), 'assets: alignment must be version-bound')
        require(aid in ancestors(assets, 'schedule'), 'assets: schedule must depend on alignment')
        require(any(assets[parent]['sha256'] == alignment['audio_sha256'] for parent in ancestors(assets, aid)),
                'assets: alignment must depend on its exact audio asset')
    validate_review(plan, set(assets))
    adopted_methods = methods_current(contract, args.root)
    receipt = read(args.receipt)
    reviews = read(args.reviews)
    require(reviews.get('schema') == 'production-review-source/1', 'review: normalized source snapshot required')
    require(isinstance(reviews.get('source_assets'), list) and reviews['source_assets'], 'review: original snapshot or explicit no-comments evidence required')
    require(all(a in assets for a in reviews['source_assets']), 'review: unverified source snapshot')
    profile = load_profile(contract.get('profile'), getattr(args, 'profile_path', None))
    result = validate(contract, plan, assets, output, receipt, reviews['items'], profile=profile, alignment=alignment)
    result['profile'] = contract['profile']
    result['adopted_methods'] = adopted_methods
    result['profile_sha256'] = canonical_hash(profile) if profile is not None else None
    dependencies = ancestors(assets, output)
    require('schedule' in dependencies and receipt['timeline_asset'] in dependencies,
            'receipt: output must depend on event schedule and actual native timeline')
    require('schedule' in assets, 'clock: verified schedule missing')
    require(read(args.root / assets['schedule']['path']) == derive(contract, plan, alignment), 'clock: schedule file out of date')
    for step in contract['steps']:
        if adopted(step) and step['stage'] in ('narration', 'music', 'visual', 'sound', 'mix'):
            require(set(step['outputs']) & dependencies, 'step: completed output not consumed by delivered film ' + step['id'])
    for role, decision in contract.get('media', {}).items():
        require(set(decision['asset_ids']) <= dependencies, 'media: actual audio must be consumed by delivered film ' + role)
    result['manifest_sha256'] = report['manifest_sha256']
    result['contract_sha256'] = sha(args.contract)
    result['review_source_sha256'] = sha(args.reviews)
    return result


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + '\n', encoding='utf-8')


def deliver(args, contract, plan, result):
    require(args.output is not None, '--output required')
    target = inside(args.output, args.root)
    require(not target.exists(), 'output: use a new handoff directory; existing deliveries are never overwritten')
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.production-gate-', dir=target.parent) as folder:
        staging = Path(folder) / 'bundle'
        command = [sys.executable, '-B', '-X', 'utf8', str(REPO / 'qi/public/engine/tools/planning/review_bundle.py'),
                   str(args.plan), '--root', str(args.root), '--assets', str(args.assets), '--output', str(staging)]
        if args.profile_path is not None:
            command += ['--profile-path', str(args.profile_path)]
        if getattr(args, 'alignment', None) is not None:
            command += ['--alignment', str(args.alignment)]
        run = subprocess.run(command, capture_output=True, text=True, encoding='utf-8', timeout=120)
        require(run.returncode == 0, 'handoff: linked-review bundle failed')
        # Recheck fingerprints immediately before publishing the bundle: a parallel
        # task may have changed the contract, actual files or review plan meanwhile.
        require(check(args, read(args.contract), read(args.plan)) == result, 'handoff: concurrent production change; retry from current files')
        handoff_path = staging / 'review-handoff.json'
        handoff = read(handoff_path)
        handoff['acceptance'] = {'status': 'pending', 'scope': ''}
        handoff['checks'].append('制作事件、固定结构、执行依赖与评审闭环门禁通过；观听不由门禁推断')
        from production_record import write_record, freeze_record
        import os
        record = write_record(args.root, contract, plan, result, args.contract, args.plan)
        handoff['process_record'] = Path(os.path.relpath(record, target)).as_posix()
        handoff['process_record_sha256'] = sha(record)
        frozen = freeze_record(args.root, record)
        handoff['process_record_snapshot'] = Path(os.path.relpath(frozen, target)).as_posix()
        handoff['process_review_html'] = Path(os.path.relpath(record.with_suffix('.html'), target)).as_posix()
        handoff['process_review_html_snapshot'] = Path(os.path.relpath(frozen.with_suffix('.html'), target)).as_posix()
        handoff['production_gate'] = {'status': 'passed', 'report': 'production-gate.json',
                                      'pending_checks': result['pending_checks'], 'pending_reviews': result['pending_reviews']}
        source = {r['id']: r for r in read(args.reviews)['items']}
        for rid in result['pending_reviews']:
            r = source[rid]
            handoff['focus'].append({'start': r['start_frame'] / plan['fps'], 'end': r['end_frame'] / plan['fps'],
                                     'label': rid + ' ' + r.get('description', '待用户确认')})
        for c in contract['checks']:
            if c['status'] == 'pending':
                handoff['focus'].append({'start': c['start_frame'] / plan['fps'], 'end': c['end_frame'] / plan['fps'],
                                         'label': c['id'] + ' ' + c['note']})
        write_json(handoff_path, handoff)
        linked = read(staging / 'linked-review.json')
        linked['human_acceptance'] = {'status': 'pending', 'scope': ''}
        write_json(staging / 'linked-review.json', linked)
        write_json(staging / 'production-gate.json', result)
        # Windows rename will not replace an existing directory. On POSIX use the
        # final existence guard too; writers must use distinct run directories.
        require(not target.exists(), 'output: concurrent handoff collision')
        staging.rename(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['derive', 'check', 'deliver', 'rebind-report', 'preview'])
    parser.add_argument('--contract', type=Path, required=True)
    parser.add_argument('--plan', type=Path, required=True)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--alignment', type=Path, help='Audio and script version-bound voice-alignment/1')
    parser.add_argument('--previous-clock', type=Path, help='Prior derived clock for rebind-report')
    parser.add_argument('--resolved-plan-output', type=Path, help='New external resolved review plan; register it before check/deliver')
    parser.add_argument('--profile-path', type=Path, help='Optional explicit profile JSON; a selected non-generic profile defaults to its private configuration')
    for key in ('assets', 'receipt', 'reviews', 'output'):
        parser.add_argument('--' + key, type=Path)
    parser.add_argument('--services', type=Path, help='Read-only service capability snapshot')
    parser.add_argument('--prices', type=Path, help='Optional private dated price table')
    args = parser.parse_args()
    try:
        no_links(args.root.absolute())
        args.root = args.root.resolve()
        require(args.root.is_dir() and not args.root.is_relative_to(REPO), 'root: use an existing external episode directory')
        for key in ('contract', 'plan', 'assets', 'receipt', 'reviews', 'output', 'alignment', 'previous_clock', 'resolved_plan_output'):
            path = getattr(args, key)
            if path is not None: setattr(args, key, inside(path, args.root))
        contract, plan = read(args.contract), read(args.plan)
        require(isinstance(contract, dict) and isinstance(plan, dict), 'contract: JSON objects required')
        alignment = read(args.alignment) if args.alignment is not None else None
        plan = resolve_plan(plan, alignment)
        profile = load_profile(contract.get('profile'), args.profile_path)
        structure(contract, plan, profile=profile)
        if args.command == 'preview':
            from preview import preview
            require(args.assets is not None, '--assets required for preview')
            result = preview(contract, read(args.assets), args.root, read(args.services) if args.services else None, read(args.prices) if args.prices else None)
        elif args.command in ('derive', 'rebind-report'):
            require(args.output is not None and not args.output.exists(), 'output: new clock file required')
            clock = derive(contract, plan, alignment)
            if args.command == 'rebind-report':
                require(args.previous_clock is not None, '--previous-clock required')
                clock = rebind_report(read(args.previous_clock), clock)
            if args.resolved_plan_output is not None:
                require(not args.resolved_plan_output.exists(), 'output: resolved plan must be a new file')
                args.resolved_plan_output.parent.mkdir(parents=True, exist_ok=True)
                with args.resolved_plan_output.open('x', encoding='utf-8') as stream:
                    json.dump(plan, stream, ensure_ascii=False, indent=2, allow_nan=False)
            args.output.parent.mkdir(parents=True, exist_ok=True)
            with args.output.open('x', encoding='utf-8') as stream:
                json.dump(clock, stream, ensure_ascii=False, indent=2, allow_nan=False)
            result = {'ok': True, 'schema': 'production-clock-created/1', 'clock_sha256': canonical_hash(clock),
                      'production_ready': False}
        else:
            require(all(getattr(args, key) is not None for key in ('assets', 'receipt', 'reviews')),
                    '--assets, --receipt and --reviews are required; no undocumented handoff')
            result = check(args, contract, plan)
            if args.command == 'deliver': deliver(args, contract, plan, result)
        print(json.dumps(result, ensure_ascii=False)); return 0
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)}, ensure_ascii=False)); return 1


if __name__ == '__main__': raise SystemExit(main())
