"""Regression: a valid audit for A must never approve the actual voice B."""
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_fine_edit_gate as fixtures


class PreflightTests(unittest.TestCase):
    def setUp(self):
        self.fixture = fixtures.FineEditGateTests()
        self.fixture.setUp()
        self.addCleanup(self.fixture.tmp.cleanup)
        self.root = self.fixture.root
        self.record = self.fixture.fixture()
        self.record_path = self.root / 'audit.json'
        self.record_path.write_text(json.dumps(self.record), encoding='utf-8')
        self.audio = self.root / self.record['assets']['edited']['path']

    def run_check(self, audio=None, record=None, cues=None):
        path = Path(__file__).resolve().parents[1] / 'preflight.py'
        self.assertTrue(path.exists(), 'No actual-input handoff guard exists')
        spec = importlib.util.spec_from_file_location('tested_preflight', path)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        if cues is None:return module.check(record or self.record_path, audio or self.audio)
        return module.check(record or self.record_path, audio or self.audio, cues)

    def test_valid_audit_for_a_cannot_release_actual_b(self):
        other = self.root / 'retimed-audio.wav'
        other.write_bytes(b'a different actual narration input')
        self.assertEqual(self.run_check(other)['status'], 'blocked')

    def test_missing_audit_blocks_without_writing_any_file(self):
        before = sorted(str(p) for p in self.root.iterdir())
        self.assertEqual(self.run_check(record=self.root / 'absent.json')['status'], 'blocked')
        self.assertEqual(before, sorted(str(p) for p in self.root.iterdir()))

    def test_matching_candidate_is_not_human_acceptance(self):
        result = self.run_check()
        self.assertEqual(result['status'], 'ready_for_listening')
        self.assertFalse(result['can_claim_complete'])
        self.assertEqual(result['actual_audio_sha256'], hashlib.sha256(self.audio.read_bytes()).hexdigest())

    def test_current_hash_does_not_override_missing_second_pass(self):
        self.record.pop('second_pass')
        self.record_path.write_text(json.dumps(self.record), encoding='utf-8')
        self.assertEqual(self.run_check()['status'], 'blocked')

    def test_missing_actual_input_blocks(self):
        self.assertEqual(self.run_check(self.root / 'missing.wav')['status'], 'blocked')

    def test_changed_review_subtitles_block_despite_valid_voice(self):
        for cues in [[], [{'start':0,'end':.8,'text':'示例。'}], [{'start':0,'end':1,'text':'另一句'}]]:
            self.assertEqual(self.run_check(cues=cues)['status'], 'blocked')

    def test_matching_review_cues_are_bound_but_not_heard(self):
        result=self.run_check(cues=[{'start':0,'end':1,'text':'示例。'}])
        self.assertEqual(result['status'],'ready_for_listening')
        self.assertTrue(result['actual_subtitles_verified'])
        self.assertFalse(result['can_claim_complete'])


if __name__ == '__main__':
    unittest.main()
