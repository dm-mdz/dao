"""Synthetic media only: each tool must find the defect it exists for, and stay quiet on clean input."""
import math
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import audio_seams  # noqa: E402
import mix_levels  # noqa: E402
import video_cadence  # noqa: E402
import review_package  # noqa: E402
import review_repeats  # noqa: E402
import video_motion  # noqa: E402

RATE = 48000
HAS_FFMPEG = bool(shutil.which('ffmpeg') and shutil.which('ffprobe'))


def tone(seconds, db=-20, fade_ms=0):
    n = int(seconds * RATE); amp = 10 ** (db / 20) * math.sqrt(2); f = int(fade_ms * RATE / 1000)
    out = []
    for i in range(n):
        g = 1.0
        if f:
            g = min(1.0, i / f, (n - 1 - i) / f)
        out.append(amp * g * math.sin(2 * math.pi * 220 * i / RATE))
    return out


def silence(seconds):
    return [0.0] * int(seconds * RATE)


def write_wav(path, samples):
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<h', max(-32767, min(32767, int(s * 32767)))) for s in samples))


@unittest.skipUnless(HAS_FFMPEG, 'ffmpeg required')
class QaToolTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def report(self, module, args):
        out = self.dir / 'r.json'
        code = module.main([*map(str, args), '--json', str(out)])
        import json
        return code, json.loads(out.read_text(encoding='utf-8'))

    def test_seams_finds_orphan_fragment_and_hard_cut(self):
        bad = self.dir / 'bad.wav'
        write_wav(bad, tone(1, fade_ms=10) + silence(.3) + tone(.05) + silence(.3) + tone(1) + silence(.5))
        code, r = self.report(audio_seams, [bad, '--fail-on', 'audible'])
        self.assertEqual(code, 1)
        self.assertGreaterEqual(r['summary']['audible_fragments'], 1)
        self.assertGreaterEqual(r['summary']['hard_cuts_out'], 1)
        frag = [c for c in r['candidates'] if c['kind'] == 'orphan_fragment'][0]
        self.assertAlmostEqual(frag['start'], 1.3, delta=0.03)

    def test_seams_clean_faded_speech_passes(self):
        good = self.dir / 'good.wav'
        write_wav(good, silence(.2) + tone(1, fade_ms=40) + silence(.4) + tone(1, fade_ms=40) + silence(.2))
        code, r = self.report(audio_seams, [good, '--fail-on', 'audible'])
        self.assertEqual(code, 0, r['candidates'])

    def test_motion_reports_frozen_stretch(self):
        clip = self.dir / 'v.mp4'
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'color=c=gray:s=320x180:d=3:r=30',
                        '-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=30', '-filter_complex',
                        '[0][1]concat=n=2:v=1', '-pix_fmt', 'yuv420p', str(clip)], check=True)
        code, r = self.report(video_motion, [clip, '--fail-on', 'static'])
        self.assertEqual(code, 1)
        self.assertGreaterEqual(r['summary']['longest_static_s'], 2.0)

    def test_cadence_flags_24_to_30_conversion(self):
        conv, native = self.dir / 'conv.mp4', self.dir / 'native.mp4'
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=24',
                        '-vf', 'fps=30', '-pix_fmt', 'yuv420p', str(conv)], check=True)
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=30',
                        '-pix_fmt', 'yuv420p', str(native)], check=True)
        code, r = self.report(video_cadence, [conv, '--expect-fps', 30])
        self.assertEqual(code, 1); self.assertGreater(r['repeat_ratio'], 0.1)
        code, r = self.report(video_cadence, [native, '--expect-fps', 30])
        self.assertEqual(code, 0, r['issues'])

    def test_mix_flags_inaudible_sfx_and_flat_music(self):
        nar, mus, sfx = self.dir / 'n.wav', self.dir / 'm.wav', self.dir / 's.wav'
        write_wav(nar, (tone(2, fade_ms=20) + silence(.5)) * 12)
        write_wav(mus, tone(30, db=-36))
        quiet_hits = []
        for _ in range(12):
            quiet_hits += tone(.1, db=-48, fade_ms=5) + silence(2.4)
        write_wav(sfx, quiet_hits)
        code, r = self.report(mix_levels, ['--narration', nar, '--music', mus, '--sfx', sfx])
        self.assertEqual(code, 1)
        self.assertEqual(r['sfx']['quiet_events'], r['sfx']['events'])
        self.assertTrue(any('moves only' in f for f in r['findings']))

    def test_mix_merges_fragments_into_one_event(self):
        nar, sfx = self.dir / 'n.wav', self.dir / 's.wav'
        write_wav(nar, tone(6))
        write_wav(sfx, silence(1) + tone(.2, db=-15) + silence(.05) + tone(.2, db=-30) + silence(4.55))
        code, r = self.report(mix_levels, ['--narration', nar, '--sfx', sfx])
        self.assertEqual(r['sfx']['raw_runs'], 2)
        self.assertEqual(r['sfx']['point_events'], 1)
        self.assertEqual(r['sfx']['quiet_events'], 0)

    def test_mix_finds_points_on_a_bed_and_no_false_gap(self):
        nar, sfx = self.dir / 'n.wav', self.dir / 's.wav'
        write_wav(nar, (tone(2, fade_ms=20) + silence(.5)) * 12)
        bed = tone(30, db=-45)
        for t in range(2, 30, 6):                      # loud hits every 6 s riding on the bed
            k = int(t * RATE)
            hit = tone(.15, db=-18, fade_ms=3)
            bed[k:k + len(hit)] = [x + y for x, y in zip(bed[k:k + len(hit)], hit)]
        write_wav(sfx, bed)
        code, r = self.report(mix_levels, ['--narration', nar, '--sfx', sfx])
        self.assertEqual(r['sfx']['bed_events'], 1)
        self.assertGreaterEqual(r['sfx']['point_events'], 4)
        self.assertEqual(r['sfx']['long_gaps_without_sfx'], [])

    def test_mix_plan_stacked_and_over_speech(self):
        nar, sfx, plan = self.dir / 'n.wav', self.dir / 's.wav', self.dir / 'p.json'
        write_wav(nar, tone(4, db=-25))
        write_wav(sfx, silence(1) + tone(.1, db=-10) + silence(.1) + tone(.1, db=-12) + silence(2.7))
        plan.write_text('[{"t": 1.0, "kind": "point"}, {"t": 1.2, "kind": "point"}]', encoding='utf-8')
        code, r = self.report(mix_levels, ['--narration', nar, '--sfx', sfx, '--sfx-plan', plan])
        self.assertEqual(r['sfx']['split'], 'plan')
        self.assertEqual(len(r['sfx']['stacked']), 1)
        self.assertGreaterEqual(len(r['sfx']['over_speech']), 1)


class ReviewRepeatTests(unittest.TestCase):
    def test_counts_only_user_items_and_marked_repeats(self):
        project = {'title': 'ep', 'reviews': [
            {'note': '杂音', 'messages': [{'role': 'ai', 'text': '〔重复:接缝杂音:第3次〕 原因…'}]},
            {'note': '画面不动', 'messages': []},
            {'note': '【补充评审·接缝】', 'messages': [{'text': '〔重复:接缝杂音:第3次〕'}]},
            {'note': 'R5 待整片评审确认', 'messages': []}]}
        row = review_repeats.episode_stats(project, review_repeats.DEFAULT_AI_PREFIX)
        self.assertEqual((row['user_issues'], row['repeats']), (2, 1))
        self.assertEqual(row['repeat_types'], {'接缝杂音': 1})


@unittest.skipUnless(HAS_FFMPEG, 'ffmpeg required')
class ReviewPackageTests(unittest.TestCase):
    def build(self, root, sfx_silent=False, extra=False, short_music=False):
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=30',
                        '-pix_fmt', 'yuv420p', '-an', str(root / 'picture.mp4')], check=True)
        write_wav(root / 'narration.wav', tone(3))
        write_wav(root / 'music.wav', tone(2.5 if short_music else 3, db=-30))
        write_wav(root / 'sfx.wav', silence(3) if sfx_silent else tone(3, db=-25))
        if extra:
            write_wav(root / 'narration_old.wav', tone(3))

    def test_clean_package_passes(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d); self.build(root)
            self.assertEqual(review_package.main([str(root), '--json', str(root.parent / 'rp.json')]), 0)

    def test_extra_silent_or_misaligned_fail(self):
        for kwargs in ({'sfx_silent': True}, {'extra': True}, {'short_music': True}):
            with tempfile.TemporaryDirectory() as d:
                root = Path(d); self.build(root, **kwargs)
                problems, _ = review_package.check_folder(root, 30, -60)
                self.assertTrue(problems, kwargs)

    def test_cutbuddy_muted_and_outside_audio_flagged(self):
        project = {'tracks': [{'id': 'a1', 'kind': 'audio', 'muted': False}, {'id': 'a2', 'kind': 'audio', 'muted': True}],
                   'assets': [{'id': 'n', 'kind': 'audio', 'path': 'review/narration.wav'},
                              {'id': 'old', 'kind': 'audio', 'path': 'audio/r7/music.wav'}],
                   'clips': [{'id': 'c1', 'trackId': 'a1', 'assetId': 'n', 'volume': 1},
                             {'id': 'c2', 'trackId': 'a2', 'assetId': 'old', 'volume': 1}]}
        problems = review_package.check_cutbuddy(project)
        self.assertEqual(len(problems), 2)


if __name__ == '__main__':
    unittest.main()
