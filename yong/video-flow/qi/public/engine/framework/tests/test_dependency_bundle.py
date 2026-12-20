import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from engine.archive import bundle
from engine.common import WorkflowError
import revision


class DependencyBundleTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name);self.project=self.root/'episode';self.project.mkdir()
        self.old=self.root/'historic';self.old.mkdir();self.manifest=self.project/'assets.json'
        self.assets=[]
        for name,folder,parents in [('old',self.old,{}),('edit',self.project,{'old':None}),('film',self.project,{'edit':None}),('unused',self.project,{})]:
            data=name.encode(); (folder/(name+'.dat')).write_bytes(data)
            digest=hashlib.sha256(data).hexdigest()
            inputs={p:next(a['sha256'] for a in self.assets if a['id']==p) for p in parents}
            self.assets.append({'id':name,'path':name+'.dat','root_id':'historic' if folder==self.old else 'project','sha256':digest,'inputs':inputs})
        self.roots=self.root/'roots.json';self.roots.write_text(json.dumps({'historic':str(self.old)}))
        self.save()
    def save(self): self.manifest.write_text(json.dumps({'schema':'revision-assets/1','output':'film','assets':self.assets}))
    def test_exact_closure_cross_history_and_portable_verification(self):
        result=bundle(self.manifest,self.project,self.root/'delivery',roots=self.roots)
        self.assertEqual(result['asset_ids'],['old','edit','film'])
        exported=json.loads((self.root/'delivery/revision-assets.json').read_text())
        self.assertTrue(revision.verify(exported,self.root/'delivery')['ok'])
        self.assertFalse(any(p.name=='unused.dat' for p in (self.root/'delivery').rglob('*')))
        self.assertNotIn(str(self.root),json.dumps(exported))
        with self.assertRaises(WorkflowError): bundle(self.manifest,self.project,self.root/'delivery',roots=self.roots)
    def test_manifest_only_copies_no_media(self):
        result=bundle(self.manifest,self.project,self.root/'list',manifest_only=True,roots=self.roots)
        self.assertFalse(result['media_copied']);self.assertFalse((self.root/'list/assets').exists())
        self.assertEqual({p.name for p in (self.root/'list').iterdir()},{'bundle.json','revision-assets.json'})
    def test_missing_and_stale_dependency_and_cycle_fail_before_publication(self):
        for failure in ('stale','missing','cycle','changed','escape','secret'):
            with self.subTest(failure=failure):
                backup=json.loads(json.dumps(self.assets))
                if failure=='stale': self.assets[1]['inputs']['old']='a'*64
                elif failure=='missing': self.assets[1]['inputs']['absent']='a'*64
                elif failure=='cycle': self.assets[0]['inputs']['film']=self.assets[2]['sha256']
                elif failure=='changed': self.assets[0]['sha256']='a'*64;self.assets[1]['inputs']['old']='a'*64
                elif failure=='escape': self.assets[0]['path']='../old.dat'
                else:
                    self.assets[0]['path']='secrets.json';(self.old/'secrets.json').write_text('old')
                self.save();target=self.root/failure
                with self.assertRaises((WorkflowError,ValueError)):bundle(self.manifest,self.project,target,roots=self.roots)
                self.assertFalse(target.exists());self.assets=backup;self.save()
    def test_unrelated_missing_asset_is_not_scanned_and_overlap_rejected(self):
        (self.project/'unused.dat').unlink()
        self.assertEqual(bundle(self.manifest,self.project,self.root/'clean',roots=self.roots)['asset_ids'],['old','edit','film'])
        with self.assertRaises(WorkflowError):bundle(self.manifest,self.project,self.project/'nested',roots=self.roots)


if __name__=='__main__':unittest.main()
