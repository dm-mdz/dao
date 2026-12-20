import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'voice'))
from production_contract import derive, frames
from anchor_clock import rebind_report, resolve_plan
from projection import project
from align import align


def fixture():
    projection = project('甲乙丙丁', '@{first}甲@{hit!}乙@{/first}@{second}丙丁@{/second}', 'r1')
    evidence = {'schema': 'voice-evidence/1', 'audio_sha256': 'a' * 64, 'sample_rate': 16000, 'sample_count': 32000,
                'words': [{'text': ch, 'start': i * .5, 'end': (i + 1) * .5} for i, ch in enumerate('甲乙丙丁')]}
    alignment = align(projection, evidence)
    plan = {'fps': 30, 'scenes': [
        {'id': 's1', 'bounds': {'from_anchor': {'id': 'first', 'boundary': 'start'}, 'to_anchor': {'id': 'first', 'boundary': 'end'}}},
        {'id': 's2', 'bounds': {'from_anchor': {'id': 'second', 'boundary': 'start'}, 'to_anchor': {'id': 'second', 'boundary': 'end'}}}]}
    contract = {'schema': 'pyramid-production/1', 'events': [{'id': 'e1', 'scene_id': 's1', 'anchor': {'id': 'hit', 'boundary': 'start'},
        'offset_frames': 2, 'duration_frames': 3, 'target': 'x', 'action': 'reveal', 'reason': 'test', 'motion': 'contact',
        'sound': {'mode': 'cue', 'reason': 'contact', 'asset_id': 'tap', 'source_in_frame': 1, 'source_transient_frame': 3,
                  'duration_frames': 5, 'offset_frames': 0}}]}
    return contract, plan, alignment


class AnchorClockTests(unittest.TestCase):
    def test_contiguous_derived_scenes_and_sound_transient(self):
        c, p, a = fixture(); clock = derive(c, p, a)
        self.assertEqual(clock['duration_frames'], 60)
        self.assertEqual(clock['visual'][0]['frame'], 17)
        self.assertEqual(clock['audio'][0]['start_frame'], 15)
        self.assertEqual(clock['audio'][0]['transient_frame'], 17)
        self.assertEqual(clock['scenes'], [{'id': 's1', 'start_frame': 0, 'end_frame': 30}, {'id': 's2', 'start_frame': 30, 'end_frame': 60}])
        self.assertNotIn('start', p['scenes'][0])

    def test_exclusive_authored_time_and_missing_alignment(self):
        c, p, a = fixture(); c['events'][0]['local_frame'] = 5
        with self.assertRaisesRegex(ValueError, 'mutually exclusive'): derive(c, p, a)
        c, p, a = fixture(); p['scenes'][0]['start'] = 0
        with self.assertRaisesRegex(ValueError, 'mutually exclusive'): derive(c, p, a)
        c, p, a = fixture()
        with self.assertRaisesRegex(ValueError, 'alignment input required'): derive(c, p)

    def test_missing_duplicate_interpolated_and_outside_anchors(self):
        for mode in ('missing', 'duplicate', 'interpolated', 'outside'):
            c, p, a = fixture()
            if mode == 'missing': c['events'][0]['anchor']['id'] = 'gone'
            elif mode == 'duplicate': a['anchors'].append(copy.deepcopy(a['anchors'][0]))
            elif mode == 'interpolated': next(v for v in a['anchors'] if v['id'] == 'hit')['basis'] = 'interpolated'
            else: c['events'][0]['offset_frames'] = 100
            with self.subTest(mode=mode), self.assertRaises(ValueError): derive(c, p, a)

    def test_scene_gap_is_not_silently_filled(self):
        c, p, a = fixture(); p['scenes'][0]['bounds']['pad_after'] = 2
        with self.assertRaisesRegex(ValueError, 'coverage'): derive(c, p, a)

    def test_rebind_reports_event_and_scene_changes(self):
        c, p, a = fixture(); old = derive(c, p, a)
        c['events'][0]['offset_frames'] += 3
        new = derive(c, p, a); report = rebind_report(old, new)
        self.assertEqual(report['changes'][0]['delta_frames']['frame'], 3)
        self.assertEqual(report['rhythm_review'], 'pending')
        c, p, a = fixture(); p = resolve_plan(p, a)
        for scene in p['scenes']: scene.pop('resolved_from_bounds')
        p['scenes'][0]['end'] = 1.1; p['scenes'][1]['start'] = 1.1
        report = rebind_report(old, derive(c, p, a))
        self.assertEqual(len([x for x in report['changes'] if x['kind'] == 'scenes']), 2)


if __name__ == '__main__': unittest.main()
