"""Synthetic fixtures for the pre-render check and the spend ledger; no media, server or paid API."""
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parents[1]


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


render_check = load('render_check')
spend_ledger = load('spend_ledger')


def project():
    return {
        'id': 'p1', 'revision': 3, 'fps': 30, 'duration': 300,
        'assets': [{'id': 'img', 'kind': 'image'}, {'id': 'vo', 'kind': 'audio'}, {'id': 'vid', 'kind': 'video'}],
        'tracks': [{'id': 'v1', 'name': '画面', 'kind': 'visual'}, {'id': 'a1', 'name': '旁白', 'kind': 'audio'}],
        'clips': [
            {'id': 'c1', 'trackId': 'v1', 'assetId': 'img', 'start': 0, 'duration': 150},
            {'id': 'c2', 'trackId': 'v1', 'assetId': 'vid', 'start': 150, 'duration': 150},
            {'id': 'n1', 'trackId': 'a1', 'assetId': 'vo', 'start': 0, 'duration': 300},
        ],
        'sequences': [],
    }


class RenderCheckTest(unittest.TestCase):
    def test_clean_project(self):
        result = render_check.check(project())
        self.assertTrue(result['clean'])
        self.assertTrue(result['readOnly'])

    def test_gap_tail_and_overlap(self):
        p = project()
        p['clips'][1]['start'] = 180; p['clips'][1]['duration'] = 60   # gap 150-180, tail 240-300
        p['clips'][2]['duration'] = 330; p['duration'] = 330           # narration past picture
        p['clips'].append({'id': 'c3', 'trackId': 'v1', 'assetId': 'img', 'start': 200, 'duration': 20})
        kinds = [f['kind'] for f in render_check.check(p)['findings']]
        self.assertEqual(kinds.count('no_picture'), 2)
        self.assertIn('sound_after_picture', kinds)
        self.assertIn('same_track_overlap', kinds)

    def test_disabled_and_muted_clips_do_not_count(self):
        p = project()
        p['clips'][1]['enabled'] = False
        p['tracks'][1]['muted'] = True
        findings = render_check.check(p)['findings']
        self.assertEqual([f['kind'] for f in findings], ['no_picture'])
        self.assertEqual((findings[0]['start_frame'], findings[0]['end_frame']), (150, 300))

    def test_compound_with_picture_counts(self):
        p = project()
        p['sequences'] = [{'id': 's1', 'tracks': [{'id': 'sv', 'kind': 'visual'}],
                           'clips': [{'id': 'sc', 'trackId': 'sv', 'assetId': 'img', 'start': 0, 'duration': 150}]}]
        p['clips'][1] = {'id': 'c2', 'trackId': 'v1', 'sequenceId': 's1', 'start': 150, 'duration': 150}
        self.assertTrue(render_check.check(p)['clean'])

    def test_rejects_non_project_and_cli_exit_codes(self):
        with self.assertRaises(ValueError):
            render_check.check({'foo': 1})
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'p.json'
            path.write_text(json.dumps({'project': project()}), encoding='utf-8')
            ok = subprocess.run([sys.executable, str(HERE / 'render_check.py'), str(path)], capture_output=True)
            self.assertEqual(ok.returncode, 0)
            bad = project(); bad['clips'][0]['duration'] = 100
            path.write_text(json.dumps(bad), encoding='utf-8')
            self.assertEqual(subprocess.run([sys.executable, str(HERE / 'render_check.py'), str(path)], capture_output=True).returncode, 1)


def ledger():
    return {'schema': 'spend-ledger/1',
            'authorizations': [{'id': 'a1', 'services': ['img-svc'], 'uses': ['新增插图'], 'max_requests': 3,
                                'credit_limit': {'amount': 10, 'unit': 'CNY'}, 'evidence': '用户 2026-10-06 对话确认'}],
            'requests': [{'id': 'r1', 'authorization': 'a1', 'service': 'img-svc', 'use': '新增插图', 'status': 'done',
                          'quote': {'amount': 2, 'unit': 'CNY'}, 'actual': {'amount': 2.2, 'unit': 'CNY'}}]}


class SpendLedgerTest(unittest.TestCase):
    def test_clean_ledger(self):
        result = spend_ledger.check(ledger())
        self.assertFalse(result['blocked'])
        self.assertFalse(result['approved'])
        self.assertEqual(result['authorizations'][0]['spend_actual'], 2.2)

    def issues(self, data):
        return [i['message'] for i in spend_ledger.check(data)['issues']]

    def test_unauthorized_service_and_use(self):
        data = ledger(); data['requests'][0].update(service='video-svc', use='片头')
        messages = self.issues(data)
        self.assertTrue(any('不在授权' in m and 'video-svc' in m for m in messages))
        self.assertTrue(any('用途' in m for m in messages))

    def test_overrun_unknown_missing_quote_and_limits(self):
        data = ledger()
        data['requests'][0]['actual'] = {'amount': 3, 'unit': 'CNY'}          # > 2 * 1.3
        data['requests'] += [
            {'id': 'r2', 'authorization': 'a1', 'service': 'img-svc', 'use': '新增插图', 'status': 'unknown', 'quote': {'amount': 4, 'unit': 'CNY'}},
            {'id': 'r3', 'authorization': 'a1', 'service': 'img-svc', 'use': '新增插图', 'status': 'submitted'},
            {'id': 'r4', 'authorization': 'a1', 'service': 'img-svc', 'use': '新增插图', 'status': 'done', 'quote': {'amount': 4, 'unit': 'CNY'}},
        ]
        result = spend_ledger.check(data)
        text = ' '.join(i['message'] for i in result['issues'])
        self.assertTrue(result['blocked'])
        for expected in ('30%', '结果不明', '缺少提交前报价', '未记实际扣费', '超过上限', '超过额度'):
            self.assertIn(expected, text)

    def test_missing_authorization_and_schema_errors(self):
        data = ledger(); data['requests'][0]['authorization'] = 'none'
        self.assertTrue(any('没有对应的用户授权' in m for m in self.issues(data)))
        for broken in ({'schema': 'x'}, {**ledger(), 'authorizations': [{'id': 'a1', 'services': ['s']}]}):
            with self.assertRaises(ValueError):
                spend_ledger.check(broken)
        data = ledger(); data['requests'][0]['actual'] = {'amount': 1, 'unit': 'credits'}
        with self.assertRaises(ValueError):
            spend_ledger.check(data)


if __name__ == '__main__':
    unittest.main()
