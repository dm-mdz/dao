"""Live factual recording and audio applicability; synthetic, no provider calls."""
import copy
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import production_contract as core
from test_production_gate import fixture


class ApplicabilityTests(unittest.TestCase):
    def case(self, roles):
        c, p, a = fixture()
        c['media'] = {role: {'asset_ids': values, 'reason': '实际采用' if values else '本片明确不用'}
                      for role, values in roles.items()}
        if not roles['narration']:
            p['phrases'] = []
            for scene in p['scenes']: scene['phrase_ids'] = []
        if not roles['sound']:
            for event in c['events']: event['sound'] = {'mode': 'silence', 'reason': '此动作有意不配声'}
        used = {'rhythm', 'visual', 'render', 'review'} | {r for r, ids in roles.items() if ids}
        if any(roles.values()): used.add('mix')
        c['steps'] = [s for s in c['steps'] if s['stage'] in used]
        for i, step in enumerate(c['steps']):
            parent = c['steps'][i - 1]['id'] if i else None
            step['depends_on'] = [parent] if parent else []
            step['inputs'] = {parent: a[parent]['sha256']} if parent else {}
        for seg in c['segments']: seg['step_ids'] = ['visual']
        for method in c['methods']: method['step_ids'] = ['visual']
        if not any(roles.values()): c['readiness']['audio_gate'] = 'not_applicable'
        clock = core.derive(c, p)
        receipt = {'schema': 'production-receipt/1', 'schedule_sha256': core.canonical_hash(clock),
                   'output_sha256': a['render']['sha256'], 'timeline_asset': 'native',
                   'visual': clock['visual'], 'audio': clock['audio'], 'segments': c['segments'],
                   'audio_assets': roles}
        return c, p, a, receipt

    def test_no_narration_no_music_and_silent_are_valid_without_fake_steps(self):
        for roles in [dict(narration=[], music=['music'], sound=['foley']),
                      dict(narration=[], music=[], sound=['foley']),
                      dict(narration=[], music=[], sound=[])]:
            with self.subTest(roles=roles):
                c, p, a, receipt = self.case(roles)
                result = core.validate(c, p, a, 'render', receipt, [])
                self.assertFalse(result['human_accepted'])
                if not any(roles.values()):
                    self.assertFalse(any('listening:' in x for x in result['pending_checks']))

    def test_na_cannot_hide_phrase_cue_or_actual_audio(self):
        c, p, a, receipt = self.case(dict(narration=[], music=[], sound=[]))
        receipt['audio_assets']['sound'].append('foley')
        with self.assertRaisesRegex(ValueError, 'audio|media'): core.validate(c, p, a, 'render', receipt, [])

    def test_silence_cannot_keep_adopted_audio_stages(self):
        c, p, a, receipt = self.case(dict(narration=[], music=[], sound=[]))
        legacy, _, _ = fixture()
        audio = copy.deepcopy(next(s for s in legacy['steps'] if s['stage'] == 'music'))
        audio['depends_on'] = []; audio['inputs'] = {}
        c['steps'].append(audio)
        with self.assertRaisesRegex(ValueError, 'media'): core.validate(c, p, a, 'render', receipt, [])
        audio['adopted'] = False
        core.validate(c, p, a, 'render', receipt, [])
        c, p, a, receipt = self.case(dict(narration=['narration'], music=[], sound=[]))
        c['media']['narration']['asset_ids'] = []
        with self.assertRaisesRegex(ValueError, 'audio|media'): core.validate(c, p, a, 'render', receipt, [])

    def test_failed_attempt_and_reused_step_do_not_require_fictional_times(self):
        c, p, a, receipt = self.case(dict(narration=[], music=[], sound=['foley']))
        failed = copy.deepcopy(c['steps'][1]); failed.update(id='visual-failed', status='failed', outputs={}, adopted=False)
        failed.pop('started'); failed.pop('finished')
        c['steps'].append(failed)
        visual = next(s for s in c['steps'] if s['id'] == 'visual')
        visual.update(status='reused', retry_of='visual-failed'); visual.pop('started'); visual.pop('finished')
        result = core.validate(c, p, a, 'render', receipt, [])
        self.assertIn('visual', result['unverified_execution_times'])

    def test_queue_overlap_and_unsynchronized_clocks_do_not_imply_execution_conflict(self):
        c, p, a, receipt = self.case(dict(narration=[], music=[], sound=['foley']))
        visual = next(s for s in c['steps'] if s['id'] == 'visual')
        sound = next(s for s in c['steps'] if s['id'] == 'sound')
        for step in (visual, sound):
            step.update(started='2026-10-01T10:00:00+08:00', finished='2026-10-01T10:05:00+08:00',
                        resources=['gpu'], clock_domain='local', clock_verified=True)
        visual.update(execution_started='2026-10-01T10:01:00+08:00', execution_finished='2026-10-01T10:02:00+08:00')
        sound.update(execution_started='2026-10-01T10:02:00+08:00', execution_finished='2026-10-01T10:03:00+08:00')
        core.validate(c, p, a, 'render', receipt, [])
        sound['execution_started'] = '2026-10-01T10:01:30+08:00'
        with self.assertRaisesRegex(ValueError, 'handoff|resource'): core.validate(c, p, a, 'render', receipt, [])
        sound['clock_domain'] = 'unsynchronized-remote'
        core.validate(c, p, a, 'render', receipt, [])


class LiveRecordTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = Path(__file__).resolve().parents[1] / 'production_record.py'
        cls.api = None
        if path.exists():
            spec = importlib.util.spec_from_file_location('production_record', path)
            cls.api = importlib.util.module_from_spec(spec); spec.loader.exec_module(cls.api)

    def setUp(self):
        self.assertIsNotNone(self.api, 'Incremental production event/report tool is required')
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name); (self.root / 'production').mkdir()
        self.path = self.root / 'production/production.json'
        self.contract, self.plan, _ = fixture()
        self.path.write_text(json.dumps(self.contract), encoding='utf-8')
        (self.root / 'receipt.json').write_text('{"synthetic": true}', encoding='utf-8')
        (self.root / 'human-note.md').write_text('Synthetic user evidence, not real approval', encoding='utf-8')

    def event(self, kind, data, event_id='event1'):
        return {'schema': 'production-event/1', 'id': event_id, 'kind': kind, 'data': data}

    def test_task_queue_failure_retry_preserve_actual_unknown_and_original(self):
        events = [self.event('task', {'id': 'T1', 'stage': 'visual', 'status': 'waiting', 'wait_kind': 'resource', 'reason': '共享设备排队'}),
                  self.event('task', {'id': 'T1', 'status': 'failed', 'reason': '请求失败'}, 'e2'),
                  self.event('task', {'id': 'T2', 'stage': 'visual', 'status': 'running', 'retry_of': 'T1', 'reason': '已核实失败再重试'}, 'e3')]
        for event in events: self.api.record_event(self.root, self.path, event)
        document = json.loads(self.path.read_text('utf-8'))
        self.assertEqual(len(document['process_events']), 3)
        self.assertEqual(next(x for x in document['steps'] if x['id'] == 'T1')['status'], 'failed')
        self.assertNotIn('started', next(x for x in document['steps'] if x['id'] == 'T2'))
        self.assertIn('recorded_at', document['process_events'][0])

    def test_event_replay_and_stale_writer_do_not_duplicate_or_overwrite(self):
        event = self.event('task', {'id': 'T1', 'stage': 'visual', 'status': 'planned'})
        before = self.api.file_hash(self.path)
        self.api.record_event(self.root, self.path, event, expected_sha256=before)
        self.api.record_event(self.root, self.path, event, expected_sha256=before)
        self.assertEqual(len(json.loads(self.path.read_text())['process_events']), 1)
        with self.assertRaisesRegex(ValueError, 'conflict'):
            self.api.record_event(self.root, self.path, self.event('task', {'id': 'T2', 'stage': 'visual', 'status': 'planned'}, 'e2'), expected_sha256=before)

    def test_terminal_execution_facts_cannot_be_rewritten_under_same_id(self):
        before = self.path.read_bytes()
        for patch in ({'finished': '2026-10-01T10:00:00+08:00'}, {'inputs': {}}, {'status': 'failed'}):
            with self.assertRaisesRegex(ValueError, 'terminal'):
                self.api.record_event(self.root, self.path, self.event('task', {'id': 'render', **patch}))
            self.assertEqual(before, self.path.read_bytes())

    def test_actual_parallel_requires_verified_shared_clock_and_intervals(self):
        for i, step in enumerate(self.contract['steps'][:2]):
            step.update(execution_started='2026-10-01T10:00:00+08:00', execution_finished='2026-10-01T10:01:00+08:00',
                        clock_domain='machine-a', clock_verified=True)
        report = core.markdown(self.contract, self.plan, {})
        self.assertIn('已核实执行重叠', report)
        self.contract['steps'][1]['clock_domain'] = 'machine-b'
        report = core.markdown(self.contract, self.plan, {})
        self.assertNotIn('已核实执行重叠', report)

    def test_upstream_change_marks_only_consumers_and_preserves_failure_history(self):
        event = self.event('change', {'subject': 'music', 'before': 'v1', 'after': 'v2',
            'affected_steps': ['mix', 'render'], 'reused_steps': ['visual'], 'reason': '换曲仅重混与导出', 'evidence': ['receipt.json']})
        self.api.record_event(self.root, self.path, event)
        c = json.loads(self.path.read_text('utf-8'))
        self.assertFalse(next(s for s in c['steps'] if s['id'] == 'mix')['adopted'])
        self.assertNotIn('adopted', next(s for s in c['steps'] if s['id'] == 'visual'))
        report = core.markdown(c, self.plan, {})
        self.assertIn('换曲仅重混与导出', report)

    def test_live_report_seven_sections_dependencies_overlap_queue_unknown(self):
        self.contract['steps'][0].pop('started')
        self.contract['steps'][1].update(status='waiting', wait_kind='resource', started=None, finished=None)
        report = core.markdown(self.contract, self.plan, {})
        for i in range(7): self.assertIn('## ' + str(i) + '.', report)
        for value in ['未记录', '资源', 'flowchart', '在途重叠', '不证明服务器同时执行']:
            self.assertIn(value, report)
        self.assertNotIn('技术门禁通过', report)

    def test_regeneration_preserves_comments_without_repeated_full_snapshots(self):
        path = self.api.write_record(self.root, self.contract, self.plan, {})
        self.assertEqual(path, self.root / 'production/金字塔制作记录.md')
        initial = path.read_text('utf-8')
        text = initial.replace('<!-- production:auto:2:end -->', '<!-- production:auto:2:end -->\n用户原话：动作仍然太快。')
        path.write_text(text, encoding='utf-8')
        self.contract['goal'] = 'Updated goal'
        self.path.write_text(json.dumps(self.contract), encoding='utf-8')
        self.api.write_record(self.root, self.contract, self.plan, {})
        updated = path.read_text('utf-8')
        self.assertEqual(updated.count('用户原话：动作仍然太快。'), 1)
        self.assertIn('Updated goal', updated)
        self.assertFalse((self.root / 'production/history').exists())
        snapshot = self.api.freeze_record(self.root, path)
        self.assertEqual(snapshot.read_bytes(), path.read_bytes())
        self.assertEqual(self.api.freeze_record(self.root, path), snapshot)

    def test_stale_report_cannot_erase_newer_facts(self):
        self.api.write_record(self.root, self.contract, self.plan, {})
        self.api.record_event(self.root, self.path, self.event('task', {'id': 'new-task', 'stage': 'visual', 'status': 'planned'}))
        current = json.loads(self.path.read_text('utf-8'))
        record = self.api.write_record(self.root, current, self.plan, {})
        before = record.read_bytes()
        with self.assertRaisesRegex(ValueError, 'stale contract'):
            self.api.write_record(self.root, self.contract, self.plan, {})
        self.assertEqual(record.read_bytes(), before)

    def test_tampered_frozen_version_is_not_reused_as_review_evidence(self):
        record = self.api.write_record(self.root, self.contract, self.plan, {})
        snapshot = self.api.freeze_record(self.root, record)
        snapshot.write_text('manually changed frozen content', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'frozen snapshot'):
            self.api.freeze_record(self.root, record)

    def test_acceptance_needs_dimension_seen_version_and_evidence(self):
        with self.assertRaisesRegex(ValueError, 'review'):
            self.api.record_event(self.root, self.path, self.event('review', {'id': 'R1', 'comment': '可以', 'decision': 'accepted'}))
        event = self.event('review', {'id': 'R1', 'comment': '可以', 'decision': 'accepted', 'dimension': 'video',
                                    'version': 'output-v1', 'seen_version': 'output-v1', 'evidence': ['human-note.md']})
        self.api.record_event(self.root, self.path, event)
        c = json.loads(self.path.read_text('utf-8'))
        report = core.markdown(c, self.plan, {'output_sha256': 'output-v2'})
        self.assertIn('历史版本', report)
        self.assertIn('制作流程', report)

    def test_missing_evidence_or_edited_generated_text_is_never_silently_overwritten(self):
        event = self.event('check', {'id': 'C', 'kind': 'measurement', 'status': 'pass', 'version': 'v1',
                                    'scope': 'whole film', 'note': 'synthetic', 'evidence': ['absent.json']})
        with self.assertRaisesRegex(ValueError, 'evidence'): self.api.record_event(self.root, self.path, event)
        path = self.api.write_record(self.root, self.contract, self.plan, {})
        changed = path.read_text('utf-8').replace('## 2. 音画设计与理由', '## 2. 用户手改标题')
        path.write_text(changed, encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'edited'): self.api.write_record(self.root, self.contract, self.plan, {})
        self.assertEqual(path.read_text('utf-8'), changed)


if __name__ == '__main__': unittest.main()
