"""Synthetic production fixtures; no real media, server or paid API."""
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

MODULE = Path(__file__).resolve().parents[1] / 'production_contract.py'


def digest(value):
    return hashlib.sha256(value).hexdigest()


def fixture():
    roles = ['opening', 'context', 'section', 'explanation', 'recap', 'preview', 'bridge', 'ending']
    plan = {'schema': 'linked-review/1', 'fps': 30, 'duration': 16,
            'phrases': [], 'scenes': [], 'handoff': {'summary': ['合成门禁测试'], 'focus': []}}
    contract = {'schema': 'pyramid-production/1', 'profile': 'generic',
                'readiness': {'script': 'approved', 'audio_gate': 'passed', 'evidence_asset': 'evidence'},
                'goal': '让观众看懂对象先后关系', 'baseline': '已采用版本和纠正项见 evidence',
                'segments': [], 'events': [], 'methods': [], 'steps': [], 'checks': [], 'reviews': []}
    for i, role in enumerate(roles):
        sid = 'S' + str(i)
        plan['scenes'].append({'id': sid, 'start': i * 2, 'end': i * 2 + 2,
                              'purpose': role, 'phrase_ids': ['p' + str(i)], 'actions': [],
                              'transition': '保持对象运动方向', 'check_items': ['落点与上下文']})
        plan['phrases'].append({'id': 'p' + str(i), 'text': '合成旁白', 'audio_asset': 'narration',
                               'start': i * 2 + .1, 'end': i * 2 + 1.8,
                               'caption_start': i * 2 + .1, 'caption_end': i * 2 + 1.8})
        contract['segments'].append({'scene_id': sid, 'role': role,
            'source': 'local', 'ip_role': 'none',
            'goal': '说明先后关系', 'rhythm': '对象停稳后留观察区',
            'visual': '同一空间内依次到位', 'audio': '落稳触点配拟声，旁白优先',
            'transition': '按解释关系切换，不铺通篇 whoosh', 'step_ids': ['visual', 'sound'],
            'check_ids': ['visual-check', 'listening-check']})
        contract['events'].append({'id': 'E' + str(i), 'scene_id': sid, 'local_frame': 20,
            'duration_frames': 5, 'target': 'object', 'action': '落稳', 'motion': 'contact',
            'reason': '让关系改变可感知', 'sound': {'mode': 'cue', 'asset_id': 'foley',
            'source_in_frame': 2, 'source_transient_frame': 5, 'duration_frames': 10,
            'offset_frames': 0, 'reason': '跟随接触而非入场'}})
    for family, stages in [('rhythm', ['rhythm']), ('sound', ['visual', 'audio'])]:
        contract['methods'].append({'id': family, 'family': family, 'stages': stages,
            'source': 'docs/EDITING-CAPABILITIES.md', 'source_sha256': 'a' * 64,
            'locator': '测试用定位，正式项目须定位实际方法正文', 'decision': '变化后停稳给观察时间',
            'alternative': '连续漂移', 'reason': '连续漂移削弱关系识别',
            'scene_ids': ['S' + str(i) for i in range(8)], 'step_ids': ['visual', 'sound'],
            'check_ids': ['visual-check', 'listening-check']})
    stages = ['rhythm', 'narration', 'music', 'visual', 'sound', 'mix', 'render', 'review']
    assets = {key: {'sha256': digest(key.encode()), 'inputs': {}} for key in stages + ['foley', 'evidence', 'native']}
    for i, stage in enumerate(stages):
        contract['steps'].append({'id': stage, 'stage': stage, 'status': 'done', 'planned_order': i,
            'depends_on': stages[i-1:i] if i else [], 'inputs': {stages[i-1]: assets[stages[i-1]]['sha256']} if i else {},
            'outputs': {stage: assets[stage]['sha256']}, 'executor': 'synthetic-test',
            'resources': ['single-writer'], 'started': f'2026-01-01T00:00:{i*2:02d}+00:00',
            'finished': f'2026-01-01T00:00:{i*2+1:02d}+00:00',
            'reason': '上游事实已锁定', 'alternative': '提前精修会返工', 'handoff': '按输出指纹交接'})
    for kind in ['measurement', 'visual', 'listening']:
        contract['checks'].append({'id': kind + '-check', 'kind': kind, 'status': 'pass',
            'start_frame': 0, 'end_frame': 480, 'layers': ['narration', 'captions', 'visual', 'audio', 'mix', 'output', 'rhythm'],
            'evidence_asset': 'evidence', 'bindings': {'render': assets['render']['sha256']},
            'note': '仅合成夹具；不是正式视频观听验收'})
    return contract, plan, assets


class ProductionGateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.api = None
        if MODULE.exists():
            spec = importlib.util.spec_from_file_location('production_contract', MODULE)
            cls.api = importlib.util.module_from_spec(spec); spec.loader.exec_module(cls.api)

    def setUp(self):
        self.assertIsNotNone(self.api, '缺少可执行制作门禁，只有文档不能放行')
        self.contract, self.plan, self.assets = fixture()
        self.schedule = self.api.derive(self.contract, self.plan)
        self.receipt = {'schema': 'production-receipt/1', 'schedule_sha256': self.api.canonical_hash(self.schedule),
            'output_sha256': self.assets['render']['sha256'], 'timeline_asset': 'native',
            'visual': copy.deepcopy(self.schedule['visual']), 'audio': copy.deepcopy(self.schedule['audio']),
            'segments': copy.deepcopy(self.contract['segments'])}

    def check(self):
        return self.api.validate(self.contract, self.plan, self.assets, 'render', self.receipt, [])

    def test_one_relevant_method_can_cover_multiple_stages_without_brand_quota(self):
        self.contract['methods'] = self.contract['methods'][:1]
        self.contract['methods'][0]['family'] = 'audiovisual-rhythm'
        self.contract['methods'][0]['stages'] = ['rhythm', 'visual', 'audio']
        self.check()

    def test_method_still_requires_actual_application_not_just_generic_name(self):
        self.contract['methods'][0]['family'] = 'audiovisual-rhythm'
        self.contract['methods'][0]['reason'] = ''
        with self.assertRaises(ValueError):
            self.check()

    def test_valid_contract_and_single_clock(self):
        self.check()
        self.assertEqual(self.schedule['audio'][1]['start_frame'], 77)
        self.contract['events'][1]['local_frame'] += 4
        new = self.api.derive(self.contract, self.plan)
        self.assertEqual(new['visual'][1]['frame'] - self.schedule['visual'][1]['frame'], 4)
        self.assertEqual(new['audio'][1]['start_frame'] - self.schedule['audio'][1]['start_frame'], 4)
        with self.assertRaisesRegex(ValueError, 'receipt'): self.check()

    def test_sound_absence_needs_reason_and_transient_is_used(self):
        self.contract['events'][0]['sound'] = {'mode': 'silence', 'reason': ''}
        with self.assertRaisesRegex(ValueError, 'sound'): self.check()

    def test_wrong_actual_audio_visual_and_source_offset_fail(self):
        for field in ['start_frame', 'source_transient_frame']:
            self.receipt['audio'][0][field] += 3
            with self.assertRaisesRegex(ValueError, 'receipt'): self.check()
            self.receipt['audio'][0][field] -= 3
        self.receipt['visual'][0]['frame'] += 3
        with self.assertRaisesRegex(ValueError, 'receipt'): self.check()

    def test_missing_method_application_and_uncovered_scene(self):
        self.contract['methods'][0]['decision'] = ''
        with self.assertRaisesRegex(ValueError, 'method'): self.check()
        self.contract['methods'][0]['decision'] = '停稳后观察'
        self.contract['methods'][0]['scene_ids'].remove('S7')
        with self.assertRaisesRegex(ValueError, 'method'): self.check()

    def test_stale_evidence_and_asset_bindings(self):
        self.contract['checks'][0]['bindings']['render'] = '0' * 64
        with self.assertRaisesRegex(ValueError, 'evidence'): self.check()

    def test_invalid_execution_cycle_resource_overlap_and_dependency_order(self):
        original = copy.deepcopy(self.contract['steps'])
        for mutate in [lambda: self.contract['steps'][0]['depends_on'].append('render'),
                       lambda: self.contract['steps'][3].update(started='2026-01-01T00:00:03+00:00'),
                       lambda: self.contract['steps'][3].update(status='planned')]:
            mutate()
            with self.assertRaisesRegex(ValueError, 'step'): self.check()
            self.contract['steps'] = copy.deepcopy(original)

    def test_audio_visual_work_can_parallelize_after_director_design(self):
        steps = {s['id']: s for s in self.contract['steps']}
        for stage in ('narration', 'music', 'visual', 'sound'):
            steps[stage].update(depends_on=['rhythm'],
                inputs={'rhythm': self.assets['rhythm']['sha256']},
                resources=[stage + '-worker'],
                started='2026-01-01T00:00:02+00:00',
                finished='2026-01-01T00:00:09+00:00')
        self.check()
        steps['sound']['resources'] = ['visual-worker']
        with self.assertRaisesRegex(ValueError, 'resource'): self.check()

    def test_text_review_cannot_close_after_only_caption_fix(self):
        source = [{'id': 'R1', 'kind': 'text', 'start_frame': 0, 'end_frame': 60,
                   'description': '删除一个词', 'layers': ['captions']}]
        self.contract['reviews'] = [{'id': 'R1', 'status': 'resolved', 'layers': {
            'captions': {'step_id': 'visual', 'check_id': 'visual-check', 'reason': '已修改'}}}]
        with self.assertRaisesRegex(ValueError, 'review'):
            self.api.validate(self.contract, self.plan, self.assets, 'render', self.receipt, source)

    def test_pending_listening_is_not_reported_as_accepted(self):
        self.contract['checks'][2]['status'] = 'pending'
        result = self.check()
        self.assertFalse(result['human_accepted'])
        self.assertTrue(result['pending_checks'])

    def test_audio_gate_blocked_cannot_be_bypassed_by_technical_pass(self):
        self.contract['readiness']['audio_gate'] = 'blocked'
        with self.assertRaisesRegex(ValueError, 'readiness'): self.check()

    def test_cannot_close_listening_issue_with_measurements(self):
        source = [{'id': 'R2', 'kind': 'sound', 'start_frame': 0, 'end_frame': 30,
                   'description': '音效突兀', 'layers': ['audio']}]
        self.contract['reviews'] = [{'id': 'R2', 'status': 'resolved', 'layers': {
            k: {'step_id': 'sound', 'check_id': 'measurement-check', 'reason': '量过了'}
            for k in ['audio', 'output']}}]
        with self.assertRaisesRegex(ValueError, 'review'):
            self.api.validate(self.contract, self.plan, self.assets, 'render', self.receipt, source)

    def test_methods_and_scene_checks_must_cover_actual_scene(self):
        self.contract['checks'][1]['end_frame'] = 60
        self.contract['checks'][2]['end_frame'] = 60
        with self.assertRaisesRegex(ValueError, 'evidence|method'): self.check()

    def test_independent_work_can_parallelize_but_not_share_exclusive_resources(self):
        independent = copy.deepcopy(self.contract['steps'][0])
        independent.update(id='prepare-assets', stage='assets', outputs={'foley': self.assets['foley']['sha256']}, resources=['other-worker'])
        self.contract['steps'].append(independent)
        self.check()
        independent['resources'] = ['single-writer']
        with self.assertRaisesRegex(ValueError, 'resource'): self.check()


if __name__ == '__main__': unittest.main()
