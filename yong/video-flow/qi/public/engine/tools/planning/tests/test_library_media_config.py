"""Launcher contract for new library bindings; no production configuration is read."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location('library_workbench', Path(__file__).resolve().parents[2] / 'workbench.py')
workbench = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(workbench)


class LibraryMediaConfigTests(unittest.TestCase):
    def test_library_roots_and_assets_need_no_legacy_fallback(self):
        with tempfile.TemporaryDirectory() as directory:
            config = {'library_storage': {'library_root': directory, 'library_id': 'test-library',
                      'channels': {'channel-one': '栏目一'},
                      'shared_assets': {'channel-one': {'picture': '画面/原件.png', 'music': '声音/tone.wav'}}}}
            roots = workbench.project_roots(config)
            self.assertEqual(roots, {'channel-one': str(Path(directory) / '视频制作库/栏目一/各期工程')})
            libraries = workbench.project_libraries(config)
            self.assertEqual(libraries['channel-one']['assets']['music'], '声音/tone.wav')
            self.assertEqual(libraries['channel-one']['libraryId'], 'test-library')

    def test_shared_registry_cannot_authorize_unconfigured_channel_or_traversal(self):
        with tempfile.TemporaryDirectory() as directory:
            settings = {'library_root': directory, 'channels': {'one': '栏目一'}}
            for assets in ({'other': {'asset': 'x.png'}}, {'one': {'asset': '../other/x.png'}},
                           {'one': {'asset': 'C' + ':/x.png'}}, {'one': {'asset': 'x\\x.png'}}):
                with self.subTest(assets=assets), self.assertRaises(ValueError):
                    workbench.project_libraries({'library_storage': dict(settings, shared_assets=assets)})

    def test_existing_root_ids_survive_library_enrollment(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            config = {'project_storage': {'primary_root': (root / '视频制作库/栏目一/各期工程').as_posix(),
                                         'fallback_root': str(root / 'legacy-fallback')},
                      'library_storage': {'library_root': directory, 'channels': {'primary': '栏目一'}}}
            self.assertEqual(set(workbench.project_roots(config)), {'primary', 'fallback'})
            self.assertEqual(set(workbench.project_libraries(config)), {'primary'})

    def test_configured_library_parent_cannot_enclose_source(self):
        with self.assertRaises(ValueError):
            workbench.project_roots({'library_storage': {'library_root': str(workbench.ROOT.parent),
                                    'channels': {'one': '栏目一'}}})


if __name__ == '__main__':
    unittest.main()
