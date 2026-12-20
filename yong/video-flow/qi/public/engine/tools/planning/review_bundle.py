"""Derive linked review views from one verified, external production plan."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys


def require(condition, message):
    if not condition: raise ValueError(message)


def number(value):
    return type(value) in (int, float) and math.isfinite(value)


def interval(item, start, end, slack=0):
    require(all(number(item.get(k)) for k in ('start', 'end')), 'Finite times required')
    require(start - slack <= item['start'] < item['end'] <= end + slack, 'Invalid time range')


def unique(items):
    require(isinstance(items, list), 'List required')
    require(all(isinstance(p, dict) for p in items), 'Objects required')
    ids = [p.get('id') for p in items]
    require(all(isinstance(k, str) and k for k in ids) and len(ids) == len(set(ids)), 'Unique IDs required')
    return {p['id']: p for p in items}


def validate(plan, asset_ids):
    require(isinstance(plan, dict), 'Plan object required')
    require(plan.get('schema') == 'linked-review/1', 'Unsupported linked-review schema')
    duration, fps = plan['duration'], plan['fps']
    require(number(duration) and duration > 0 and number(fps) and 0 < fps <= 240, 'Invalid duration/fps')
    phrases = unique(plan['phrases']); scenes = unique(plan['scenes'])
    require(bool(scenes), 'Scenes required')
    previous_caption_end = 0
    for p in plan['phrases']:
        interval(p, 0, duration)
        require(isinstance(p['text'], str) and bool(p['text'].strip()), 'Phrase text required')
        require(p['audio_asset'] in asset_ids, 'Unknown audio asset')
        interval({'start': p['caption_start'], 'end': p['caption_end']}, 0, duration)
        require(p['caption_start'] >= previous_caption_end - 1e-6, 'Caption overlap/order')
        previous_caption_end = p['caption_end']
    cursor = 0; covered = set(); event_ids = set()
    for s in plan['scenes']:
        interval(s, 0, duration)
        require(abs(s['start'] - cursor) < 1e-6, 'Scene gaps or overlaps')
        cursor = s['end']
        require(isinstance(s['purpose'], str) and bool(s['purpose'].strip()), 'Scene purpose required')
        require(isinstance(s['transition'], str) and bool(s['transition'].strip()), 'Transition required')
        require(isinstance(s['check_items'], list) and bool(s['check_items']) and all(isinstance(c, str) and c.strip() for c in s['check_items']), 'Check items required')
        require(isinstance(s['phrase_ids'], list) and len(s['phrase_ids']) == len(set(s['phrase_ids'])), 'Unique scene phrase references required')
        for pid in s['phrase_ids']:
            require(pid in phrases, 'Unknown phrase reference')
            p = phrases[pid]
            require(p['start'] < s['end'] and p['end'] > s['start'], 'Phrase does not overlap scene')
            covered.add(pid)
        unique(s['actions'])
        for action in s['actions']:
            interval(action, s['start'], s['end'], 1 / fps)
            require(action['id'] not in event_ids, 'Action ID reused across scenes')
            event_ids.add(action['id'])
            require(isinstance(action['description'], str) and action['description'].strip(), 'Action description required')
    require(abs(cursor - duration) < 1e-6 and covered == set(phrases), 'Incomplete scene or phrase coverage')


def make_handoff(plan, fingerprint):
    handoff = plan.get('handoff', {})
    require(isinstance(handoff, dict), 'Handoff object required')
    summary, focus = handoff.get('summary', []), handoff.get('focus', [])
    require(isinstance(summary, list) and len(summary) <= 12 and all(isinstance(s, str) and s.strip() and len(s) <= 1200 for s in summary), 'Invalid summary')
    require(isinstance(focus, list) and len(focus) <= 30, 'Invalid focus list')
    for item in focus:
        require(isinstance(item, dict), 'Focus object required')
        require(number(item.get('start')) and number(item.get('end')) and 0 <= item['start'] <= item['end'] <= plan['duration'], 'Invalid focus range')
        require(isinstance(item.get('label'), str) and item['label'].strip() and len(item['label']) <= 1200, 'Focus label required')
    approval = handoff.get('acceptance', {'status': 'pending', 'scope': ''})
    require(isinstance(approval, dict) and approval.get('status') in ('pending', 'accepted') and isinstance(approval.get('scope'), str), 'Invalid acceptance')
    require(approval['status'] != 'accepted' or bool(approval['scope'].strip()) and len(approval['scope']) <= 1200, 'Acceptance scope required')
    return {'schema': 'review-handoff/1', 'fingerprint': fingerprint,
            'summary': handoff.get('summary', []), 'focus': handoff.get('focus', []),
            'checks': ['已核对实际文件与记录的依赖', '已核对句子、字幕、镜头、动作和衔接关系', '结构检查不替代听感与画面验收'],
            'acceptance': handoff.get('acceptance', {'status': 'pending', 'scope': ''})}


def markdown(plan, fingerprint):
    def safe(text): return str(text).replace('|', '／').replace('\n', ' ').replace('<', '＜').replace('>', '＞')
    phrases = {p['id']: p for p in plan['phrases']}
    lines = ['# 全片关联审阅表', '', f'成片指纹：`{fingerprint}`', '',
             '文件依赖和时间结构已检查。文字准确性、动作审美、实际视听与用户验收另行记录。', '',
             '| 镜头 / 秒 | 口播与字幕 | 解释目的与动作 | 衔接 | 检查项 |', '|---|---|---|---|---|']
    for s in plan['scenes']:
        spoken = ' / '.join(f'{pid} {phrases[pid]["text"]}（字幕 {phrases[pid]["caption_start"]:.3f}–{phrases[pid]["caption_end"]:.3f}）' for pid in s['phrase_ids'])
        actions = ' / '.join(f'{a["description"]} {a["start"]:.3f}–{a["end"]:.3f}' for a in s['actions'])
        cells = [f'{s["id"]} {s["start"]:.3f}–{s["end"]:.3f}', spoken, s['purpose'] + '；' + actions, s['transition'], ' / '.join(s['check_items'])]
        lines.append('| ' + ' | '.join(safe(c) for c in cells) + ' |')
    return '\n'.join(lines) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('plan', type=Path); parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--root', type=Path, required=True); parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--profile-path', type=Path, help='Optional explicit profile JSON forwarded to the production gate')
    parser.add_argument('--alignment', type=Path, help='Alignment asset forwarded to production checks')
    args = parser.parse_args()
    try:
        repo = Path(__file__).resolve().parents[5]
        require(not args.output.resolve().is_relative_to(repo), 'Review data must stay outside repository')
        # Public CLI contract; no dependency on another module's private implementation.
        checked = subprocess.run([sys.executable, '-X', 'utf8', str(repo / 'qi/public/engine/framework/revision.py'), 'verify', str(args.assets), '--root', str(args.root)], capture_output=True, text=True, encoding='utf-8')
        report = json.loads(checked.stdout)
        require(checked.returncode == 0 and report['ok'], 'Asset/dependency verification failed')
        plan_bytes = args.plan.read_bytes()
        require(report['assets'].get('review_plan', {}).get('sha256') == hashlib.sha256(plan_bytes).hexdigest(), 'Plan is not the verified review_plan asset')
        plan = json.loads(plan_bytes.decode('utf-8-sig')); validate(plan, set(report['assets']))
        production_result = None
        production_contract = None
        if 'production' in plan:
            settings = plan['production']
            require(isinstance(settings, dict) and all(isinstance(settings.get(k), str) and settings[k]
                    and not Path(settings[k]).is_absolute() for k in ('contract', 'receipt', 'reviews')),
                    'Production contract paths required')
            production_command = [sys.executable, '-B', '-X', 'utf8', str(repo / 'qi/public/engine/tools/planning/production_gate.py'),
                'check', '--root', str(args.root), '--plan', str(args.plan), '--assets', str(args.assets)]
            for key in ('contract', 'receipt', 'reviews'):
                production_command += ['--' + key, str(args.root / settings[key])]
            if args.profile_path is not None:
                production_command += ['--profile-path', str(args.profile_path)]
            if args.alignment is not None:
                production_command += ['--alignment', str(args.alignment)]
            production_check = subprocess.run(production_command, capture_output=True, text=True, encoding='utf-8', timeout=120)
            require(production_check.returncode == 0, 'Production gate failed: ' + production_check.stdout.strip())
            production_result = json.loads(production_check.stdout)
            production_contract = json.loads((args.root / settings['contract']).read_text(encoding='utf-8-sig'))
        fingerprint = report['assets'][report['output']]['sha256']
        handoff = make_handoff(plan, fingerprint)
        if production_result is not None:
            handoff['acceptance'] = {'status': 'pending', 'scope': ''}
            handoff['production_gate'] = {'status': 'passed', 'report': 'production-gate.json'}
            from production_record import write_record, freeze_record
            import os
            record = write_record(args.root, production_contract, plan, production_result, args.root / settings['contract'])
            handoff['process_record'] = Path(os.path.relpath(record, args.output)).as_posix()
            handoff['process_record_sha256'] = hashlib.sha256(record.read_bytes()).hexdigest()
            handoff['process_record_snapshot'] = Path(os.path.relpath(freeze_record(args.root, record), args.output)).as_posix()
        args.output.mkdir(parents=True, exist_ok=False)
        result = {'schema': 'linked-review-result/1', 'fingerprint': fingerprint,
                  'asset_manifest_sha256': report['manifest_sha256'], 'plan': plan, 'structural_checks': 'passed',
                  'visual_checks': 'not_inferred', 'human_acceptance': handoff['acceptance']}
        for name, content in [('linked-review.json', result), ('review-handoff.json', handoff)]:
            (args.output / name).write_text(json.dumps(content, ensure_ascii=False, indent=2), encoding='utf-8')
        (args.output / 'linked-review.md').write_text(markdown(plan, fingerprint), encoding='utf-8')
        if production_result is not None:
            (args.output / 'production-gate.json').write_text(json.dumps(production_result, ensure_ascii=False, indent=2), encoding='utf-8')
        print(json.dumps({'ok': True, 'scenes': len(plan['scenes']), 'phrases': len(plan['phrases']), 'fingerprint': fingerprint})); return 0
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError) as error:
        print(json.dumps({'ok': False, 'error': str(error)}, ensure_ascii=False)); return 1


if __name__ == '__main__': raise SystemExit(main())
