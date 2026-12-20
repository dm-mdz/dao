import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from preview import preview

class PreviewTests(unittest.TestCase):
    def test_reuse_missing_and_request_limits_have_no_side_effects(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/'a';p.write_bytes(b'data');h=hashlib.sha256(b'data').hexdigest()
            c={'steps':[{'id':'reuse','outputs':{'a':h}},{'id':'build','inputs':{'absent':h}},{'id':'generate','request':{'service_id':'s','input':{'duration':7}}}]}
            before=list(Path(d).iterdir())
            report=preview(c,{'a':{'path':'a','sha256':h}},d,{'s':{'limits':{'maxDuration':6}}},{'s':{'basis':'per-second','unitPrice':2,'currency':'CNY','asOf':'2026-10-03','source':'fixture'}})
            self.assertEqual([r['action'] for r in report['rows']],['reuse','rebuild','external-request']);self.assertFalse(report['ready']);self.assertEqual(report['knownTotals'],{'CNY':14});self.assertEqual(list(Path(d).iterdir()),before)
    def test_unknown_price_is_not_zero_and_never_approves(self):
        with tempfile.TemporaryDirectory() as d:
            result=preview({'steps':[{'id':'a','request':{'service_id':'s','input':{}}}]},{},d,{'s':{}})
            self.assertEqual(result['unknownPriceRows'],['a']);self.assertEqual(result['knownTotals'],{});self.assertTrue(result['ready']);self.assertFalse(result['approved'])

    def test_list_assets_invalid_input_types_and_empty_request(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'a'; path.write_bytes(b'a'); digest = hashlib.sha256(b'a').hexdigest()
            result = preview({'steps':[{'id':'reuse','outputs':{'a':digest}}, {'id':'missing','request':{}}, {'id':'bad','request':{'service_id':'s','input':{'prompt':7,'references':2}}}]}, [{'id':'a','path':'a','sha256':digest}], d, {'s':{}})
            self.assertEqual(result['rows'][0]['action'], 'reuse')
            self.assertEqual(result['rows'][1]['action'], 'external-request')
            self.assertFalse(result['ready'])
            self.assertIn('prompt must be text', result['rows'][2]['issues'])
            self.assertIn('references must be an array', result['rows'][2]['issues'])
    def test_overflow_price_stays_unknown_and_disabled_service_is_not_ready(self):
        with tempfile.TemporaryDirectory() as d:
            result=preview({'steps':[{'id':'a','request':{'service_id':'s','input':{'duration':1e200}}}]},{},d,{'s':{'enabled':False}},{'s':{'basis':'per-second','unitPrice':1e200,'currency':'CNY','asOf':'2026-10-03','source':'fixture'}})
            self.assertEqual(result['unknownPriceRows'],['a'])
            self.assertFalse(result['ready'])
            self.assertFalse(result['approved'])

    def test_reuse_requires_current_transitive_asset_dependencies(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d); assets={}
            for key in ('a','b','c'):
                (root/key).write_text(key); assets[key]={'path':key,'sha256':hashlib.sha256(key.encode()).hexdigest(),'inputs':{}}
            assets['b']['inputs']={'a':'0'*64}; assets['c']['inputs']={'b':assets['b']['sha256']}
            contract={'steps':[{'id':'render','inputs':{'a':assets['a']['sha256']},'outputs':{'c':assets['c']['sha256']}},{'id':'consume','inputs':{'c':assets['c']['sha256']}}]}
            result=preview(contract,assets,root)
            self.assertEqual(result['rows'][0]['action'],'rebuild'); self.assertFalse(result['ready'])
            self.assertIn('missing or stale input: c',result['rows'][1]['issues'])
            assets['b']['inputs']['a']=assets['a']['sha256']
            self.assertEqual(preview(contract,assets,root)['rows'][0]['action'],'reuse')
            (root/'a').unlink()
            self.assertEqual(preview(contract,assets,root)['rows'][0]['action'],'rebuild')

    def test_step_dependencies_reject_missing_cycles_duplicates_and_invalid_lists(self):
        for steps in ([{'id':'a','depends_on':['absent']}], [{'id':'a','depends_on':['b']},{'id':'b','depends_on':['a']}], [{'id':'a'},{'id':'a'}], [{'id':'a','depends_on':'a'}]):
            with self.subTest(steps=steps), self.assertRaises(ValueError): preview({'steps':steps},{},Path.cwd())
        result=preview({'steps':[{'id':'b','depends_on':['a']},{'id':'a'}]},{},Path.cwd())
        self.assertTrue(result['ready']); self.assertEqual([r['id'] for r in result['rows']],['b','a'])

    def test_currency_total_overflow_stays_finite_and_marks_unaddable_row_unknown(self):
        price={'basis':'per-request','unitPrice':1e308,'currency':'CNY','asOf':'2026-10-03','source':'fixture'}
        result=preview({'steps':[{'id':str(i),'request':{'service_id':'s','input':{}}} for i in range(2)]},{},Path.cwd(),{'s':{}},{'s':price})
        self.assertEqual(result['knownTotals'],{'CNY':1e308}); self.assertEqual(result['unknownPriceRows'],['1'])
        self.assertTrue(result['totalIncomplete']);self.assertEqual(result['overflowCurrencies'],['CNY'])
        self.assertEqual(result['rows'][1]['estimate']['reason'],'price total overflow'); self.assertTrue(result['ready'])
        __import__('json').dumps(result,allow_nan=False)

    def test_missing_invalid_and_cyclic_recorded_inputs_are_not_reusable(self):
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);(root/'a').write_bytes(b'a');digest=hashlib.sha256(b'a').hexdigest()
            asset={'path':'a','sha256':digest,'inputs':{'missing':digest}};contract={'steps':[{'id':'render','outputs':{'a':digest}}]}
            self.assertEqual(preview(contract,{'a':asset},root)['rows'][0]['action'],'rebuild')
            asset['inputs']={'a':None}
            self.assertEqual(preview(contract,{'a':asset},root)['rows'][0]['action'],'rebuild')
            asset['inputs']={'a':digest}
            with self.assertRaisesRegex(ValueError,'asset dependency cycle'):preview(contract,{'a':asset},root)

if __name__=='__main__':unittest.main()
