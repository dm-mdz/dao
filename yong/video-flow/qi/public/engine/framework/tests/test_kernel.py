import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
SCRIPT = Path(__file__).resolve().parents[1] / 'workflow.py'

class CliCase(unittest.TestCase):
    script = SCRIPT

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def cli(self, *args, ok=True):
        p = subprocess.run([sys.executable, str(self.script), *map(str, args)], capture_output=True, text=True)
        if ok:
            self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        else:
            self.assertNotEqual(p.returncode, 0, p.stdout)
        self.assertTrue(p.stdout.strip(), 'CLI must return structured JSON: ' + p.stderr)
        return json.loads(p.stdout)

class KernelTests(CliCase):

    def release_fixture(self):
        release = self.root / 'data/framework-release'
        release.mkdir(parents=True)
        (release / 'code').write_text('release')

    def test_snapshot_rejects_environment_secret_files(self):
        source = self.root / 'release'
        source.mkdir()
        (source / '.env.local').write_text('API_KEY=private')
        self.cli('snapshot', '--source', source, '--store', self.root / 'store', '--tag', 'v', '--kind', 'framework', ok=False)
        self.assertFalse((self.root / 'store/tags/v.json').exists())

    def test_forged_manifest_paths_rejected_even_with_valid_digests(self):
        source = self.root / 'source'
        source.mkdir()
        (source / 'a').write_text('a')
        store = self.root / 'store'
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v', '--kind', 'pack')
        tag = store / 'tags/v.json'
        original = json.loads(tag.read_text())

        def sha(obj):
            return hashlib.sha256(json.dumps(obj, ensure_ascii=False, sort_keys=True, separators=(',', ':'), allow_nan=False).encode()).hexdigest()
        for bad in ['../escape', 'C' + ':/escape', '/absolute', 'dir\\escape', 'con.txt', 'trailing.', 'a:b']:
            data = json.loads(json.dumps(original))
            data['files'][0]['path'] = bad
            data['fingerprint'] = sha({'kind': data['kind'], 'files': data['files']})
            data.pop('manifest_digest')
            data['manifest_digest'] = sha(data)
            tag.write_text(json.dumps(data))
            self.cli('restore', '--store', store, '--tag', 'v', '--target', self.root / 'bad', ok=False)
            self.assertFalse((self.root / 'bad').exists())
        data = json.loads(json.dumps(original))
        data['files'].append({**data['files'][0], 'path': 'A'})
        data['fingerprint'] = sha({'kind': data['kind'], 'files': data['files']})
        data.pop('manifest_digest')
        data['manifest_digest'] = sha(data)
        tag.write_text(json.dumps(data))
        self.cli('restore', '--store', store, '--tag', 'v', '--target', self.root / 'bad', ok=False)

    def test_archive_immutable_restore_and_corrupt_object(self):
        source = self.root / 'source'
        source.mkdir()
        (source / '中文.txt').write_text('hello', encoding='utf-8')
        store = self.root / 'store'
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v1', '--kind', 'pack')
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v1', '--kind', 'pack')
        self.cli('verify', '--store', store, '--tag', 'v1')
        target = self.root / 'restore'
        self.cli('restore', '--store', store, '--tag', 'v1', '--target', target)
        self.assertEqual((target / '中文.txt').read_text(encoding='utf-8'), 'hello')
        (target / '中文.txt').write_text('edit')
        self.cli('verify', '--store', store, '--tag', 'v1')
        self.cli('restore', '--store', store, '--tag', 'v1', '--target', target, ok=False)
        (source / '中文.txt').write_text('changed')
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v1', '--kind', 'pack', ok=False)
        next((store / 'objects').iterdir()).write_bytes(b'corrupt')
        self.cli('verify', '--store', store, '--tag', 'v1', ok=False)

    def test_archive_rejects_traversal_and_overlap_and_locks(self):
        source = self.root / 'source'
        source.mkdir()
        (source / 'a').write_text('a')
        store = self.root / 'store'
        self.cli('snapshot', '--source', source, '--store', source / 'store', '--tag', 'v', '--kind', 'project', ok=False)
        (source / '.lock').write_text('busy')
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v', '--kind', 'project', ok=False)
        (source / '.lock').unlink()
        self.cli('snapshot', '--source', source, '--store', store, '--tag', 'v', '--kind', 'project')
        tag = store / 'tags/v.json'
        data = json.loads(tag.read_text())
        data['files'][0]['path'] = '../escape'
        tag.write_text(json.dumps(data))
        self.cli('restore', '--store', store, '--tag', 'v', '--target', self.root / 'bad', ok=False)
        self.assertFalse((self.root / 'escape').exists())
if __name__ == '__main__':
    unittest.main()
