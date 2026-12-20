"""Adopted methods remain readable without accepting unregistered install drift."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import production_gate as gate
import method_catalog


class AdoptedMethodTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.repo = Path(self.tmp.name) / 'repo'; self.repo.mkdir()
        self.episode = Path(self.tmp.name) / 'episode'; self.episode.mkdir()
        self.relative = 'shu/public/methods/example.md'
        self.source = self.repo / self.relative; self.source.parent.mkdir(parents=True)
        self.old = b'# Timing\nPreserve the adopted interpretation.\n'
        self.new = b'# Timing\nNew qualified technique, same method identity.\n'
        self.old_hash = hashlib.sha256(self.old).hexdigest()
        self.git('init', '-q'); self.git('config', 'user.name', 'Synthetic Test')
        self.git('config', 'user.email', 'synthetic@example.invalid')
        self.install(self.old); self.git('add', '.'); self.git('commit', '-qm', 'old method')
        self.commit = self.git('rev-parse', 'HEAD').strip()
        self.install(self.new)
        self.contract = {'methods': [{'id': 'timing-choice', 'source': self.relative, 'source_sha256': self.old_hash,
                                     'source_version': {'kind': 'git', 'commit': self.commit}}]}
        self.addCleanup(patch.stopall); patch.object(gate, 'REPO', self.repo).start()

    def git(self, *args):
        return subprocess.check_output(['git', '-c', 'safe.directory=' + self.repo.as_posix(), *args], cwd=self.repo,
                                       text=True, encoding='utf-8', stderr=subprocess.STDOUT)

    def install(self, data):
        self.source.write_bytes(data)
        (self.source.parent / 'index.json').write_text(json.dumps({'schema_version': 1, 'tier': 'public', 'entries': [
            {'id': 'example', 'path': self.relative, 'sha256': hashlib.sha256(data).hexdigest()}]}), encoding='utf-8')

    def test_exact_git_body_and_old_index_support_an_adopted_version(self):
        status = gate.methods_current(self.contract)
        self.assertEqual(status[0]['status'], 'adopted_older')
        self.assertEqual(status[0]['adopted_sha256'], self.old_hash)
        self.assertEqual(status[0]['source_version']['commit'], self.commit)

    def test_old_body_never_hides_current_install_drift(self):
        self.source.write_text('unregistered local edit', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'install|current|stale'):
            gate.methods_current(self.contract)

    def test_mutable_ref_or_missing_body_or_forged_hash_fail(self):
        method = self.contract['methods'][0]
        for version in ({'kind': 'git', 'commit': 'HEAD'}, {'kind': 'git', 'commit': '0' * 40},
                        {'kind': 'history', 'sha256': self.old_hash}):
            with self.subTest(version=version), self.assertRaises(ValueError):
                method['source_version'] = version; gate.methods_current(self.contract)
        method['source_version'] = {'kind': 'git', 'commit': self.commit}
        method['source_sha256'] = 'f' * 64
        with self.assertRaises(ValueError): gate.methods_current(self.contract)

    def test_project_snapshot_is_explicit_and_content_checked(self):
        snapshot = self.episode / 'production/methods/example.md'; snapshot.parent.mkdir(parents=True)
        snapshot.write_bytes(self.old)
        self.contract['methods'][0]['source_version'] = {'kind': 'snapshot', 'path': 'production/methods/example.md',
            'captured_at': '2026-10-02T10:00:00+08:00', 'reason': 'Adopted uncommitted method, frozen before work'}
        status = gate.methods_current(self.contract, self.episode)
        self.assertEqual(status[0]['status'], 'adopted_older')
        snapshot.write_bytes(b'tampered')
        with self.assertRaisesRegex(ValueError, 'hash|digest|fingerprint'):
            gate.methods_current(self.contract, self.episode)

    def test_removed_registration_is_rejected_even_with_exact_git_or_project_snapshot(self):
        snapshot = self.episode / 'adopted-method.md'
        snapshot.write_bytes(self.old)
        versions = ({'kind': 'git', 'commit': self.commit},
                    {'kind': 'snapshot', 'path': snapshot.name,
                     'captured_at': '2026-10-02T10:00:00+08:00',
                     'reason': 'Preserved actual adopted body before method retirement'})
        for version in versions:
            with self.subTest(kind=version['kind']):
                self.install(self.new)
                self.contract['methods'][0]['source_version'] = version
                self.assertEqual(gate.methods_current(self.contract, self.episode)[0]['status'],
                                 'adopted_older')
                index = self.source.parent / 'index.json'
                document = json.loads(index.read_text(encoding='utf-8'))
                document['entries'] = []
                index.write_text(json.dumps(document), encoding='utf-8')
                # Both the current file and exact historical evidence still exist;
                # removing only the registration must stop check/deliver adoption.
                self.assertTrue(self.source.is_file())
                self.assertEqual(snapshot.read_bytes(), self.old)
                with self.assertRaisesRegex(ValueError, 'current registration missing'):
                    gate.methods_current(self.contract, self.episode)

    def test_snapshot_cannot_escape_episode_or_be_a_directory(self):
        method = self.contract['methods'][0]
        for relative in ('../repo/shu/public/methods/example.md', str(self.source), '.', 'C' + ':\\outside.md'):
            method['source_version'] = {'kind': 'snapshot', 'path': relative,
                'captured_at': '2026-10-02T10:00:00+08:00', 'reason': 'synthetic'}
            with self.subTest(relative=relative), self.assertRaises(ValueError):
                gate.methods_current(self.contract, self.episode)

    def test_matching_current_method_needs_no_snapshot(self):
        self.contract['methods'][0].pop('source_version')
        self.contract['methods'][0]['source_sha256'] = hashlib.sha256(self.new).hexdigest()
        status = gate.methods_current(self.contract)
        self.assertEqual(status[0]['status'], 'current')

    def test_moving_route_to_public_keeps_old_entry_identity(self):
        relative, entry, commit = self.route()
        path = self.repo / 'shu/public/methods/legacy.md'
        (self.repo / relative).rename(path)
        entry.update(path=path.relative_to(self.repo).as_posix(), legacy_paths=[relative])
        public = self.source.parent / 'index.json'
        document = json.loads(public.read_text('utf-8'))
        document['entries'].append(entry)
        public.write_text(json.dumps(document), encoding='utf-8')
        (self.repo / 'shu/protected/methods/index.json').unlink()
        adopted = method_catalog.resolve_method(self.repo, relative)
        adopted['entry_source'] = relative  # Original project receipt is unchanged.
        result = method_catalog.validate_adopted_methods(self.repo, [adopted])
        self.assertEqual(result[0]['entry_status'], 'verified')
        self.assertEqual(result[0]['entry_source'], relative)
        self.assertEqual(result[0]['current_entry_source'], entry['path'])
        old_adoption = {'id': 'old-choice', 'source': relative, 'source_sha256': self.old_hash,
                        'source_version': {'kind': 'git', 'commit': commit}}
        historical = method_catalog.validate_adopted_methods(self.repo, [old_adoption])
        self.assertEqual(historical[0]['status'], 'adopted_older')
        self.assertEqual(historical[0]['source'], relative)

    def test_method_alias_cannot_shadow_another_current_definition(self):
        index_path = self.source.parent / 'index.json'
        document = json.loads(index_path.read_text('utf-8'))
        document['entries'][0]['legacy_paths'] = [self.relative]
        index_path.write_text(json.dumps(document), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'duplicated'):
            method_catalog.load_methods(self.repo)

    def test_historical_symlink_and_mismatched_registration_are_not_method_bodies(self):
        self.install(self.old); self.git('add', '.')
        blob = self.git('hash-object', self.relative).strip()
        self.git('update-index', '--cacheinfo', '120000,' + blob + ',' + self.relative)
        self.git('commit', '-qm', 'synthetic linked body')
        linked = self.git('rev-parse', 'HEAD').strip(); self.install(self.new)
        self.contract['methods'][0]['source_version']['commit'] = linked
        with self.assertRaisesRegex(ValueError, 'file|link'):
            gate.methods_current(self.contract)
        self.git('reset', '--mixed', self.commit)
        self.install(self.old)
        index_path = self.source.parent / 'index.json'
        index_data = json.loads(index_path.read_text('utf-8')); index_data['entries'][0]['id'] = 'different-method'
        index_path.write_text(json.dumps(index_data), encoding='utf-8'); self.git('add', '.'); self.git('commit', '-qm', 'different identity')
        self.contract['methods'][0]['source_version']['commit'] = self.git('rev-parse', 'HEAD').strip()
        self.install(self.new)
        with self.assertRaisesRegex(ValueError, 'identity'):
            gate.methods_current(self.contract)

    def route(self):
        relative = 'shu/protected/methods/legacy.md'; source = self.repo / relative
        source.parent.mkdir(parents=True); source.write_bytes(self.old)
        index_path = source.parent / 'index.json'
        entry = {'id': 'legacy', 'path': relative, 'sha256': self.old_hash}
        def save(): index_path.write_text(json.dumps({'schema_version': 1, 'tier': 'protected', 'entries': [entry]}), encoding='utf-8')
        save(); self.git('add', '.'); self.git('commit', '-qm', 'full legacy method')
        commit = self.git('rev-parse', 'HEAD').strip()
        source.write_bytes(b'# Compatibility route\nRead the public method.\n')
        entry.update(sha256=hashlib.sha256(source.read_bytes()).hexdigest(), canonical_method=self.relative + '#timing')
        save()
        return relative, entry, commit

    def test_route_resolves_to_real_method_and_route_hash_cannot_stand_for_body(self):
        relative, route, _ = self.route()
        resolved = method_catalog.resolve_method(self.repo, 'legacy')
        self.assertEqual(resolved['source'], self.relative)
        self.assertEqual(resolved['source_sha256'], hashlib.sha256(self.new).hexdigest())
        self.assertEqual(resolved['entry_id'], 'legacy'); self.assertEqual(resolved['entry_source'], relative)
        selected = {'methods': [{'id': 'chosen', **resolved}]}
        self.assertEqual(gate.methods_current(selected)[0]['entry_id'], 'legacy')
        selected['methods'][0].update(source=relative, source_sha256=route['sha256'])
        with self.assertRaisesRegex(ValueError, 'route|canonical'):
            gate.methods_current(selected)

    def test_legacy_complete_method_stays_adoptable_after_conversion_to_route(self):
        relative, _, commit = self.route()
        selected = {'methods': [{'id': 'chosen', 'source': relative, 'source_sha256': self.old_hash,
                                  'source_version': {'kind': 'git', 'commit': commit}}]}
        self.assertEqual(gate.methods_current(selected)[0]['status'], 'adopted_older')
        snapshot = self.episode / 'legacy-method.md'; snapshot.write_bytes(self.old)
        selected['methods'][0]['source_version'] = {'kind': 'snapshot', 'path': 'legacy-method.md',
            'captured_at': '2026-10-02T10:00:00+08:00', 'reason': 'Preserved actual full legacy body'}
        self.assertEqual(gate.methods_current(selected, self.episode)[0]['status'], 'adopted_older')
        self.source.write_bytes(b'unregistered canonical change')
        with self.assertRaisesRegex(ValueError, 'install|current'):
            gate.methods_current(selected)

    def test_invalid_route_and_entry_identity_cannot_hide_source_switch(self):
        relative, _, _ = self.route()
        selected = {'methods': [{'id': 'chosen', **method_catalog.resolve_method(self.repo, 'legacy')}]}
        selected['methods'][0]['entry_id'] = 'other'
        with self.assertRaisesRegex(ValueError, 'entry|identity'):
            gate.methods_current(selected)
        index_path = self.repo / 'shu/protected/methods/index.json'
        value = json.loads(index_path.read_text('utf-8'))
        for target in (relative, '../outside.md', 'shu/public/methods/missing.md'):
            value['entries'][0]['canonical_method'] = target
            index_path.write_text(json.dumps(value), encoding='utf-8')
            with self.subTest(target=target), self.assertRaises(ValueError):
                method_catalog.resolve_method(self.repo, 'legacy')

    def test_optional_entry_provenance_does_not_make_public_body_depend_on_protected_install(self):
        self.route()
        selected = {'methods': [{'id': 'chosen', **method_catalog.resolve_method(self.repo, 'legacy')}]}
        (self.repo / 'shu/protected/methods/index.json').unlink()
        result = gate.methods_current(selected)[0]
        self.assertEqual(result['source'], self.relative)
        self.assertEqual(result['entry_status'], 'optional_unavailable')


if __name__ == '__main__': unittest.main()
