import hashlib
import tempfile
import unittest
import wave
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import assemble


class AssemblyTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.parts = []
        for i, data in enumerate([b'\x01\x00\x02\x00\x03\x00', b'\x04\x00\x05\x00']):
            p = self.root / f'{i}.wav'
            with wave.open(str(p), 'wb') as w:
                w.setparams((1, 2, 16000, 0, 'NONE', 'not compressed')); w.writeframes(data)
            self.parts.append({'id': f'p{i}', 'path': p.name, 'sha256': hashlib.sha256(p.read_bytes()).hexdigest(),
                               'kind': 'recorded' if i == 0 else 'synthesized', 'in_sample': 1 if i == 0 else 0,
                               'out_sample': 3 if i == 0 else 2, 'gap_samples': 1 if i == 0 else 0})
        self.doc = {'schema': 'voice-assembly/1', 'parts': self.parts}

    def test_exact_selection_silence_and_synthetic_source_preserved(self):
        out = self.root / 'master.wav'
        report = assemble.build(self.doc, self.root, out)
        with wave.open(str(out), 'rb') as w: self.assertEqual(w.readframes(5), b'\x02\x00\x03\x00\x00\x00\x04\x00\x05\x00')
        self.assertTrue(report['samples_verified'])
        self.assertEqual(report['parts'][1]['kind'], 'synthesized')
        self.assertEqual(report['parts'][1]['start_sample'], 3)
        self.assertEqual(report['human_acceptance'], 'not_inferred')
        self.assertTrue(assemble.build(self.doc, self.root, out)['reused'])

    def test_stale_master_does_not_pass_and_is_not_overwritten(self):
        out = self.root / 'master.wav'; assemble.build(self.doc, self.root, out)
        before = out.read_bytes(); self.parts[0]['in_sample'] = 0
        with self.assertRaises(ValueError): assemble.build(self.doc, self.root, out)
        self.assertEqual(out.read_bytes(), before)

    def test_changed_source_and_invalid_range_fail(self):
        self.parts[0]['sha256'] = '0' * 64
        with self.assertRaises(ValueError): assemble.build(self.doc, self.root, self.root / 'bad.wav')
        self.parts[0]['sha256'] = hashlib.sha256((self.root / '0.wav').read_bytes()).hexdigest()
        self.parts[0]['out_sample'] = 999
        with self.assertRaises(ValueError): assemble.build(self.doc, self.root, self.root / 'bad.wav')


if __name__ == '__main__': unittest.main()
