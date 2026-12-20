import copy
import hashlib
import tempfile
import unittest
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import revision


class RevisionTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.doc = {'schema': 'revision-assets/1', 'output': 'video', 'assets': []}
        for name, deps in [('voice', []), ('mix', ['voice']), ('video', ['mix'])]:
            (self.root / name).write_bytes(name.encode())
            h = hashlib.sha256(name.encode()).hexdigest()
            inputs = {d: next(x['sha256'] for x in self.doc['assets'] if x['id'] == d) for d in deps}
            self.doc['assets'].append({'id': name, 'path': name, 'sha256': h, 'inputs': inputs})

    def test_current_chain_and_changed_voice_invalidate_downstream(self):
        self.assertTrue(revision.verify(self.doc, self.root)['ok'])
        (self.root / 'voice').write_bytes(b'new')
        report = revision.verify(self.doc, self.root)
        self.assertFalse(report['ok'])
        self.assertEqual(set(report['stale']), {'voice', 'mix', 'video'})

    def test_new_hash_cannot_revalidate_old_mix_inputs(self):
        old = copy.deepcopy(self.doc)
        (self.root / 'voice').write_bytes(b'new')
        self.doc['assets'][0]['sha256'] = hashlib.sha256(b'new').hexdigest()
        self.assertFalse(revision.verify(self.doc, self.root)['ok'])
        self.assertEqual(set(revision.impact(old, self.doc)), {'voice', 'mix', 'video'})

    def test_cycles_unknown_dependencies_and_escape_rejected(self):
        self.doc['assets'][0]['inputs'] = {'video': self.doc['assets'][2]['sha256']}
        with self.assertRaises(ValueError): revision.verify(self.doc, self.root)
        self.doc['assets'][0]['inputs'] = {'missing': '0' * 64}
        with self.assertRaises(ValueError): revision.verify(self.doc, self.root)
        self.doc['assets'][0]['inputs'] = {}
        self.doc['assets'][0]['path'] = '../outside'
        with self.assertRaises(ValueError): revision.verify(self.doc, self.root)


if __name__ == '__main__': unittest.main()
