"""Synthetic records only: missing evidence must never earn audio acceptance."""
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import unicodedata

MODULE = Path(__file__).resolve().parents[1] / 'fine_edit_gate.py'


class FineEditGateTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def fixture(self):
        assets = {}
        payloads = {'script': {'source': 'fixture', 'captured_at': 'test', 'version': 'v1', 'sentences': [{'id': 'S01', 'text': '示例。'}]},
                    'output_asr': {'segments': [{'id': 'U01', 'text': '示例', 'start': 0, 'end': 1}]},
                    'original': 'original fixture', 'edited': 'edited fixture',
                    'source_asr': 'source transcript', 'edit_map': 'edit mapping',
                    'checks': 'human readable inspection evidence'}
        for name, value in payloads.items():
            path = self.root / (name + '.json')
            path.write_text(json.dumps(value, ensure_ascii=False), encoding='utf-8')
            assets[name] = {'path': path.name, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
        source = {'audio_sha256': assets['original']['sha256'], 'segments': [{'id': 'R01', 'text': '示例', 'start': 0, 'end': 1}]}
        output = payloads['output_asr']; output['audio_sha256'] = assets['edited']['sha256']
        mapping = {'source_sha256': assets['original']['sha256'], 'sha256': assets['edited']['sha256'],
                   'sample_rate': 48000, 'mapping': [{'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 48000,
                                                     'out_start_sample': 0, 'out_end_sample': 48000}]}
        for name, value in [('source_asr', source), ('output_asr', output), ('edit_map', mapping)]:
            self.replace_asset(assets, name, value)
        basis = {name: assets[name]['sha256'] for name in ('script', 'original', 'edited', 'source_asr', 'output_asr', 'edit_map')}
        record = {'schema_version': 2, 'assets': assets, 'script_complete': True, 'comparison_basis': basis,
                'rows': [{'sentence_id': 'S01', 'output_ids': ['U01'], 'source_ranges': [[0, 1]],
                          'decision': 'matched', 'finding': 'text comparison only',
                          'checked_by': 'editor', 'evidence': ['checks'], 'issue_ids': []}],
                'extras': [], 'issues': [], 'checks': {
                    key: {'status': 'pass', 'evidence': ['checks'], 'basis': dict(basis)}
                    for key in ('source_selection', 'full_output_comparison', 'seams', 'technical')},
                'human_review': {'status': 'pending'}, 'claim': 'candidate'}
        self.refresh_second_pass(record)
        return record

    def refresh_second_pass(self, record):
        """Synthetic report builder only: never creates production evidence."""
        assets = record['assets']
        def doc(name):
            return json.loads((self.root / assets[name]['path']).read_text(encoding='utf-8'))
        def put(name, value):
            assets.setdefault(name, {'path': name + '.json'})
            self.replace_asset(assets, name, value)
        def norm(value):
            return ''.join(c for c in value if not c.isspace() and not unicodedata.category(c).startswith('P')) if isinstance(value, str) else ''
        audio_sha = assets['edited']['sha256']; script_sha = assets['script']['sha256']
        mapping = doc('edit_map')
        rate = mapping.get('sample_rate', 48000)
        frames = mapping.get('mapping', [{'out_end_sample': 48000}])[-1]['out_end_sample']
        duration = frames / rate
        output = {item['id']: item for item in doc('output_asr').get('segments', [])}
        audit_rows = {row['sentence_id']: row for row in record['rows']}
        words = []
        for sentence in doc('script')['sentences']:
            row = audit_rows.get(sentence['id'], {})
            refs = row.get('output_ids', [])
            spans = {}; chunks = []
            for ref in refs:
                if ref not in output:
                    continue
                unit = output[ref]; text = norm(unit.get('text'))
                time_span = row.get('output_spans', {}).get(ref)
                if time_span:
                    length = unit['end'] - unit['start']
                    a = round(len(text) * (time_span[0] - unit['start']) / length)
                    b = round(len(text) * (time_span[1] - unit['start']) / length)
                    spans[ref] = [a, b]; chunks.append(text[a:b])
                else:
                    chunks.append(text)
            words.append({'sentence_id': sentence['id'], 'expected_text': sentence['text'],
                'observed_text': ''.join(chunks), 'output_ids': refs,
                'output_char_spans': spans, 'differences': []})
        expected = [{'id': 'B00', 'kind': 'intro', 'range': [0, duration / 10]},
                    {'id': 'B01', 'kind': 'intra_sentence', 'range': [duration * .4, duration * .6]},
                    {'id': 'B02', 'kind': 'outro', 'range': [duration * .9, duration]}]
        for name in ('waveform', 'spectrum'):
            put(name, {'fixture_only': True, 'audio_sha256': audio_sha, 'range': [0, duration],
                'sample_rate': rate, 'frame_count': frames, 'method': 'synthetic fixture, no media analysis',
                'candidate_ranges': [[duration * .4, duration * .6]]})
        cues = []
        for sentence in doc('script')['sentences']:
            row = audit_rows.get(sentence['id'], {})
            spans = [row.get('output_spans', {}).get(ref, [output[ref]['start'], output[ref]['end']])
                     for ref in row.get('output_ids', []) if ref in output]
            if spans:
                cues.append({'start': min(span[0] for span in spans), 'end': max(span[1] for span in spans),
                             'text': sentence['text'] or 'synthetic fixture'})
        put('subtitles', {'fixture_only': True, 'audio_sha256': audio_sha, 'script_sha256': script_sha,
            'cues': cues or [{'start': 0, 'end': duration, 'text': 'synthetic subtitle fixture'}]})
        report = {'schema_version': 1, 'fixture_only': True, 'audio_sha256': audio_sha,
            'script_sha256': script_sha, 'reviewer': 'fixture-editor', 'method': 'synthetic, no listening performed',
            'word_comparison': {'normalization': 'punctuation_only_v1', 'sentences': words,
                'source_asr_sha256': assets['source_asr']['sha256'], 'output_asr_sha256': assets['output_asr']['sha256']},
            'boundaries': {'expected': expected, 'intra_sentence_scan_ranges': [[0, duration]],
                'scan_waveform_asset': 'waveform',
                'checked': [{**item, 'waveform_asset': 'waveform', 'spectrum_asset': 'spectrum',
                    'checked_by': 'fixture-editor', 'observation': 'fixture unchanged boundary',
                    'pause_decision': 'retain', 'reason': 'fixture semantic pause', 'issue_ids': []} for item in expected]},
            'review_binding': {'audio_sha256': audio_sha, 'subtitle_asset': 'subtitles',
                'subtitle_sha256': assets['subtitles']['sha256'], 'timeline_duration': duration, 'sample_rate': rate}}
        put('second_pass_report', report)
        record['second_pass'] = {'asset': 'second_pass_report'}

    def replace_asset(self, assets, name, value):
        path = self.root / assets[name]['path']
        path.write_text(json.dumps(value, ensure_ascii=False), encoding='utf-8')
        assets[name]['sha256'] = hashlib.sha256(path.read_bytes()).hexdigest()

    def refresh_basis(self, record):
        basis = {k: record['assets'][k]['sha256'] for k in record['comparison_basis']}
        record['comparison_basis'] = basis
        for check in record['checks'].values(): check['basis'] = dict(basis)
        self.refresh_second_pass(record)

    def check(self, record):
        self.assertTrue(MODULE.is_file(), 'Dedicated evidence gate is missing')
        spec = importlib.util.spec_from_file_location('fine_edit_gate_tested', MODULE)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        return mod.evaluate(record, self.root)

    def test_complete_evidence_is_candidate_not_accepted(self):
        result = self.check(self.fixture())
        self.assertEqual(result['status'], 'ready_for_listening')
        self.assertFalse(result['can_claim_complete'])

    def test_missing_script_and_partial_rows_block(self):
        for key, value in [('script_complete', False), ('rows', [])]:
            record = self.fixture(); record[key] = value
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_changed_audio_or_missing_file_invalidates_evidence(self):
        record = self.fixture()
        (self.root / 'edited.json').write_text('changed', encoding='utf-8')
        self.assertEqual(self.check(record)['status'], 'blocked')
        (self.root / 'edited.json').unlink()
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_unaccounted_output_and_duplicate_rows_block(self):
        record = self.fixture(); record['rows'][0]['output_ids'] = []
        self.assertEqual(self.check(record)['status'], 'blocked')
        record = self.fixture(); record['rows'] *= 2
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_pending_text_issue_cannot_be_renamed_hearing(self):
        record = self.fixture()
        record['issues'] = [{'id': 'I01', 'kind': 'repeat', 'status': 'needs_listening',
                             'evidence': ['checks'], 'next_action': 'check repeat'}]
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_hearing_issue_requires_completed_triage(self):
        record = self.fixture()
        issue = {'id': 'I01', 'kind': 'hearing', 'status': 'needs_listening',
                 'severity': 'P2', 'output_range': [0, 1], 'symptom': 'seam doubt', 'question': 'Is the join natural?',
                 'triage': ['same version verified', 'context compared', 'source compared'],
                 'evidence': ['checks'], 'next_action': 'listen to seam', 'triage_complete': False}
        record['issues'] = [issue]
        self.assertEqual(self.check(record)['status'], 'blocked')
        issue['triage_complete'] = True
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')
        issue['severity'] = 'P0'
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_rehashing_new_audio_does_not_revalidate_old_checks(self):
        record = self.fixture(); self.replace_asset(record['assets'], 'edited', 'new audio')
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_empty_evidence_payloads_block_even_with_updated_hash(self):
        for name, value in [('source_asr', {}), ('edit_map', {}),
                            ('output_asr', {'segments': [{'id': 'U01', 'text': '', 'start': 0, 'end': 1}]})]:
            record = self.fixture(); self.replace_asset(record['assets'], name, value); self.refresh_basis(record)
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_duplicate_mapping_and_reverse_order_block(self):
        record = self.fixture()
        script = {'source': 'fixture', 'captured_at': 'test', 'version': 'v1',
                  'sentences': [{'id': 'S01', 'text': '一。'}, {'id': 'S02', 'text': '二。'}]}
        self.replace_asset(record['assets'], 'script', script)
        row = dict(record['rows'][0]); row['sentence_id'] = 'S02'; record['rows'].append(row)
        self.refresh_basis(record)
        self.assertEqual(self.check(record)['status'], 'blocked')
        output = {'audio_sha256': record['assets']['edited']['sha256'],
                  'segments': [{'id': 'U01', 'text': '一', 'start': 0, 'end': 1}, {'id': 'U02', 'text': '二', 'start': 1, 'end': 2}]}
        self.replace_asset(record['assets'], 'output_asr', output)
        record['rows'][0]['output_ids'] = ['U02']; record['rows'][1]['output_ids'] = ['U01']
        self.refresh_basis(record)
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_closed_issue_without_resolution_evidence_blocks(self):
        record = self.fixture()
        record['issues'] = [{'id': 'I01', 'kind': 'repeat', 'status': 'resolved',
                             'evidence': [], 'resolution': 'fixed'}]
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_current_full_human_acceptance_required_for_complete_claim(self):
        record = self.fixture(); record['claim'] = 'complete'
        self.assertEqual(self.check(record)['status'], 'blocked')
        record['human_review'] = {'status': 'accepted', 'scope': 'full', 'reviewer': 'owner',
                                  'evidence': ['checks'], 'audio_sha256': record['assets']['edited']['sha256'],
                                  'script_sha256': record['assets']['script']['sha256']}
        self.assertEqual(self.check(record)['status'], 'accepted')
        record['human_review']['audio_sha256'] = '0' * 64
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_malformed_record_fails_closed(self):
        for record in ({}, {'schema_version': 1, 'assets': []}, None):
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_shared_asr_unit_requires_explicit_nonoverlapping_subintervals(self):
        record = self.fixture()
        script = {'source': 'fixture', 'captured_at': 'test', 'version': 'v1',
                  'sentences': [{'id': 'S01', 'text': '一。'}, {'id': 'S02', 'text': '二。'}]}
        self.replace_asset(record['assets'], 'script', script)
        # The structurally valid shared-unit case also has honest matching ASR text.
        self.replace_asset(record['assets'], 'output_asr', {'audio_sha256': record['assets']['edited']['sha256'],
            'segments': [{'id': 'U01', 'text': '一二', 'start': 0, 'end': 1}]})
        self.replace_asset(record['assets'], 'source_asr', {'audio_sha256': record['assets']['original']['sha256'],
            'segments': [{'id': 'R01', 'text': '一二', 'start': 0, 'end': 1}]})
        row = dict(record['rows'][0]); row['sentence_id'] = 'S02'
        record['rows'][0]['output_spans'] = {'U01': [0, .5]}
        row['output_spans'] = {'U01': [.5, 1]}; record['rows'].append(row)
        self.refresh_basis(record)
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')
        row['output_spans'] = {'U01': [.4, 1]}
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_cli_distinguishes_candidate_exit_zero_from_acceptance(self):
        self.assertTrue(MODULE.is_file())
        record = self.fixture(); path = self.root / 'audit.json'
        path.write_text(json.dumps(record), encoding='utf-8')
        command = [sys.executable, str(MODULE), '--record', str(path)]
        completed = subprocess.run(command, capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(completed.returncode, 0)
        self.assertFalse(json.loads(completed.stdout)['can_claim_complete'])
        record['script_complete'] = False; path.write_text(json.dumps(record), encoding='utf-8')
        completed = subprocess.run(command, capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(completed.returncode, 1)
        self.assertEqual(json.loads(completed.stdout)['status'], 'blocked')

    def test_null_text_and_asr_past_audio_mapping_block(self):
        for text, start, end in [(None, 0, 1), ('示例', 2, 3)]:
            record = self.fixture()
            data = {'audio_sha256': record['assets']['edited']['sha256'],
                    'segments': [{'id': 'U01', 'text': text, 'start': start, 'end': end}]}
            self.replace_asset(record['assets'], 'output_asr', data); self.refresh_basis(record)
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_unrelated_source_range_is_not_traceability(self):
        record = self.fixture(); record['rows'][0]['source_ranges'] = [[100, 101]]
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_empty_triage_entries_do_not_count_as_investigation(self):
        record = self.fixture()
        record['issues'] = [{'id': 'I01', 'kind': 'hearing', 'status': 'needs_listening', 'severity': 'P2',
                             'triage_complete': True, 'triage': ['', '', ''], 'output_range': [0,1],
                             'symptom': 'seam', 'question': 'natural?', 'next_action': 'listen', 'evidence': ['checks']}]
        self.assertEqual(self.check(record)['status'], 'blocked')

    def report(self, record):
        return json.loads((self.root / record['assets']['second_pass_report']['path']).read_text(encoding='utf-8'))

    def save_report(self, record, report):
        self.replace_asset(record['assets'], 'second_pass_report', report)

    def test_second_pass_missing_report_and_old_schema_block(self):
        record = self.fixture(); record.pop('second_pass')
        self.assertEqual(self.check(record)['status'], 'blocked')
        record = self.fixture(); (self.root / 'second_pass_report.json').unlink()
        self.assertEqual(self.check(record)['status'], 'blocked')
        record = self.fixture(); record['schema_version'] = 1
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_second_pass_missing_boundary_or_partial_scan_blocks(self):
        mutations = [
            lambda r: r['boundaries']['checked'].pop(1),
            lambda r: r['boundaries'].update(intra_sentence_scan_ranges=[[0, .4], [.5, 1]]),
            lambda r: r['boundaries'].update(intra_sentence_scan_ranges=[[0, .5]]),
            lambda r: r['boundaries']['checked'][1].update(observation=''),
            lambda r: r['boundaries']['checked'][1].update(checked_by=''),
            lambda r: r['boundaries']['checked'][1].update(pause_decision=True),
            lambda r: r['boundaries']['checked'][1].update(reason=''),
            lambda r: (r['boundaries']['expected'][0].update(range=[.1, .2]),
                       r['boundaries']['checked'][0].update(range=[.1, .2])),
        ]
        for mutate in mutations:
            record = self.fixture(); report = self.report(record); mutate(report); self.save_report(record, report)
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_second_pass_stale_internal_hashes_and_visual_ranges_block(self):
        cases = [('second_pass_report', 'audio_sha256', '0' * 64),
                 ('waveform', 'audio_sha256', '0' * 64), ('spectrum', 'audio_sha256', '0' * 64),
                 ('waveform', 'range', [0, .2]), ('spectrum', 'range', [.5, 1]),
                 ('subtitles', 'audio_sha256', '0' * 64), ('subtitles', 'script_sha256', '0' * 64)]
        for name, key, value in cases:
            record = self.fixture()
            data = json.loads((self.root / record['assets'][name]['path']).read_text(encoding='utf-8'))
            data[key] = value; self.replace_asset(record['assets'], name, data)
            if name == 'subtitles':
                report = self.report(record)
                report['review_binding']['subtitle_sha256'] = record['assets']['subtitles']['sha256']
                self.save_report(record, report)
            self.assertEqual(self.check(record)['status'], 'blocked')

    def test_second_pass_actual_differences_cannot_be_omitted_or_left_pending(self):
        for declare_difference in (False, True):
            record = self.fixture()
            self.replace_asset(record['assets'], 'output_asr', {'audio_sha256': record['assets']['edited']['sha256'],
                'segments': [{'id': 'U01', 'text': '示列', 'start': 0, 'end': 1}]})
            self.refresh_basis(record)
            report = self.report(record)
            if declare_difference:
                report['word_comparison']['sentences'][0]['differences'] = [{
                    'id': 'D01', 'kind': 'substitution', 'expected': '例', 'observed': '列',
                    'script_range': [1, 2], 'output_range': [1, 2], 'status': 'pending',
                    'resolution': None, 'issue_id': 'I01', 'evidence': ['checks']}]
                self.save_report(record, report)
            result = self.check(record)
            self.assertEqual(result['status'], 'blocked')
            self.assertTrue(any('word difference' in error for error in result['errors']))

    def test_second_pass_content_issue_downgrade_needs_resolution_proof(self):
        record = self.fixture()
        issue = {'id': 'I01', 'kind': 'hearing', 'severity': 'P2', 'status': 'needs_listening',
            'original_kind': 'word_omission', 'original_severity': 'P1', 'triage_complete': True,
            'triage': ['same version checked', 'source compared', 'script compared'],
            'symptom': 'fixture word omission', 'question': 'word missing?', 'next_action': 'listen',
            'output_range': [0, 1], 'evidence': ['checks']}
        record['issues'] = [issue]
        self.assertEqual(self.check(record)['status'], 'blocked')
        issue.update(status='false_positive', resolution='fixture investigation disproved the initial classification')
        self.assertEqual(self.check(record)['status'], 'blocked')
        issue['resolution_evidence'] = ['checks']
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')

    def test_second_pass_valid_fixture_and_resolved_actual_diff_remain_candidates(self):
        record = self.fixture()
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')
        self.replace_asset(record['assets'], 'output_asr', {'audio_sha256': record['assets']['edited']['sha256'],
            'segments': [{'id': 'U01', 'text': '示列', 'start': 0, 'end': 1}]})
        self.refresh_basis(record)
        record['issues'] = [{'id': 'I01', 'kind': 'asr_difference', 'status': 'false_positive',
            'evidence': ['checks'], 'resolution': 'synthetic false-positive closure, no real speech judgment'}]
        report = self.report(record)
        report['word_comparison']['sentences'][0]['differences'] = [{
            'id': 'D01', 'kind': 'substitution', 'expected': '例', 'observed': '列',
            'script_range': [1, 2], 'output_range': [1, 2], 'status': 'false_positive',
            'issue_id': 'I01', 'resolution': 'synthetic closure only', 'evidence': ['checks']}]
        self.save_report(record, report)
        result = self.check(record)
        self.assertEqual(result['status'], 'ready_for_listening')
        self.assertFalse(result['can_claim_complete'])

    def test_second_pass_deleting_expected_and_checked_cannot_hide_real_candidates_or_subtitle_joins(self):
        for use_subtitle_boundary in (False, True):
            record = self.fixture(); report = self.report(record)
            report['boundaries']['expected'] = [x for x in report['boundaries']['expected'] if x['kind'] != 'intra_sentence']
            report['boundaries']['checked'] = [x for x in report['boundaries']['checked'] if x['kind'] != 'intra_sentence']
            if use_subtitle_boundary:
                # Independent subtitle joins remain required even with a zero-candidate scan.
                waveform = json.loads((self.root / 'waveform.json').read_text(encoding='utf-8'))
                waveform['candidate_ranges'] = []
                self.replace_asset(record['assets'], 'waveform', waveform)
                self.replace_asset(record['assets'], 'subtitles', {'audio_sha256': record['assets']['edited']['sha256'],
                    'script_sha256': record['assets']['script']['sha256'],
                    'cues': [{'start': 0, 'end': .4, 'text': '示'}, {'start': .6, 'end': 1, 'text': '例'}]})
                report['review_binding']['subtitle_sha256'] = record['assets']['subtitles']['sha256']
            self.save_report(record, report)
            result = self.check(record)
            self.assertEqual(result['status'], 'blocked')
            target = 'subtitle boundary omitted' if use_subtitle_boundary else 'waveform candidate omitted'
            self.assertTrue(any(target in error for error in result['errors']))

    def test_second_pass_subtitles_must_be_in_order_without_overlap(self):
        for cues in ([{'start': .6, 'end': 1, 'text': '后'}, {'start': 0, 'end': .4, 'text': '前'}],
                     [{'start': 0, 'end': .6, 'text': '前'}, {'start': .4, 'end': 1, 'text': '后'}]):
            record = self.fixture()
            self.replace_asset(record['assets'], 'subtitles', {'audio_sha256': record['assets']['edited']['sha256'],
                'script_sha256': record['assets']['script']['sha256'], 'cues': cues})
            report = self.report(record)
            report['review_binding']['subtitle_sha256'] = record['assets']['subtitles']['sha256']
            self.save_report(record, report)
            result = self.check(record)
            self.assertEqual(result['status'], 'blocked')
            self.assertIn('second pass: subtitle cues are reversed or overlapping', result['errors'])


    def test_confirmed_pronunciation_error_cannot_close_on_matching_asr(self):
        record = self.fixture()
        record['issues'] = [{'id':'P1', 'kind':'pronunciation', 'confirmed_pronunciation_error':True,
            'status':'false_positive', 'resolution':'ASR text matches script', 'evidence':['checks']}]
        self.assertEqual(self.check(record)['status'], 'blocked')

    def test_pronunciation_correction_must_bind_changed_audio(self):
        record = self.fixture()
        proof = {'input_audio_sha256': record['assets']['edited']['sha256'],
            'output_audio_sha256': record['assets']['edited']['sha256'],
            'expected_reading':'mei2 shou1', 'method':'phonetic_resynthesis',
            'synthesis_text':'梅收', 'context_reason':'not yet put away'}
        record['assets']['pronunciation_fix']={'path':'pronunciation_fix.json'}
        self.replace_asset(record['assets'], 'pronunciation_fix', proof)
        record['issues']=[{'id':'P1','kind':'pronunciation','confirmed_pronunciation_error':True,
            'status':'resolved','resolution':'new phonetic hint', 'evidence':['pronunciation_fix'],
            'correction_asset':'pronunciation_fix'}]
        self.assertEqual(self.check(record)['status'], 'blocked')
        proof['input_audio_sha256']='0'*64
        self.replace_asset(record['assets'], 'pronunciation_fix', proof)
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')

    def test_required_pronunciation_review_must_cover_current_script(self):
        record = self.fixture(); record['pronunciation_review_required']=True
        self.assertEqual(self.check(record)['status'], 'blocked')
        record['pronunciation_review']={'asset':'pronunciation_review'}
        record['assets']['pronunciation_review']={'path':'pronunciation_review.json'}
        report={'script_sha256':record['assets']['script']['sha256'],
            'audio_sha256':record['assets']['edited']['sha256'], 'scan_complete':True,
            'reviewer':'fixture', 'sentences':[{'sentence_id':'S01','checks':[]} ]}
        self.replace_asset(record['assets'],'pronunciation_review',report)
        self.assertEqual(self.check(record)['status'],'ready_for_listening')
        report['sentences']=[]
        self.replace_asset(record['assets'],'pronunciation_review',report)
        self.assertEqual(self.check(record)['status'],'blocked')

    def faded_room_tone_map(self, record, **overrides):
        mapping = json.loads((self.root / record['assets']['edit_map']['path']).read_text(encoding='utf-8'))
        first = {'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 24000,
                 'out_start_sample': 0, 'out_end_sample': 24000, 'fade_out_samples': 240, 'fade_curve': 'equal_power'}
        bed = {'type': 'room_tone', 'raw_start_sample': 0, 'raw_end_sample': 4800, 'gain_db': -6,
               'out_start_sample': 24000, 'out_end_sample': 28800}
        second = {'type': 'source', 'raw_start_sample': 24000, 'raw_end_sample': 48000,
                  'out_start_sample': 28800, 'out_end_sample': 52800, 'fade_in_samples': 240, 'fade_curve': 'equal_power'}
        for key, value in overrides.items():
            target, field = key.split('__')
            {'first': first, 'bed': bed, 'second': second}[target][field] = value
        mapping['mapping'] = [first, bed, second]
        self.replace_asset(record['assets'], 'edit_map', mapping)
        self.refresh_basis(record)
        return record

    def test_declared_fades_and_room_tone_bed_are_valid_mapping(self):
        # Seams may be de-clicked with short fades and a same-recording noise bed instead of hard digital silence.
        record = self.faded_room_tone_map(self.fixture())
        self.assertEqual(self.check(record)['status'], 'ready_for_listening')

    def test_undeclared_or_impossible_processing_blocks(self):
        for overrides in ({'first__fade_curve': None}, {'bed__gain_db': None}, {'bed__gain_db': 3},
                          {'first__fade_out_samples': 30000}, {'bed__raw_start_sample': None},
                          {'bed__type': 'crossfade'}):
            record = self.faded_room_tone_map(self.fixture(), **overrides)
            self.assertEqual(self.check(record)['status'], 'blocked', overrides)


if __name__ == '__main__':
    unittest.main()
