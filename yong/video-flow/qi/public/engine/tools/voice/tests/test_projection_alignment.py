import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
import wave

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from projection import project, validate_projection, digest, captions, srt, read_text
from align import align, remap, apply_overrides, wav_identity
from estimate import estimate


def evidence(text='甲乙丙', shift=0):
    return {'schema': 'voice-evidence/1', 'audio_sha256': 'a' * 64, 'sample_rate': 16000, 'sample_count': 64000,
            'words': [{'text': char, 'start': shift + i * .5 + .5, 'end': shift + i * .5 + .9, 'score': .9} for i, char in enumerate(text)]}


class ProjectionAlignmentTests(unittest.TestCase):
    def test_strict_master_and_newlines(self):
        master = '公元前260年。\r\n甲乙。'
        p = project(master, '公元前〔260｜二百六十〕年。||\r\n@{line}甲@{hit!}乙@{/line}。', 'r1')
        self.assertEqual(p['display_text'], master)
        self.assertEqual(p['spoken_text'], '公元前二百六十年。\r\n甲乙。')
        self.assertEqual(next(u for u in p['units'] if u['dual'])['display'], '260')
        with self.assertRaisesRegex(ValueError, 'differs'): project(master, p['annotated_text'].replace('\r\n', '\n'), 'r1')
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'master'; path.write_bytes(master.encode())
            self.assertEqual(read_text(path), master)

    def test_invalid_markers_rejected(self):
        for annotation in ('@{x!}甲@{x!}', '@{x}甲', '甲@{x!}', '〔甲｜〕', '〔甲｜@{x!}甲〕', '||甲', '甲@{/x}'):
            with self.subTest(annotation=annotation), self.assertRaises(ValueError): project('甲', annotation, 'r1')

    def test_altered_projection_rejected(self):
        p = project('甲', '甲', 'r1'); p['spoken_text'] = '乙'
        with self.assertRaises(ValueError): validate_projection(p)

    def test_dual_block_and_caption_text(self):
        p = project('260年。好。', '〔260｜二百六十〕年。||好。', 'r1')
        a = align(p, evidence('二百六十年好'))
        rows = captions(p, a)
        self.assertEqual([r['text'] for r in rows], ['260年。', '好。'])
        self.assertEqual(rows[0]['words'][0]['text'], '260')
        self.assertEqual(rows[0]['words'][0]['start'], .5)
        self.assertEqual(rows[0]['words'][0]['end'], 2.4)
        self.assertIn('00:00:00,500 --> 00:00:02,900\n260年。', srt(rows))

    def test_omission_is_interpolated_and_captions_block(self):
        p = project('甲乙丙', '@{a}甲@{/a}@{b!}乙丙', 'r1')
        e = evidence(); e['words'].pop(1)
        a = align(p, e)
        self.assertEqual(a['units'][1]['basis'], 'interpolated')
        self.assertEqual(a['anchors'][1]['basis'], 'interpolated')
        with self.assertRaises(ValueError): captions(p, a)

    def test_coarse_word_split_is_not_measured_per_character(self):
        p = project('甲乙', '甲乙', 'r1'); e = evidence('甲'); e['words'][0]['text'] = '甲乙'
        a = align(p, e)
        self.assertTrue(all(u['basis'] == 'interpolated' for u in a['units']))

    def test_evidence_binding_and_invalid_clock(self):
        p = project('甲', '甲', 'r1')
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'sample.wav'
            with wave.open(str(path), 'wb') as w: w.setparams((1, 2, 16000, 0, 'NONE', '')); w.writeframes(b'\0\0' * 64000)
            e = {**evidence('甲'), **wav_identity(path)}
            self.assertEqual(align(p, e, path)['audio_sha256'], e['audio_sha256'])
            e['audio_sha256'] = 'b' * 64
            with self.assertRaises(ValueError): align(p, e, path)
        for times in ((2, 1), (-1, .3), (0, float('nan')), (0, 5)):
            e = evidence('甲'); e['words'][0].update(start=times[0], end=times[1])
            with self.assertRaises(ValueError): align(p, e)

    def test_edit_map_shift_deletion_and_override_invalidation(self):
        p = project('甲乙丙', '@{word}甲@{/word}乙丙', 'r1'); a = align(p, evidence())
        override = {'schema': 'alignment-override/1', 'audio_sha256': a['audio_sha256'], 'script_version': 'r1',
                    'projection_sha256': digest(p), 'anchors': [{'id': 'word', 'frame_start': 6, 'frame_end': 27, 'reason': 'manual check', 'checked_by': 'test'}]}
        fixed = apply_overrides(a, override)
        m = {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64, 'sample_rate': 16000, 'mapping': [
            {'type': 'silence', 'out_start_sample': 0, 'out_end_sample': 1600},
            {'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 64000, 'out_start_sample': 1600, 'out_end_sample': 65600}]}
        b = remap(fixed, m)
        self.assertEqual(b['units'][0]['sample_start'], a['units'][0]['sample_start'] + 1600)
        self.assertEqual(b['anchors'][0]['sample_start'], a['anchors'][0]['sample_start'] + 1600)
        self.assertEqual(b['override_status'], 'invalidated-audio-change')
        with self.assertRaises(ValueError): apply_overrides(b, override)
        m['mapping'] = [{'type': 'source', 'raw_start_sample': 16000, 'raw_end_sample': 64000, 'out_start_sample': 0, 'out_end_sample': 48000}]
        b = remap(a, m)
        self.assertEqual(b['units'][0]['basis'], 'removed')
        self.assertTrue(b['removed'])

    def test_reject_mapping_overlap_and_duplicate_override(self):
        p = project('甲', '@{x}甲@{/x}', 'r1'); a = align(p, evidence('甲'))
        m = {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64, 'sample_rate': 16000, 'mapping': [
            {'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 32000, 'out_start_sample': 0, 'out_end_sample': 32000},
            {'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 32000, 'out_start_sample': 32000, 'out_end_sample': 64000}]}
        with self.assertRaises(ValueError): remap(a, m)
        change = {'id': 'x', 'frame_start': 3, 'frame_end': 9, 'reason': 'checked', 'checked_by': 'test'}
        with self.assertRaises(ValueError): apply_overrides(a, {'schema': 'alignment-override/1', 'audio_sha256': a['audio_sha256'],
            'script_version': 'r1', 'projection_sha256': digest(p), 'anchors': [change, change]})

    def test_remap_range_uses_retained_words_after_pause_removal(self):
        p = project('甲乙', '@{line}甲乙@{/line}', 'r1')
        e = evidence('甲乙'); e['words'][0].update(start=.5, end=1); e['words'][1].update(start=1.5, end=2)
        a = align(p, e)
        def edit(cut_start, cut_end, silence=0):
            parts = [{'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': cut_start,
                      'out_start_sample': 0, 'out_end_sample': cut_start}]
            if silence:
                parts.append({'type': 'silence', 'out_start_sample': cut_start, 'out_end_sample': cut_start + silence})
            parts.append({'type': 'source', 'raw_start_sample': cut_end, 'raw_end_sample': 64000,
                          'out_start_sample': cut_start + silence, 'out_end_sample': 64000 - cut_end + cut_start + silence})
            return {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64, 'sample_rate': 16000, 'mapping': parts}
        for silence in (0, 1600):
            with self.subTest(silence=silence):
                b = remap(a, edit(16000, 24000, silence))
                self.assertTrue(all(u['basis'] == 'measured' for u in b['units']))
                anchor = b['anchors'][0]
                self.assertEqual((anchor['basis'], anchor['sample_start'], anchor['sample_end']),
                                 ('measured', 8000, 24000 + silence))
                self.assertEqual(b['removed'], [])
        # Adjacent source pieces retain speech, while a real partial/whole-word cut invalidates the range.
        self.assertEqual(remap(a, edit(16000, 16000))['anchors'][0]['basis'], 'measured')
        for cut in ((15000, 24000), (16000, 25000), (24000, 32000)):
            with self.subTest(cut=cut):
                b = remap(a, edit(*cut))
                self.assertEqual(b['anchors'][0]['basis'], 'removed')
                self.assertNotIn('sample_start', b['anchors'][0])
                self.assertTrue(any(row['kind'] == 'anchors' and row['id'] == 'line' for row in b['removed']))
        stretched = edit(16000, 24000); stretched['mapping'][-1]['out_end_sample'] += 1
        with self.assertRaisesRegex(ValueError, 'source interval'): remap(a, stretched)

    def test_remap_range_override_invalidation_and_moment_cut_affinity(self):
        p = project('甲乙', '@{line}甲@{~before!}@{after!}乙@{/line}', 'r1')
        e = evidence('甲乙'); e['words'][0].update(start=.5, end=1); e['words'][1].update(start=1, end=1.5)
        a = align(p, e)
        override = {'schema': 'alignment-override/1', 'audio_sha256': a['audio_sha256'], 'script_version': 'r1',
                    'projection_sha256': digest(p), 'anchors': [{'id': 'line', 'frame_start': 0, 'frame_end': 60,
                    'reason': 'checked', 'checked_by': 'test'}]}
        parts = [{'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 16000, 'out_start_sample': 0, 'out_end_sample': 16000},
                 {'type': 'silence', 'out_start_sample': 16000, 'out_end_sample': 20000},
                 {'type': 'source', 'raw_start_sample': 16000, 'raw_end_sample': 64000, 'out_start_sample': 20000, 'out_end_sample': 68000}]
        b = remap(apply_overrides(a, override), {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64,
                  'sample_rate': 16000, 'mapping': parts})
        anchors = {row['id']: row for row in b['anchors']}
        self.assertEqual((anchors['line']['sample_start'], anchors['line']['sample_end']), (8000, 28000))
        self.assertEqual(anchors['before']['sample_start'], 16000)
        self.assertEqual(anchors['after']['sample_start'], 20000)
        self.assertEqual(b['override_status'], 'invalidated-audio-change')
        self.assertNotIn('timing_source', anchors['line'])

    def test_remap_range_keeps_inner_unit_evidence_and_consumer_clock(self):
        p = project('甲乙丙', '@{line}甲乙丙@{/line}', 'r1'); a = align(p, evidence())
        mapping = {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64, 'sample_rate': 16000, 'mapping': [
            {'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 14400, 'out_start_sample': 0, 'out_end_sample': 14400},
            {'type': 'source', 'raw_start_sample': 16000, 'raw_end_sample': 64000, 'out_start_sample': 14400, 'out_end_sample': 62400}]}
        b = remap(a, mapping)
        spec = importlib.util.spec_from_file_location('remap_anchor_clock', Path(__file__).resolve().parents[2] / 'planning/anchor_clock.py')
        consumer = importlib.util.module_from_spec(spec); spec.loader.exec_module(consumer)
        self.assertEqual(consumer.anchor_frame(b, {'id': 'line', 'boundary': 'start'}, 30), 15)
        self.assertEqual(consumer.anchor_frame(b, {'id': 'line', 'boundary': 'end'}, 30), 54)
        # Retaining both endpoints does not hide removal of an interior speech unit.
        mapping['mapping'][1].update(raw_start_sample=22400, out_end_sample=56000)
        c = remap(a, mapping)
        self.assertEqual([u['basis'] for u in c['units']], ['measured', 'removed', 'measured'])
        with self.assertRaisesRegex(ValueError, 'removed or only interpolated'): consumer.anchor_frame(c, 'line', 30)
        missing = evidence(); missing['words'].pop(1)
        c = remap(align(p, missing), {'source_sha256': a['audio_sha256'], 'sha256': 'b' * 64, 'sample_rate': 16000,
                  'mapping': [{'type': 'source', 'raw_start_sample': 0, 'raw_end_sample': 64000,
                               'out_start_sample': 0, 'out_end_sample': 64000}]})
        self.assertEqual(c['anchors'][0]['basis'], 'interpolated')
        with self.assertRaisesRegex(ValueError, 'removed or only interpolated'): consumer.anchor_frame(c, 'line', 30)

    def test_manual_frame_at_fractional_sample_boundary(self):
        p = project('甲', '@{hit!}甲', 'r1'); a = align(p, evidence('甲'))
        change = {'id': 'hit', 'frame_start': 1, 'frame_end': 1, 'reason': 'checked frame', 'checked_by': 'test'}
        override = {'schema': 'alignment-override/1', 'audio_sha256': a['audio_sha256'],
                    'script_version': 'r1', 'projection_sha256': digest(p), 'anchors': [change]}
        result = apply_overrides(a, override)
        anchor = result['anchors'][0]
        self.assertEqual((anchor['frame_start'], anchor['frame_end']), (1, 1))
        self.assertEqual(anchor['sample_start'], 533)
        self.assertEqual(anchor['timing_source'], 'manual-frame')
        for first, last in ((-1, -1), (150, 150), (1, 2)):
            change.update(frame_start=first, frame_end=last)
            with self.assertRaises(ValueError): apply_overrides(a, override)

    def test_duration_uses_measured_voice_and_is_never_alignment(self):
        p = project('甲乙丙', '甲乙丙', 'r1')
        calibration = {'schema': 'voice-calibration/1', 'voice_id': 'voice1', 'reference_sha256': 'b' * 64, 'samples': [
            {'basis': 'measured', 'audio_sha256': 'a' * 64, 'reference_sha256': 'b' * 64, 'spoken_text': '甲乙', 'duration_seconds': 1}]}
        result = estimate(p, calibration, 'voice1', .5)
        self.assertEqual(result['duration_seconds'], 2)
        self.assertEqual(result['alignment_status'], 'estimated')
        with self.assertRaises(ValueError): estimate(p, calibration, 'other')
        unbound = copy.deepcopy(calibration)
        unbound.pop('reference_sha256'); unbound['samples'][0].pop('reference_sha256')
        with self.assertRaises(ValueError): estimate(p, unbound, 'voice1')
        unbound = copy.deepcopy(calibration); unbound['samples'][0]['audio_sha256'] = 'g' * 64
        with self.assertRaises(ValueError): estimate(p, unbound, 'voice1')
        calibration['samples'] = []
        with self.assertRaises(ValueError): estimate(p, calibration, 'voice1')


if __name__ == '__main__': unittest.main()
