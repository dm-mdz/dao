import tempfile
from pathlib import Path
import unittest
from reference_evidence import collect,locate,run,sha

class EvidenceTests(unittest.TestCase):
    def test_repeated_phrase_retains_all_hits_and_interpolation(self):
        units=[{'text':'甲乙','start':0,'end':1,'basis':'measured'},{'text':'甲乙','start':1,'end':2,'basis':'interpolated'}]
        self.assertEqual([h['basis'] for h in locate(units,'甲乙')],['measured','interpolated'])
    def test_actual_grid_and_cut_candidates_are_hash_bound(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);video=root/'source.mp4'
            run(['ffmpeg','-v','error','-f','lavfi','-i','color=red:s=320x180:r=30:d=1','-f','lavfi','-i','color=blue:s=320x180:r=30:d=1','-filter_complex','[0:v][1:v]concat=n=2:v=1:a=0','-c:v','libx264',str(video)])
            alignment={'source_media_sha256':sha(video),'units':[{'text':'AB','start':.5,'end':1.5}]}
            report=collect(video,alignment,root/'evidence','AB');self.assertEqual(len(report['frames']),3);self.assertTrue(any(.9<x<1.1 for x in report['cut_candidates']));self.assertFalse(report['cuts_confirmed'])
            with self.assertRaises(FileExistsError):collect(video,alignment,root/'evidence','AB')
            with self.assertRaises(ValueError):collect(video,{'source_media_sha256':'0'*64},root/'bad')
            beyond={'source_media_sha256':sha(video),'units':[{'display':'tail','start':1.5,'end':2.012,'basis':'measured'}]}
            with self.assertRaisesRegex(ValueError,'outside video'):collect(video,beyond,root/'beyond','tail')
            self.assertFalse((root/'beyond').exists())

    def test_unknown_timing_basis_is_not_promoted_and_display_units_stay_whole(self):
        self.assertEqual(locate([{'text':'AB','start':0,'end':1}],'AB')[0]['basis'],'unknown')
        units=[{'id':'u1','display':'260','text':'二百六十','start':1,'end':2,'basis':'measured'}, {'id':'u2','display':'个','text':'个','start':2,'end':3,'basis':'interpolated'}]
        hit=locate(units,'60')[0]
        self.assertEqual((hit['start'],hit['end'],hit['matched_display'],hit['exact_unit_match']),(1,2,'260',False))
        self.assertEqual(hit['unit_ids'],['u1']); self.assertEqual(locate(units,'260个')[0]['basis'],'interpolated')
        self.assertTrue(locate(units,'260')[0]['exact_unit_match']); self.assertEqual(locate(units,'二百六十'),[])

    def test_reversed_and_overlapping_unit_clocks_are_rejected(self):
        for units in ([{'text':'A','start':5,'end':6},{'text':'B','start':1,'end':2}], [{'text':'A','start':1,'end':3},{'text':'B','start':2,'end':4}]):
            with self.subTest(units=units), self.assertRaisesRegex(ValueError,'order|overlap'):locate(units,'AB')
        hits=locate([{'text':'AB','start':0,'end':1,'basis':'measured'},{'text':'AB','start':1,'end':2,'basis':'measured'}],'AB')
        self.assertEqual([(h['start'],h['end']) for h in hits],[(0,1),(1,2)])

if __name__=='__main__':unittest.main()
