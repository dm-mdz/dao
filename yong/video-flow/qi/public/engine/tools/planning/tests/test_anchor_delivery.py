import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'voice'))
from test_production_cli import make_fixture, dump, update_asset, TOOL
from production_contract import canonical_hash
from projection import project
from align import align


class AnchorDeliveryTests(unittest.TestCase):
    def test_resolved_plan_survives_full_gate_and_record_hash_binding(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); c,p,assets,receipt,manifest=make_fixture(root)
            projection=project('甲','@{scene}甲@{/scene}','script1')
            alignment=align(projection,{'schema':'voice-evidence/1','audio_sha256':assets['narration']['sha256'],
                'sample_rate':16000,'sample_count':32000,'words':[{'text':'甲','start':0,'end':2}]})
            p['scenes'][0].pop('start');p['scenes'][0].pop('end')
            p['scenes'][0]['bounds']={'from_anchor':{'id':'scene','boundary':'start'},'to_anchor':{'id':'scene','boundary':'end'}}
            c['alignment_asset_id']='alignment'
            dump(root/'authored.json',p);dump(root/'alignment.json',alignment);dump(root/'production_plan.json',c)
            def command(name,plan,output,extra=()):
                return subprocess.run([sys.executable,'-B','-X','utf8',str(TOOL),name,'--root',str(root),'--contract',str(root/'production_plan.json'),
                    '--plan',str(root/plan),'--alignment',str(root/'alignment.json'),'--output',str(root/output),*extra],capture_output=True,text=True,encoding='utf-8',timeout=60)
            result=command('derive','authored.json','new-clock.json',['--resolved-plan-output',str(root/'resolved.json')])
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            resolved=json.loads((root/'resolved.json').read_text(encoding='utf-8'));clock=json.loads((root/'new-clock.json').read_text(encoding='utf-8'))
            self.assertNotIn('bounds',resolved['scenes'][0]);self.assertIn('resolved_from_bounds',resolved['scenes'][0])
            receipt['schedule_sha256']=canonical_hash(clock)
            for key,data in [('production_plan',c),('review_plan',resolved),('schedule',clock),('receipt',receipt)]:update_asset(root,manifest,key,data)
            manifest['assets'].append({'id':'alignment','path':'alignment.json','sha256':hashlib.sha256((root/'alignment.json').read_bytes()).hexdigest(),
                'inputs':{'narration':assets['narration']['sha256']}})
            byid={a['id']:a for a in manifest['assets']}
            byid['schedule']['inputs']={'alignment':byid['alignment']['sha256']}
            byid['render']['inputs']['schedule']=byid['schedule']['sha256'];dump(root/'assets.json',manifest)
            result=command('deliver','review_plan.json','delivery',['--assets',str(root/'assets.json'),'--receipt',str(root/'receipt.json'),'--reviews',str(root/'review_source.json')])
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertTrue((root/'delivery/production-gate.json').is_file())
            # Changed raw author timing is not accepted as an already registered derived plan.
            resolved['scenes'][0]['end']=1.5;dump(root/'review_plan.json',resolved)
            result=command('check','review_plan.json','unused',['--assets',str(root/'assets.json'),'--receipt',str(root/'receipt.json'),'--reviews',str(root/'review_source.json')])
            self.assertNotEqual(result.returncode,0)


if __name__=='__main__':unittest.main()
