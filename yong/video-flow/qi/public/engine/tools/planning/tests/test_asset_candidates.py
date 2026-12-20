"""Read-only shared-candidate resolution with isolated libraries and media."""
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

spec=importlib.util.spec_from_file_location('candidate_library',Path(__file__).resolve().parents[1]/'library_storage.py')
storage=importlib.util.module_from_spec(spec)
spec.loader.exec_module(storage)

class CandidateTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name).resolve();self.config={'library_root':str(self.root),'library_id':'fixture-library'}
        self.project=storage.create_project(self.config,'Column','Episode')
        self.media=Path(self.project['projectDir'])/'asset.png';self.media.write_bytes(b'fixture original')
        digest=hashlib.sha256(self.media.read_bytes()).hexdigest()
        self.catalog={'libraryId':'fixture-library','entries':[{'libraryProjectId':self.project['projectId'],'channel':'Column','episode':'Episode','projectRelative':'视频制作库/Column/各期工程/Episode'}],
          'sharedAssetCandidateSource':{'libraryProjectId':self.project['projectId'],'projectRelative':'视频制作库/Column/各期工程/Episode'},
          'sharedAssetCandidates':[{'id':'image','assetRelative':'asset.png','sha256':digest,'bytes':16,'purpose':'candidate'}]}
    def test_resolve_same_original_and_pinned_version_for_two_explicit_configs(self):
        result=storage.resolve_asset_candidate(self.config,self.catalog,'image')
        other={'library_storage':self.config.copy()}
        self.assertEqual(storage.resolve_asset_candidate(other,self.catalog,'image'),result)
        self.assertEqual(result['path'],str(self.media));self.assertFalse(result['accepted'])
        self.assertEqual(result['sha256'],self.catalog['sharedAssetCandidates'][0]['sha256'])
        self.assertEqual(list(Path(self.project['sharedAssetsDir']).iterdir()),[])
    def test_wrong_library_offline_or_changed_original_fails_without_fallback(self):
        with self.assertRaisesRegex(ValueError,'LIBRARY_ID_MISMATCH'):
            storage.resolve_asset_candidate({**self.config,'library_id':'different'},self.catalog,'image')
        with self.assertRaisesRegex(ValueError,'LIBRARY_ROOT_OFFLINE'):
            storage.resolve_asset_candidate({**self.config,'library_root':str(self.root/'missing')},self.catalog,'image')
        self.media.write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError,'ASSET_VERSION_MISMATCH'):storage.resolve_asset_candidate(self.config,self.catalog,'image')
    def test_escape_duplicate_identity_and_source_project_mismatch_fail(self):
        for relative in ['../outside.png', 'C' + ':/outside.png', '/outside.png', 'folder/../../outside.png']:
            value=copy.deepcopy(self.catalog);value['sharedAssetCandidates'][0]['assetRelative']=relative
            with self.assertRaisesRegex(ValueError,'ASSET_PATH_INVALID'):storage.resolve_asset_candidate(self.config,value,'image')
        duplicate=copy.deepcopy(self.catalog);duplicate['sharedAssetCandidates']*=2
        with self.assertRaisesRegex(ValueError,'ASSET_ID_INVALID'):storage.resolve_asset_candidate(self.config,duplicate,'image')
        value=copy.deepcopy(self.catalog);value['entries'][0]['libraryProjectId']='wrong'
        with self.assertRaisesRegex(ValueError,'ASSET_PROJECT_INVALID'):storage.resolve_asset_candidate(self.config,value,'image')

if __name__=='__main__':unittest.main()
