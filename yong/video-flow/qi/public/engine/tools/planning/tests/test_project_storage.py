import json
import tempfile
import unittest
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3]))
from tools.planning.project_storage import create_project, inspect_binding


class ProjectStorageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.primary = self.base / 'primary'
        self.fallback = self.base / 'fallback'
        self.fallback.mkdir()
        self.config = {'project_storage': {'primary_root': str(self.primary), 'fallback_root': str(self.fallback)}}

    def test_primary_then_fallback_only_for_new_projects(self):
        self.primary.mkdir()
        first = create_project(self.config, '甲项目')
        self.assertEqual(first['rootId'], 'primary')
        self.assertEqual(Path(first['projectDir']), self.primary / '甲项目')
        self.assertTrue((self.primary / '甲项目' / '发布').is_dir())
        self.primary.rmdir() if not any(self.primary.iterdir()) else None
        self.primary.rename(self.base / 'offline')
        with self.assertRaisesRegex(ValueError, 'PROJECT_ROOT_OFFLINE'):
            inspect_binding(self.config, first['binding'])
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            create_project(self.config, '甲项目')
        second = create_project(self.config, '乙项目')
        self.assertEqual(second['rootId'], 'fallback')
        self.assertEqual(Path(second['projectDir']), self.fallback / '乙项目')
        (self.base / 'offline').rename(self.primary)
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            create_project(self.config, '乙项目')

    def test_duplicate_and_unsafe_names_never_overwrite(self):
        create_project(self.config, '同名')
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            create_project(self.config, '同名')
        for name in ('../escape', 'a/b', 'a\\b', '.', 'CON', 'x:secret', '.env', '同名.', '同名 '):
            with self.subTest(name=name), self.assertRaises(ValueError):
                create_project(self.config, name)


if __name__ == '__main__':
    unittest.main()
