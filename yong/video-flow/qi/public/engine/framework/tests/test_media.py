import json
import shutil
import subprocess
import sys
from pathlib import Path
from test_kernel import CliCase

class MediaTests(CliCase):
    def setUp(self):
        super().setUp()
        if not shutil.which('ffmpeg'): self.skipTest('ffmpeg unavailable')
        assets=self.root/'assets'; assets.mkdir()
        self.video=assets/'video.mp4'; self.voice=assets/'voice.wav'
        for args in [ ['-f','lavfi','-i','testsrc2=size=80x60:rate=30','-frames:v','40',str(self.video)], ['-f','lavfi','-i','sine=frequency=440:sample_rate=48000','-t','2',str(self.voice)]]:
            subprocess.run(['ffmpeg','-v','error','-y',*args],check=True,capture_output=True)
        self.manifest={'schema_version':1,'name':'fixture','fps':30,'width':96,'height':64,'recipe_id':'test','source_note':'authorized fixture','scenes':[{'id':i,'source':str(self.video),'start_frame':0,'duration_frames':16,'brightness':0.0} for i in ['s1','s2']], 'narration':{'source':str(self.voice),'start_frame':0},'mixes':[],'approvals':{'user_accepted':False}}
        self.input=self.root/'manifest.json'; self.project=self.root/'project'

    def create(self):
        self.input.write_text(json.dumps(self.manifest))
        return self.cli('create','--manifest',self.input,'--project',self.project)

    def test_non_square_pixels_preserve_display_aspect(self):
        subprocess.run(['ffmpeg','-v','error','-y','-f','lavfi','-i','color=c=white:size=80x60:rate=30','-vf','setsar=2/1','-frames:v','40',str(self.video)],check=True,capture_output=True)
        self.create(); self.cli('run','--project',self.project)
        frame=subprocess.run(['ffmpeg','-v','error','-i',str(self.project/'outputs/scenes/s1.mp4'),'-frames:v','1','-f','rawvideo','-pix_fmt','gray','-'],check=True,capture_output=True).stdout
        bright=[(x,y) for y in range(64) for x in range(96) if frame[y*96+x]>180]
        self.assertEqual((min(x for x,y in bright),max(x for x,y in bright)),(0,95))
        self.assertEqual((min(y for x,y in bright),max(y for x,y in bright)),(14,49))

    def test_non30fps_and_variable_frames_are_rejected(self):
        for vf,rate in [(None,'24'),("setpts='if(lt(N,20),N,20+(N-20)*2)/(30*TB)'",'30')]:
            args=['ffmpeg','-v','error','-y','-f','lavfi','-i',f'testsrc2=size=80x60:rate={rate}','-frames:v','40']
            if vf: args+=['-vf',vf,'-fps_mode','vfr']
            subprocess.run([*args,str(self.video)],check=True,capture_output=True)
            self.input.write_text(json.dumps(self.manifest))
            result=self.cli('create','--manifest',self.input,'--project',self.project,ok=False)
            self.assertIn('Unsupported',result['error']); self.assertFalse(self.project.exists())

    def test_completed_scene_preserves_start_timestamp(self):
        self.create(); self.cli('run','--project',self.project)
        state=json.loads((self.project/'state.json').read_text(encoding='utf-8'))
        scene=state['scenes']['s1']
        self.assertTrue(scene.get('started_at'))
        self.assertLessEqual(scene['started_at'],scene['completed_at'])

    def test_import_deduplicates_identical_bytes_across_extensions(self):
        alias=self.voice.with_suffix('.dat'); shutil.copyfile(self.voice,alias)
        self.manifest['mixes']=[{'source':str(alias),'start_frame':0,'gain':0.1}]
        self.create()
        self.assertEqual(len(list((self.project/'inputs').iterdir())),2)

    def test_replace_scene_preserves_duration_and_other_cache(self):
        self.create(); self.cli('run','--project',self.project)
        original=(self.project/'manifest.json').read_bytes()
        for extra in [ ['--scene','unknown','--start-frame','0'], ['--scene','s1','--start-frame','100'], ['--scene','s1','--start-frame','-1'] ]:
            self.cli('replace-scene','--project',self.project,'--source',self.video,'--reason','new shot',*extra,ok=False)
            self.assertEqual((self.project/'manifest.json').read_bytes(),original)
        replacement=self.video.parent/'replacement.mp4'
        subprocess.run(['ffmpeg','-v','error','-y','-f','lavfi','-i','color=c=blue:size=80x60:rate=30','-frames:v','40',str(replacement)],check=True,capture_output=True)
        self.cli('replace-scene','--project',self.project,'--scene','s1','--source',replacement,'--start-frame','2','--reason','new authored shot')
        m=json.loads((self.project/'manifest.json').read_text(encoding='utf-8')); before=json.loads(original)
        self.assertEqual(m['scenes'][1],before['scenes'][1]); self.assertEqual(m['narration'],before['narration']); self.assertEqual(m['scenes'][0]['duration_frames'],16)
        self.assertTrue((self.project/before['scenes'][0]['source']).exists())
        result=self.cli('run','--project',self.project)
        self.assertEqual(result['rendered_scenes'],['s1']); self.assertEqual(result['reused_scenes'],['s2'])

    def test_render_resume_revise_tamper_and_audio_invalidation(self):
        self.create(); result=self.cli('run','--project',self.project)
        self.assertEqual(result['rendered_scenes'],['s1','s2']); self.assertEqual(result['total_frames'],32)
        report=json.loads((self.project/'outputs/technical-report.json').read_text())
        self.assertEqual(report['video']['frames'],32); self.assertEqual(report['video']['width'],96)
        self.assertIsInstance(report['audio']['max_volume_dbfs'],float)
        result=self.cli('run','--project',self.project); self.assertEqual(result['reused_scenes'],['s1','s2'])
        self.cli('revise','--project',self.project,'--scene','s1','--brightness','0.1','--reason','brighter')
        result=self.cli('run','--project',self.project); self.assertEqual(result['rendered_scenes'],['s1']); self.assertEqual(result['reused_scenes'],['s2'])
        (self.project/'outputs/scenes/s2.mp4').write_bytes(b'bad cache')
        self.assertIs(self.cli('status','--project',self.project).get('cache_valid'),False)
        result=self.cli('run','--project',self.project); self.assertEqual(result['rendered_scenes'],['s2'])
        data=json.loads((self.project/'manifest.json').read_text()); voice=self.project/data['narration']['source']
        subprocess.run(['ffmpeg','-v','error','-y','-f','lavfi','-i','sine=frequency=880:sample_rate=48000','-t','2',str(voice)],check=True,capture_output=True)
        old=result['final_hash']; result=self.cli('run','--project',self.project)
        self.assertEqual(result['reused_scenes'],['s1','s2']); self.assertNotEqual(result['final_hash'],old)
        (self.project/'.lock').write_text('active')
        self.cli('run','--project',self.project,ok=False)

    def test_tool_version_participates_in_fingerprint(self):
        sys.path.insert(0,str(Path(self.script).parent))
        from engine import media
        from unittest.mock import patch
        before=media.fingerprint(); original=media.command
        def changed_version(args,log=None):
            result=original(args,log)
            if '-version' in args: result.stdout=result.stdout.replace(b' version ',b' version patched-',1)
            return result
        with patch.object(media,'command',side_effect=changed_version):
            self.assertNotEqual(before,media.fingerprint())

    def test_invalid_interval_nan_and_schema(self):
        self.manifest['narration']['gain']='1;malformed'
        self.input.write_text(json.dumps(self.manifest)); self.cli('create','--manifest',self.input,'--project',self.project,ok=False)
        self.manifest['narration'].pop('gain')
        self.manifest['scenes'][0]['duration_frames']=1000
        self.input.write_text(json.dumps(self.manifest)); self.cli('create','--manifest',self.input,'--project',self.project,ok=False)
        self.assertFalse(self.project.exists())
        self.manifest['scenes'][0]['duration_frames']=16; self.manifest['scenes'][0]['brightness']=float('nan')
        self.input.write_text(json.dumps(self.manifest)); self.cli('create','--manifest',self.input,'--project',self.project,ok=False)
        self.manifest['scenes'][0]['brightness']=0; self.manifest['schema_version']=2
        self.input.write_text(json.dumps(self.manifest)); self.cli('create','--manifest',self.input,'--project',self.project,ok=False)

    def test_cache_invalidates_when_execution_code_changes(self):
        # Keep the real five-layer package depth so sourceBoundary excludes the
        # copied source, not the temporary project's entire drive.
        framework=self.root/'source/qi/public/engine/framework'; framework.mkdir(parents=True)
        original=Path(self.script)
        shutil.copytree(original.parent/'engine',framework/'engine',ignore=shutil.ignore_patterns('__pycache__'))
        shutil.copyfile(original,framework/'workflow.py'); self.script=framework/'workflow.py'
        self.create(); self.cli('run','--project',self.project)
        code=framework/'engine/media.py'
        code.write_text(code.read_text(encoding='utf-8')+'\n# execution release changed\n',encoding='utf-8')
        result=self.cli('run','--project',self.project)
        self.assertEqual(result['rendered_scenes'],['s1','s2']); self.assertFalse(result['final_reused'])

    def test_failed_render_persists_failure_log_and_releases_lock(self):
        self.create()
        collision=self.project/'outputs/scenes/s2.pending.mp4'; collision.mkdir(parents=True)
        result=self.cli('run','--project',self.project,ok=False)
        self.assertIn('log:',result['error'])
        state=json.loads((self.project/'state.json').read_text(encoding='utf-8'))
        self.assertEqual(state['status'],'failed'); self.assertEqual(state['scenes']['s2']['status'],'failed'); self.assertEqual(state['scenes']['s1']['status'],'complete')
        self.assertTrue((self.project/'outputs/s2-ffmpeg.log').is_file()); self.assertFalse((self.project/'.lock').exists())
        collision.rmdir()
        resumed=self.cli('run','--project',self.project)
        self.assertEqual(resumed['rendered_scenes'],['s2']); self.assertEqual(resumed['reused_scenes'],['s1'])

    def test_loud_audio_is_flagged_for_manual_review(self):
        self.manifest['mixes']=[{'source':str(self.voice),'start_frame':0,'gain':2} for _ in range(8)]
        self.create(); result=self.cli('run','--project',self.project)
        self.assertEqual(result['technical_status'],'manual_review')
        report=json.loads((self.project/'outputs/technical-report.json').read_text())
        self.assertGreater(report['audio']['source_mix_peak_dbfs'],0)
