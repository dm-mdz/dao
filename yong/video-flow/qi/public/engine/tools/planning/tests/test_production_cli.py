import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_production_gate import fixture

REPO = Path(__file__).resolve().parents[6]
TOOL = REPO / 'qi/public/engine/tools/planning/production_gate.py'


def dump(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding='utf-8')


def make_fixture(root):
    # This is deliberately marked synthetic. Byte fixtures exercise contracts,
    # not codecs/hearing. The separate AV smoke renders and decodes real media.
    sys.path.insert(0, str(TOOL.parent))
    from production_contract import derive, canonical_hash
    c, p, a = fixture()
    p['production'] = {'contract': 'production_plan.json', 'receipt': 'receipt.json', 'reviews': 'review_source.json'}
    methods = json.loads((REPO / 'shu/public/methods/index.json').read_text('utf-8-sig'))
    for m, eid in zip(c['methods'], ['rhythm-emotion', 'sound-design']):
        e = next(x for x in methods['entries'] if x['id'] == eid)
        m['source'] = e['path']
        m['source_sha256'] = e['sha256']
    for key, asset in a.items():
        asset['path'] = key + '.fixture'
        (root / asset['path']).write_bytes(('synthetic-' + key).encode())
        asset['sha256'] = hashlib.sha256((root / asset['path']).read_bytes()).hexdigest()
    for step in c['steps']:
        step['inputs'] = {k: a[k]['sha256'] for k in step['inputs']}
        step['outputs'] = {k: a[k]['sha256'] for k in step['outputs']}
    for check in c['checks']:
        check['bindings']['render'] = a['render']['sha256']
    schedule = derive(c, p)
    receipt = {'schema': 'production-receipt/1', 'schedule_sha256': canonical_hash(schedule),
        'output_sha256': a['render']['sha256'], 'timeline_asset': 'native',
        'visual': copy.deepcopy(schedule['visual']), 'audio': copy.deepcopy(schedule['audio']),
        'segments': copy.deepcopy(c['segments'])}
    reviews = {'schema': 'production-review-source/1', 'source_assets': ['evidence'], 'items': []}
    for key, data in [('production_plan', c), ('review_plan', p), ('schedule', schedule),
                       ('receipt', receipt), ('review_source', reviews)]:
        dump(root / (key + '.json'), data)
        a[key] = {'path': key + '.json', 'sha256': hashlib.sha256((root / (key + '.json')).read_bytes()).hexdigest(), 'inputs': {}}
    a['render']['inputs'] = {k: a[k]['sha256'] for k in ['narration', 'music', 'visual', 'sound', 'mix', 'schedule', 'native']}
    manifest = {'schema': 'revision-assets/1', 'output': 'render', 'assets': [{'id': k, **v} for k, v in a.items()]}
    dump(root / 'assets.json', manifest)
    return c, p, a, receipt, manifest


def update_asset(root, manifest, key, data):
    item = next(a for a in manifest['assets'] if a['id'] == key)
    dump(root / item['path'], data)
    item['sha256'] = hashlib.sha256((root / item['path']).read_bytes()).hexdigest()
    dump(root / 'assets.json', manifest)


def run(root, command='deliver', target='delivery', profile_path=None):
    command_line = [sys.executable, '-B', '-X', 'utf8', str(TOOL), command,
        '--contract', str(root / 'production_plan.json'), '--plan', str(root / 'review_plan.json'),
        '--root', str(root), '--assets', str(root / 'assets.json'), '--receipt', str(root / 'receipt.json'),
        '--reviews', str(root / 'review_source.json'), '--output', str(root / target)]
    if profile_path is not None:
        command_line += ['--profile-path', str(profile_path)]
    return subprocess.run(command_line,
        capture_output=True, text=True, encoding='utf-8', timeout=60)


class ProductionCliTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.c, self.p, self.a, self.receipt, self.manifest = make_fixture(self.root)

    def test_full_delivery_record_and_no_overwrite(self):
        result = run(self.root)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        target = self.root / 'delivery'
        record = (self.root / 'production/金字塔制作记录.md').read_text('utf-8')
        self.assertFalse((target / '金字塔制作记录.md').exists())
        for word in ['原子执行', '未选', 'rhythm', 'sound', '先后关系', 'E0']:
            self.assertIn(word, record)
        handoff = json.loads((target / 'review-handoff.json').read_text('utf-8'))
        self.assertEqual(handoff['acceptance']['status'], 'pending')
        self.assertEqual(handoff['production_gate']['status'], 'passed')
        before = (target / 'production-gate.json').read_bytes()
        self.assertNotEqual(run(self.root).returncode, 0)
        self.assertEqual((target / 'production-gate.json').read_bytes(), before)

    def test_selected_profile_requires_configuration_and_forwards_explicit_override(self):
        from test_profile_loading import sample_profile
        from production_contract import canonical_hash
        self.c['profile'] = 'fixture-profile'
        update_asset(self.root, self.manifest, 'production_plan', self.c)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('profile: selected configuration unavailable', result.stdout)
        self.assertFalse((self.root / 'delivery').exists())
        policy = sample_profile(self.c)
        path = self.root / 'profile.json'
        dump(path, policy)
        result = run(self.root, profile_path=path)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        report = json.loads((self.root / 'delivery/production-gate.json').read_text('utf-8'))
        self.assertEqual(report['profile'], 'fixture-profile')
        self.assertEqual(report['profile_sha256'], canonical_hash(policy))

    def test_dependency_changed_and_missing_record_block_without_handoff(self):
        (self.root / 'narration.fixture').write_bytes(b'new narration')
        r = run(self.root)
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse((self.root / 'delivery').exists())

    def test_unconsumed_clock_cannot_be_delivered(self):
        next(a for a in self.manifest['assets'] if a['id'] == 'render')['inputs'].pop('schedule')
        dump(self.root / 'assets.json', self.manifest)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('depend', result.stdout)

    def test_forged_method_name_or_stale_source_is_not_application(self):
        self.c['methods'][0]['source_sha256'] = '0' * 64
        update_asset(self.root, self.manifest, 'production_plan', self.c)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('method', result.stdout)

    def test_archive_is_not_an_active_method_even_with_its_actual_hash(self):
        path = REPO / 'qi/public/agents/skills/video-workflow/SKILL.md'
        self.c['methods'][0]['source'] = path.relative_to(REPO).as_posix()
        self.c['methods'][0]['source_sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()
        update_asset(self.root, self.manifest, 'production_plan', self.c)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('method', result.stdout)

    def test_receipt_misalignment_fails_even_if_receipt_file_rehashed(self):
        self.receipt['audio'][0]['start_frame'] += 4
        update_asset(self.root, self.manifest, 'receipt', self.receipt)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('receipt', result.stdout)

    def test_changed_original_review_snapshot_cannot_be_omitted(self):
        source = {'schema': 'production-review-source/1', 'source_assets': ['evidence'], 'items': [
            {'id': 'new-comment', 'kind': 'text', 'start_frame': 60, 'end_frame': 90,
             'description': '少一个字', 'layers': ['narration']}]}
        update_asset(self.root, self.manifest, 'review_source', source)
        result = run(self.root)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('review', result.stdout)

    def test_derive_new_clock_and_retained_source(self):
        old = (self.root / 'production_plan.json').read_bytes()
        result = run(self.root, 'derive', 'derived.json')
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual((self.root / 'production_plan.json').read_bytes(), old)
        result = run(self.root, 'derive', 'derived.json')
        self.assertNotEqual(result.returncode, 0)

    def test_actual_no_narration_and_silent_delivery_use_one_canonical_record(self):
        from production_contract import derive, canonical_hash
        for sound in (True, False):
            with self.subTest(sound=sound), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                c, p, assets, receipt, manifest = make_fixture(root)
                roles = {'narration': [], 'music': [], 'sound': ['foley'] if sound else []}
                c['media'] = {role: {'asset_ids': ids, 'reason': '实际采用' if ids else '本片不用'} for role, ids in roles.items()}
                c['readiness']['audio_gate'] = 'passed' if sound else 'not_applicable'
                p['phrases'] = []
                for scene in p['scenes']: scene['phrase_ids'] = []
                if not sound:
                    for event in c['events']: event['sound'] = {'mode': 'silence', 'reason': '整片明确无声'}
                stages = ['rhythm', 'visual'] + (['sound', 'mix'] if sound else []) + ['render', 'review']
                c['steps'] = [s for s in c['steps'] if s['stage'] in stages]
                for i, step in enumerate(c['steps']):
                    parent = c['steps'][i-1]['id'] if i else None
                    step['depends_on'] = [parent] if parent else []
                    step['inputs'] = {parent: assets[parent]['sha256']} if parent else {}
                for row in c['segments'] + c['methods']: row['step_ids'] = ['visual']
                schedule = derive(c, p)
                receipt.update(audio_assets=roles, audio=schedule['audio'], visual=schedule['visual'],
                               schedule_sha256=canonical_hash(schedule), segments=c['segments'])
                rendered = next(x for x in manifest['assets'] if x['id'] == 'render')
                rendered['inputs'] = {k: assets[k]['sha256'] for k in ['visual', 'native', 'schedule'] + (['sound', 'mix', 'foley'] if sound else [])}
                for key, value in [('production_plan', c), ('review_plan', p), ('schedule', schedule), ('receipt', receipt)]:
                    update_asset(root, manifest, key, value)
                rendered['inputs']['schedule'] = next(x for x in manifest['assets'] if x['id'] == 'schedule')['sha256']
                dump(root / 'assets.json', manifest)
                result = run(root)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                handoff = json.loads((root / 'delivery/review-handoff.json').read_text('utf-8'))
                self.assertEqual((root / 'delivery' / handoff['process_record']).resolve(), root / 'production/金字塔制作记录.md')
                self.assertTrue((root / 'delivery' / handoff['process_record_snapshot']).is_file())
                self.assertEqual(handoff['acceptance']['status'], 'pending')
                if sound:
                    (root / 'foley.fixture').unlink()
                    self.assertNotEqual(run(root, 'check').returncode, 0)

    def test_live_record_cli_schema_queue_and_report_without_completed_production(self):
        tool = TOOL.with_name('production_record.py')
        schema = subprocess.run([sys.executable, '-B', '-X', 'utf8', str(tool), 'schema'], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(schema.returncode, 0, schema.stderr)
        self.assertIn('allOf', json.loads(schema.stdout))
        event = {'schema': 'production-event/1', 'id': 'queued', 'kind': 'task',
                 'data': {'id': 'T-queued', 'stage': 'visual', 'status': 'waiting', 'wait_kind': 'resource', 'reason': '合成资源排队'}}
        dump(self.root / 'event.json', event)
        base = [sys.executable, '-B', '-X', 'utf8', str(tool)]
        args = ['--root', str(self.root), '--contract', str(self.root / 'production_plan.json')]
        recorded = subprocess.run(base + ['record', *args, '--event', str(self.root / 'event.json')], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(recorded.returncode, 0, recorded.stdout + recorded.stderr)
        report = subprocess.run(base + ['report', *args, '--plan', str(self.root / 'review_plan.json')], capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(report.returncode, 0, report.stdout + report.stderr)
        self.assertFalse(json.loads(report.stdout)['production_ready'])
        body = (self.root / 'production/金字塔制作记录.md').read_text('utf-8')
        self.assertIn('T-queued', body)
        self.assertIn('未记录', body)

    def test_escape_path_and_missing_contract_fail(self):
        result = run(self.root, target='../escape-delivery')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('path:', result.stdout)
        (self.root / 'production_plan.json').unlink()
        self.assertNotEqual(run(self.root).returncode, 0)

    def test_low_level_bundle_cannot_skip_opted_in_production_gate(self):
        self.p['production'] = {'contract': 'production_plan.json', 'receipt': 'receipt.json', 'reviews': 'review_source.json'}
        self.c['methods'][0]['decision'] = ''
        update_asset(self.root, self.manifest, 'production_plan', self.c)
        update_asset(self.root, self.manifest, 'review_plan', self.p)
        result = subprocess.run([sys.executable, '-B', '-X', 'utf8', str(TOOL.parent / 'review_bundle.py'),
            str(self.root / 'review_plan.json'), '--assets', str(self.root / 'assets.json'),
            '--root', str(self.root), '--output', str(self.root / 'direct')], capture_output=True, text=True, encoding='utf-8')
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.root / 'direct').exists())


if __name__ == '__main__': unittest.main()
