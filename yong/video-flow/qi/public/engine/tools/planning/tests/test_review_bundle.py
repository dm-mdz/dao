import copy
import unittest
from review_bundle import validate, make_handoff


class BundleTests(unittest.TestCase):
    def setUp(self):
        self.plan = {'schema': 'linked-review/1', 'fps': 30, 'duration': 4,
                     'phrases': [{'id': 'p1', 'text': '一句跨镜的解释', 'audio_asset': 'voice', 'start': 1, 'end': 3,
                                  'caption_start': .9, 'caption_end': 3.1}],
                     'scenes': [{'id': 's1', 'start': 0, 'end': 2, 'purpose': '提问', 'phrase_ids': ['p1'],
                                 'actions': [{'id': 'a1', 'start': .2, 'end': 1, 'description': '展开'}], 'transition': '承接问题', 'check_items': ['检查落点']},
                                {'id': 's2', 'start': 2, 'end': 4, 'purpose': '解释', 'phrase_ids': ['p1'],
                                 'actions': [], 'transition': '结束', 'check_items': ['检查静帧']}],
                     'handoff': {'summary': ['替换一句'], 'focus': [{'start': .5, 'end': 3.5, 'label': '听接句'}]}}

    def test_cross_scene_phrase_is_legal_and_does_not_edit_audio(self):
        before = copy.deepcopy(self.plan)
        validate(self.plan, {'voice'})
        self.assertEqual(before, self.plan)
        self.assertEqual(make_handoff(self.plan, 'a' * 64)['acceptance']['status'], 'pending')

    def test_missing_phrase_and_invalid_action_fail(self):
        self.plan['scenes'][0]['phrase_ids'] = ['missing']
        with self.assertRaises(ValueError): validate(self.plan, {'voice'})
        self.plan['scenes'][0]['phrase_ids'] = ['p1']
        self.plan['scenes'][0]['actions'][0]['end'] = 3
        with self.assertRaises(ValueError): validate(self.plan, {'voice'})

    def test_unknown_audio_gap_caption_overlap_and_uncovered_phrase_fail(self):
        for change in [lambda p: p['phrases'][0].update(audio_asset='wrong'),
                       lambda p: p['scenes'][1].update(start=2.5),
                       lambda p: p['phrases'].append({**p['phrases'][0], 'id': 'p2'}),
                       lambda p: p['scenes'][0].update(phrase_ids=[] ) or p['scenes'][1].update(phrase_ids=[])]:
            p = copy.deepcopy(self.plan); change(p)
            with self.assertRaises(ValueError): validate(p, {'voice'})


if __name__ == '__main__': unittest.main()
