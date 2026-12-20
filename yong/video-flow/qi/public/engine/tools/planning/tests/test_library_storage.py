"""Isolated tests; no configured production library or credentials are read."""
import concurrent.futures
import importlib.util
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock


MODULE_PATH = Path(__file__).resolve().parents[1] / 'library_storage.py'
spec = importlib.util.spec_from_file_location('library_storage', MODULE_PATH)
storage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(storage)


class LibraryStorageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name).resolve()
        self.root = self.base / 'video-workflow2.0'
        self.root.mkdir()
        self.config = {'library_root': str(self.root)}
        self.channel = 'example-channel'
        self.episode = 'ep007_sample'

    def create(self, channel=None, episode=None):
        return storage.create_project(self.config, channel or self.channel, episode or self.episode)

    def paths(self):
        project = self.root / '视频制作库' / self.channel / '各期工程' / self.episode
        publish = self.root / '发布' / self.channel / self.episode
        shared = self.root / '视频制作库' / self.channel / '共用素材'
        return project, publish, shared

    def test_create_exact_layout_preserves_episode_and_stable_binding(self):
        result = self.create()
        project, publish, shared = self.paths()
        self.assertEqual({p.name for p in self.root.iterdir()}, {'视频制作库', '发布'})
        self.assertEqual({p.name for p in project.parent.parent.iterdir()}, {'共用素材', '各期工程'})
        self.assertEqual(result['projectDir'], str(project))
        self.assertEqual(result['publishDir'], str(publish))
        self.assertEqual(result['sharedAssetsDir'], str(shared))
        self.assertFalse((project / '发布').exists())
        self.assertEqual(result['binding']['episode'], self.episode)
        self.assertEqual(storage.inspect_project(self.config, self.channel, self.episode), result)
        self.assertEqual(storage.inspect_binding(self.config, result['binding']), result)
        self.assertNotEqual(self.create(episode='ep008_sample')['projectId'], result['projectId'])

    def test_shared_assets_reused_across_episodes_channels_are_isolated(self):
        first = self.create()
        marker = Path(first['sharedAssetsDir']) / '保留.txt'
        marker.write_text('original', encoding='utf-8')
        second = self.create(episode='ep009_sample')
        third = self.create(channel='second-channel')
        self.assertEqual(first['sharedAssetsDir'], second['sharedAssetsDir'])
        self.assertNotEqual(first['sharedAssetsDir'], third['sharedAssetsDir'])
        self.assertEqual(marker.read_text(encoding='utf-8'), 'original')

    def test_existing_project_or_publish_directory_never_counts_as_new(self):
        for occupied in self.paths()[:2]:
            with self.subTest(occupied=occupied):
                occupied.mkdir(parents=True)
                marker = occupied / '原件.txt'
                marker.write_text('keep', encoding='utf-8')
                with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
                    self.create()
                self.assertEqual(marker.read_text(encoding='utf-8'), 'keep')
                marker.unlink()
                occupied.rmdir()
        result = self.create()
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            self.create()
        self.assertEqual(storage.inspect_binding(self.config, result['binding']), result)

    def test_unreachable_root_never_created_or_falls_back(self):
        created = self.create()
        self.root.rename(self.base / 'offline-library')
        for operation in (
                lambda: self.create(),
                lambda: storage.inspect_project(self.config, self.channel, self.episode),
                lambda: storage.inspect_binding(self.config, created['binding'])):
            with self.assertRaisesRegex(ValueError, 'LIBRARY_ROOT_OFFLINE'):
                operation()
        self.assertFalse(self.root.exists())
        self.assertEqual({p.name for p in self.base.iterdir()}, {'offline-library'})

    def test_invalid_root_or_names_have_no_side_effects(self):
        for root in ('relative/path', '', None):
            with self.subTest(root=root), self.assertRaisesRegex(ValueError, 'LIBRARY_ROOT_INVALID'):
                storage.create_project({'library_root': root}, self.channel, self.episode)
        for name in ('', '.', '..', '../escape', 'a/b', 'a\\b', 'C:secret', 'x:ads',
                     'CON', 'con.txt', 'LPT1', 'COM¹', 'a"b', 'a*', 'a?', 'a|', 'a<',
                     'a>', 'a\n', 'a\x00', '.hidden', 'tail.', ' tail', 'tail ', 'x' * 101):
            for field in ('channel', 'episode'):
                with self.subTest(name=name, field=field), self.assertRaises(ValueError):
                    storage.create_project(self.config, name if field == 'channel' else self.channel,
                                           name if field == 'episode' else self.episode)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_source_root_descendant_and_parent_rejected_before_writes(self):
        source = self.base / 'source'
        (source / 'child').mkdir(parents=True)
        before = sorted(str(p.relative_to(self.base)) for p in self.base.rglob('*'))
        with mock.patch.object(storage._boundary, 'SOURCE_ROOT', source):
            for root in (source, source / 'child', self.base):
                with self.subTest(root=root), self.assertRaisesRegex(ValueError, 'LIBRARY_SOURCE_OVERLAP'):
                    storage.create_project({'library_root': str(root)}, self.channel, self.episode)
            self.assertEqual(sorted(str(p.relative_to(self.base)) for p in self.base.rglob('*')), before)
            # A neighboring media library is valid even when its name shares a prefix.
            neighbor = self.base / 'source-media'
            neighbor.mkdir()
            result = storage.create_project({'library_root': str(neighbor)}, self.channel, self.episode)
            self.assertTrue(Path(result['bindingFile']).is_file())

    def test_public_only_copy_enforces_its_own_source_boundary(self):
        public = self.base / 'public-only'
        target = public / 'qi/public/engine/tools/planning/library_storage.py'
        target.parent.mkdir(parents=True)
        shutil.copy2(MODULE_PATH, target)
        shutil.copy2(MODULE_PATH.parents[2] / 'source_boundary.py', target.parents[2] / 'source_boundary.py')
        copied_spec = importlib.util.spec_from_file_location('public_library_storage', target)
        copied = importlib.util.module_from_spec(copied_spec)
        copied_spec.loader.exec_module(copied)
        self.assertEqual(copied._boundary.SOURCE_ROOT, public)
        for root in (public, target.parent, self.base):
            with self.subTest(root=root), self.assertRaisesRegex(ValueError, 'LIBRARY_SOURCE_OVERLAP'):
                copied.create_project({'library_root': str(root)}, self.channel, self.episode)
            self.assertFalse((root / '视频制作库').exists())
        if os.name == 'nt':
            with self.assertRaisesRegex(ValueError, 'LIBRARY_SOURCE_OVERLAP'):
                copied.create_project({'library_root': str(public).upper()}, self.channel, self.episode)

    def test_incomplete_or_tampered_binding_fails_closed(self):
        result = self.create()
        binding_file = Path(result['bindingFile'])
        original = binding_file.read_text(encoding='utf-8')
        for content in ('{', '{}', json.dumps(dict(result['binding'], projectId='bad')),
                        json.dumps(dict(result['binding'], episode='第008期_别期'))):
            with self.subTest(content=content):
                binding_file.write_text(content, encoding='utf-8')
                with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_INVALID'):
                    storage.inspect_project(self.config, self.channel, self.episode)
        binding_file.write_text(original, encoding='utf-8')
        tampered = dict(result['binding'], projectId='00000000-0000-4000-8000-000000000000')
        with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_MISMATCH'):
            storage.inspect_binding(self.config, tampered)
        binding_file.unlink()
        with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_MISSING'):
            storage.inspect_project(self.config, self.channel, self.episode)
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            self.create()

    def test_binding_cannot_be_retargeted_to_another_root(self):
        result = self.create()
        other = self.base / 'other'
        other.mkdir()
        with self.assertRaisesRegex(ValueError, 'LIBRARY_IDENTITY_MISSING'):
            storage.inspect_binding({'library_root': str(other)}, result['binding'])
        self.assertEqual(list(other.iterdir()), [])

    def test_v2_identity_and_binding_use_library_id_not_machine_root(self):
        self.config['library_id'] = 'video-workflow-library-v2'
        result = self.create()
        identity = self.root / '视频制作库' / '.library-identity.json'
        self.assertEqual(json.loads(identity.read_text(encoding='utf-8')),
                         {'schemaVersion': 1, 'libraryId': 'video-workflow-library-v2'})
        self.assertEqual(result['binding']['schemaVersion'], 2)
        self.assertEqual(result['binding']['libraryId'], 'video-workflow-library-v2')
        self.assertNotIn('libraryRoot', result['binding'])

    def test_explicit_same_identity_and_project_id_resolve_under_current_root(self):
        result = self.create()
        # Simulate another machine's mount without accepting filesystem links:
        # the identity AND exact episode binding are deliberately duplicated.
        mounted = self.base / 'other-machine-mount'
        shutil.copytree(self.root, mounted)
        config = {'library_root': str(mounted), 'library_id': result['binding']['libraryId']}
        other = storage.inspect_binding(config, result['binding'])
        self.assertEqual(other['binding'], result['binding'])
        self.assertEqual(Path(other['projectDir']).relative_to(mounted),
                         Path(result['projectDir']).relative_to(self.root))
        self.assertEqual(storage.inspect_project(config, self.channel, self.episode), other)

    def test_matching_library_id_does_not_accept_different_project_identity(self):
        first = self.create()
        other = self.base / 'different-library'
        other.mkdir()
        config = {'library_root': str(other), 'library_id': first['binding']['libraryId']}
        second = storage.create_project(config, self.channel, self.episode)
        self.assertNotEqual(first['projectId'], second['projectId'])
        with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_MISMATCH'):
            storage.inspect_binding(config, first['binding'])

    def test_wrong_or_missing_library_identity_is_never_repaired_by_inspect(self):
        result = self.create()
        identity = self.root / '视频制作库' / '.library-identity.json'
        original = identity.read_text(encoding='utf-8')
        wrong_config = dict(self.config, library_id='different-library')
        for operation in (
                lambda: storage.inspect_project(wrong_config, self.channel, self.episode),
                lambda: storage.inspect_binding(wrong_config, result['binding']),
                lambda: storage.create_project(wrong_config, self.channel, 'ep008_sample')):
            with self.assertRaisesRegex(ValueError, 'LIBRARY_IDENTITY_MISMATCH'):
                operation()
        self.assertEqual(identity.read_text(encoding='utf-8'), original)
        identity.write_text(json.dumps({'schemaVersion': 1, 'libraryId': 'wrong-library'}), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'LIBRARY_IDENTITY_MISMATCH'):
            storage.inspect_binding(self.config, result['binding'])
        identity.unlink()
        with self.assertRaisesRegex(ValueError, 'LIBRARY_IDENTITY_MISSING'):
            storage.inspect_binding(self.config, result['binding'])
        self.assertFalse(identity.exists())

    def test_legacy_v1_binding_keeps_strict_original_root_without_identity(self):
        result = self.create()
        legacy = dict(result['binding'], schemaVersion=1, libraryRoot=str(self.root))
        del legacy['libraryId']
        Path(result['bindingFile']).write_text(json.dumps(legacy), encoding='utf-8')
        (self.root / '视频制作库' / '.library-identity.json').unlink()
        self.assertEqual(storage.inspect_binding(self.config, legacy)['binding'], legacy)
        other = self.base / 'legacy-copy'
        shutil.copytree(self.root, other)
        with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_MISMATCH'):
            storage.inspect_binding({'library_root': str(other)}, legacy)

    def test_invalid_configured_library_id_writes_nothing(self):
        for library_id in ('', '../wrong', 'spaces here', 123, None):
            with self.subTest(library_id=library_id), self.assertRaisesRegex(ValueError, 'LIBRARY_ID_INVALID'):
                storage.create_project(dict(self.config, library_id=library_id), self.channel, self.episode)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_missing_publish_or_shared_is_not_repaired_during_inspect(self):
        result = self.create()
        for key in ('publishDir', 'sharedAssetsDir'):
            missing = Path(result[key])
            missing.rmdir()
            with self.assertRaisesRegex(ValueError, 'LIBRARY_LAYOUT_INCOMPLETE'):
                storage.inspect_binding(self.config, result['binding'])
            self.assertFalse(missing.exists())
            missing.mkdir()

    def test_concurrent_same_episode_has_exactly_one_creator(self):
        barrier = threading.Barrier(8)

        def attempt(_):
            barrier.wait()
            try:
                return self.create()
            except FileExistsError:
                return None

        with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
            results = list(pool.map(attempt, range(8)))
        winners = [result for result in results if result is not None]
        self.assertEqual(len(winners), 1)
        self.assertEqual(storage.inspect_project(self.config, self.channel, self.episode), winners[0])

    def test_separate_processes_share_the_same_exclusive_episode_claim(self):
        config_file = self.base / 'machine.json'
        config_file.write_text(json.dumps(self.config), encoding='utf-8')
        command = [sys.executable, str(MODULE_PATH), '--config', str(config_file), 'create',
                   '--channel', self.channel, '--episode', self.episode]
        processes = [subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                     for _ in range(4)]
        outcomes = [(process.communicate(timeout=20), process.returncode) for process in processes]
        self.assertEqual(sum(code == 0 for _, code in outcomes), 1, outcomes)
        for (stdout, stderr), code in outcomes:
            if code == 0:
                result = json.loads(stdout)
                self.assertEqual(storage.inspect_project(self.config, self.channel, self.episode), result)
            else:
                self.assertEqual(code, 2, stderr)
                self.assertIn(b'PROJECT_EXISTS', stderr)

    def test_partial_creation_stays_unclaimed_and_is_never_reused(self):
        real_mkdir = Path.mkdir
        project, publish, _ = self.paths()

        def fail_publish(path, *args, **kwargs):
            if path == publish:
                raise OSError('simulated publish creation failure')
            return real_mkdir(path, *args, **kwargs)

        with mock.patch.object(Path, 'mkdir', fail_publish):
            with self.assertRaisesRegex(OSError, 'simulated'):
                self.create()
        self.assertTrue(project.is_dir())
        self.assertFalse(publish.exists())
        with self.assertRaisesRegex(FileExistsError, 'PROJECT_EXISTS'):
            self.create()
        with self.assertRaisesRegex(ValueError, 'LIBRARY_BINDING_MISSING'):
            storage.inspect_project(self.config, self.channel, self.episode)

    def make_directory_link(self, link, target):
        if os.name == 'nt':
            result = subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(target)],
                                    capture_output=True)
            if result.returncode:
                self.skipTest('Windows junction unavailable: ' + result.stderr.decode(errors='replace'))
        else:
            link.symlink_to(target, target_is_directory=True)
        self.addCleanup(lambda: link.rmdir() if os.name == 'nt' else link.unlink())

    def test_symlink_or_junction_ancestor_escape_is_rejected(self):
        outside = self.base / 'outside'
        outside.mkdir()
        link = self.root / '视频制作库'
        self.make_directory_link(link, outside)
        with self.assertRaisesRegex(ValueError, 'LIBRARY_PATH_UNSAFE'):
            self.create()
        self.assertEqual(list(outside.iterdir()), [])

    def test_root_link_and_nested_shared_link_are_rejected(self):
        alias = self.base / 'alias'
        self.make_directory_link(alias, self.root)
        with self.assertRaisesRegex(ValueError, 'LIBRARY_PATH_UNSAFE'):
            storage.create_project({'library_root': str(alias)}, self.channel, self.episode)
        result = self.create()
        shared = Path(result['sharedAssetsDir'])
        shared.rmdir()
        outside = self.base / 'outside'
        outside.mkdir()
        self.make_directory_link(shared, outside)
        with self.assertRaisesRegex(ValueError, 'LIBRARY_PATH_UNSAFE'):
            storage.inspect_binding(self.config, result['binding'])
        with self.assertRaisesRegex(ValueError, 'LIBRARY_PATH_UNSAFE'):
            self.create(episode='第010期_他期')
        self.assertEqual(list(outside.iterdir()), [])

    def test_cli_config_inside_private_directory_and_inspect_are_supported(self):
        private = self.base / 'checkout' / 'qi' / 'private'
        private.mkdir(parents=True)
        config_file = private / 'machine.json'
        config_file.write_text(json.dumps({'library_storage': self.config}), encoding='utf-8')
        command = [sys.executable, str(MODULE_PATH), '--config', str(config_file)]
        args = ['--channel', self.channel, '--episode', self.episode]
        create = subprocess.run(command + ['create'] + args, capture_output=True, encoding='utf-8')
        self.assertEqual(create.returncode, 0, create.stderr)
        first = json.loads(create.stdout)
        inspect = subprocess.run(command + ['inspect'] + args, capture_output=True, encoding='utf-8')
        self.assertEqual(inspect.returncode, 0, inspect.stderr)
        self.assertEqual(json.loads(inspect.stdout), first)
        from_binding = subprocess.run(command + ['inspect', '--binding', first['bindingFile']],
                                      capture_output=True, encoding='utf-8')
        self.assertEqual(from_binding.returncode, 0, from_binding.stderr)
        self.assertEqual(json.loads(from_binding.stdout), first)
        duplicate = subprocess.run(command + ['create'] + args, capture_output=True, encoding='utf-8')
        self.assertEqual(duplicate.returncode, 2)
        self.assertIn('PROJECT_EXISTS', duplicate.stderr)


if __name__ == '__main__':
    unittest.main()
