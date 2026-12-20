"""Profile loading boundaries using only synthetic public data."""
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import test_production_gate as base


def sample_profile(contract, identity='fixture-profile'):
    roles = [row['role'] for row in contract['segments']]
    return {'schema': 'production-profile/1', 'id': identity,
            'ordered_roles': roles, 'required_roles': roles, 'role_requirements': {},
            'mode_field': 'layout', 'default_mode': 'default',
            'modes': {'default': {'segment_requirements': {}, 'role_requirements': {}}}}


class ProfileLoadingTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        base.ProductionGateTests.setUpClass()
        cls.api = base.ProductionGateTests.api

    def setUp(self):
        self.contract, self.plan, _ = base.fixture()
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)

    def write_profile(self, path, identity='fixture-profile'):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(sample_profile(self.contract, identity)), encoding='utf-8')

    def test_generic_does_not_read_a_private_configuration(self):
        with patch.object(Path, 'read_text', side_effect=AssertionError('unexpected file read')):
            self.assertIsNone(self.api.load_profile('generic', repository=self.root))
            self.api.structure(self.contract, self.plan)
        self.contract['segments'][0]['visual'] = ''
        with self.assertRaisesRegex(ValueError, 'missing decision'):
            self.api.structure(self.contract, self.plan)

    def test_selected_profile_missing_is_unavailable_not_generic(self):
        with self.assertRaisesRegex(ValueError, 'profile: selected configuration unavailable'):
            self.api.load_profile('fixture-profile', repository=self.root)

    def test_profile_id_must_be_a_single_directory_segment(self):
        for identity in ['../private', '/absolute', 'a/b', 'a\\b', 'C:drive', '', None]:
            with self.subTest(identity=identity), self.assertRaisesRegex(ValueError, 'single-segment'):
                self.api.load_profile(identity, repository=self.root)

    def test_selected_default_and_external_override_are_explicit(self):
        default = self.root / 'shi/public/fixture-profile/production-profile.json'
        self.write_profile(default)
        self.assertEqual(self.api.load_profile('fixture-profile', repository=self.root)['id'], 'fixture-profile')
        external = self.root / 'override.json'
        self.write_profile(external)
        loaded = self.api.load_profile('fixture-profile', external, repository=self.root / 'source')
        self.contract['profile'] = 'fixture-profile'
        self.api.structure(self.contract, self.plan, loaded)

    def test_configuration_cannot_escape_into_other_source_tiers(self):
        for relative, message in [
                ('qi/public/profile.json', 'repository configuration'),
                ('shi/public/other/production-profile.json', 'repository configuration'),
                ('shi/private/fixture-profile/production-profile.json', 'repository configuration'),
                ('shi/public/fixture-profile/../other/production-profile.json', 'parent traversal')]:
            path = self.root / relative
            with self.subTest(path=relative), self.assertRaisesRegex(ValueError, message):
                self.api.load_profile('fixture-profile', path, repository=self.root)

    def test_malformed_or_wrong_identity_configuration_is_not_absent(self):
        path = self.root / 'shi/public/fixture-profile/production-profile.json'
        self.write_profile(path, 'other')
        with self.assertRaisesRegex(ValueError, 'identity/schema'):
            self.api.load_profile('fixture-profile', repository=self.root)
        path.write_text('{', encoding='utf-8')
        with self.assertRaises(json.JSONDecodeError):
            self.api.load_profile('fixture-profile', repository=self.root)
        self.contract['profile'] = 'fixture-profile'
        invalid = sample_profile(self.contract)
        del invalid['modes']['default']['segment_requirements']
        with self.assertRaisesRegex(ValueError, 'profile:'):
            self.api.structure(self.contract, self.plan, invalid)


if __name__ == '__main__': unittest.main()
