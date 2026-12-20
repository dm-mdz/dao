"""Exercise the public asset checker and review handoff together."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import test_review_bundle


class ContractTests(unittest.TestCase):
    def test_actual_files_plan_fingerprint_and_stale_input(self):
        sample = test_review_bundle.BundleTests(); sample.setUp()
        repo = Path(__file__).resolve().parents[6]
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name, data in [('voice.wav', b'synthetic fixture'), ('video.mp4', b'container fixture')]:
                (root / name).write_bytes(data)
            (root / 'plan.json').write_text(json.dumps(sample.plan), encoding='utf-8')
            hashes = {name: hashlib.sha256((root / name).read_bytes()).hexdigest() for name in ['voice.wav', 'video.mp4', 'plan.json']}
            manifest = {'schema': 'revision-assets/1', 'output': 'video', 'assets': [
                {'id': 'voice', 'path': 'voice.wav', 'sha256': hashes['voice.wav'], 'inputs': {}, 'note': '带中文的实际资产说明'},
                {'id': 'video', 'path': 'video.mp4', 'sha256': hashes['video.mp4'], 'inputs': {'voice': hashes['voice.wav']}},
                {'id': 'review_plan', 'path': 'plan.json', 'sha256': hashes['plan.json'], 'inputs': {}}]}
            (root / 'assets.json').write_text(json.dumps(manifest), encoding='utf-8')
            command = [sys.executable, str(repo / 'qi/public/engine/tools/planning/review_bundle.py'), str(root / 'plan.json'), '--assets', str(root / 'assets.json'), '--root', str(root)]
            def run(name):
                return subprocess.run(command + ['--output', str(root / name)], capture_output=True, text=True, encoding='utf-8')
            good = run('good')
            self.assertEqual(good.returncode, 0, good.stdout + good.stderr)
            notes = json.loads((root / 'good/review-handoff.json').read_text('utf-8'))
            self.assertEqual(notes['fingerprint'], hashes['video.mp4'])
            self.assertEqual(notes['acceptance']['status'], 'pending')
            (root / 'plan.json').write_text(json.dumps({**sample.plan, 'duration': 5}), encoding='utf-8')
            bad = run('changed-plan')
            self.assertNotEqual(bad.returncode, 0)
            self.assertFalse((root / 'changed-plan').exists())
            (root / 'plan.json').write_text(json.dumps(sample.plan), encoding='utf-8')
            (root / 'voice.wav').write_bytes(b'new voice')
            self.assertNotEqual(run('stale-audio').returncode, 0)
            self.assertFalse((root / 'stale-audio').exists())


if __name__ == '__main__': unittest.main()
