"""Unit tests for v1.6 upgrades:
1. tools_root/hfz45/stems_final.py (hero_sfx exemption + bg ducking + backward compat + true peak <= -1.5 dBTP)
2. engine_root/tools/qa/focus_trace.py (focus centroid, jump detection, short shot alert, sheet generation)
3. engine_root/tools/qa/mix_levels.py (lra_lu, music_range_db, flat_mix_alert & backward compat)
"""
import importlib.util
import json
import math
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import cv2
import numpy as np

QA_DIR = Path(__file__).resolve().parents[1]
TOOLS_HFZ = Path(__file__).resolve().parents[4] / 'tools' / 'hfz45'
sys.path.insert(0, str(QA_DIR))

import focus_trace  # noqa: E402
import mix_levels  # noqa: E402


def _load_stems_final():
    spec = importlib.util.spec_from_file_location('stems_final', TOOLS_HFZ / 'stems_final.py')
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _write_wav(path: Path, stereo: np.ndarray, sr: int = 48000):
    subprocess.run(
        ['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(sr), '-ac', '2', '-i', '-',
         '-c:a', 'pcm_s24le', str(path)],
        input=stereo.T.astype(np.float32).tobytes(),
        check=True,
    )


def _read_wav(path: Path, sr: int = 48000) -> np.ndarray:
    raw = subprocess.run(
        ['ffmpeg', '-v', 'error', '-i', str(path), '-f', 'f32le', '-ac', '2', '-ar', str(sr), '-'],
        capture_output=True, check=True,
    ).stdout
    return np.frombuffer(raw, np.float32).reshape(-1, 2).T.copy()


class TestStemsFinalHeroSfx(unittest.TestCase):
    def test_envelope_and_backward_compat(self):
        sf = _load_stems_final()
        sr = sf.SR
        n = 6 * sr
        keys = ['music', 'fx', 'bg', 'des']

        # Backward compat: no hero_sfx -> bg_duck_env is all 1.0, only no_duck exempts des
        exw, by_tr, bg_env, hero_cnt = sf.build_exempt_and_bg_duck(
            [{'t': 0.5, 't1': 1.2, 'cat': 'des', 'no_duck': True}],
            n, keys, True, sr
        )
        self.assertEqual(hero_cnt, 0)
        self.assertTrue(np.allclose(bg_env, 1.0))
        self.assertTrue(by_tr['des'][int(0.8 * sr)])
        self.assertFalse(by_tr['fx'][int(0.8 * sr)])

        # hero_sfx without explicit t1 (point SFX) + custom bg_duck_db
        exw2, by_tr2, bg_env2, hero_cnt2 = sf.build_exempt_and_bg_duck(
            [{'t': 2.0, 'cat': 'fx', 'hero_sfx': True},
             {'t': 4.0, 't1': 4.6, 'cat': 'fx', 'hero_sfx': True, 'bg_duck_db': -7.0}],
            n, keys, True, sr
        )
        self.assertEqual(hero_cnt2, 2)
        self.assertTrue(by_tr2['fx'][int(2.2 * sr)])
        self.assertFalse(by_tr2['bg'][int(2.2 * sr)])
        # At t=2.0s (start of hero), pre-duck 0.15s fade-in has reached -5 dB
        db_at_2 = 20.0 * math.log10(float(bg_env2[int(2.1 * sr)]))
        self.assertAlmostEqual(db_at_2, -5.0, delta=0.15)
        # Before pre-duck (t=1.7s) untouched 0 dB; after fade-out (t=3.3s) recovered 0 dB
        self.assertAlmostEqual(float(bg_env2[int(1.7 * sr)]), 1.0, delta=1e-4)
        self.assertAlmostEqual(float(bg_env2[int(3.3 * sr)]), 1.0, delta=1e-4)
        # Custom -7 dB at t=4.2s
        db_at_4 = 20.0 * math.log10(float(bg_env2[int(4.2 * sr)]))
        self.assertAlmostEqual(db_at_4, -7.0, delta=0.15)

    def test_end_to_end_hero_sfx_and_true_peak(self):
        sf = _load_stems_final()
        sr = sf.SR
        dur_s = 5
        n = dur_s * sr
        t = np.arange(n, dtype=np.float32) / sr

        with tempfile.TemporaryDirectory(prefix='test_sf_') as td:
            root = Path(td)
            (root / 'production').mkdir(parents=True)
            (root / 'production' / '本期决定.json').write_text(
                json.dumps({'channel': {'lufs': -14.0}}), encoding='utf-8'
            )
            stems_in = root / 'review' / 'v1' / 'stems_in'
            stems_in.mkdir(parents=True)

            # Narration speech + music + constant bg rain + hero horse neigh burst at 2.0-2.6s
            narr = np.vstack([0.16 * np.sin(2 * np.pi * 220 * t), 0.16 * np.sin(2 * np.pi * 220 * t)])
            music = np.vstack([0.05 * np.sin(2 * np.pi * 330 * t), 0.05 * np.sin(2 * np.pi * 330 * t)])
            bg = np.vstack([0.08 * np.sin(2 * np.pi * 120 * t), 0.08 * np.sin(2 * np.pi * 120 * t)])
            fx = np.zeros((2, n), dtype=np.float32)
            s0, s1 = int(2.0 * sr), int(2.6 * sr)
            fx[:, s0:s1] = 0.42 * np.sin(2 * np.pi * 880 * t[s0:s1])
            des = np.zeros((2, n), dtype=np.float32)

            for nm, arr in [('narration', narr), ('music', music), ('bg', bg), ('fx', fx), ('des', des)]:
                _write_wav(stems_in / f'{nm}.wav', arr, sr)

            # Run 1: with hero_sfx
            (stems_in / 'aud_log.json').write_text(
                json.dumps({'sfx': [{'t': 2.0, 't1': 2.6, 'cat': 'fx', 'hero_sfx': True, 'bg_duck_db': -6.0}]}),
                encoding='utf-8',
            )
            i_hero, tp_hero = sf.run_stems_final(root, 'stems_in', 'out_hero')
            self.assertLessEqual(tp_hero, -1.5 + 0.05)

            bg_out = _read_wav(root / 'review/v1/out_hero/bg.wav', sr)
            rms_bg_base = float(np.sqrt(np.mean(bg_out[:, int(0.4 * sr):int(1.2 * sr)] ** 2)))
            rms_bg_hero = float(np.sqrt(np.mean(bg_out[:, int(2.1 * sr):int(2.5 * sr)] ** 2)))
            duck_measured_db = 20.0 * math.log10((rms_bg_hero + 1e-9) / (rms_bg_base + 1e-9))
            self.assertLess(duck_measured_db, -4.5)

            # Run 2: legacy aud_log without hero_sfx -> bg stays flat (~0 dB delta)
            (stems_in / 'aud_log.json').write_text(json.dumps({'sfx': []}), encoding='utf-8')
            i_leg, tp_leg = sf.run_stems_final(root, 'stems_in', 'out_legacy')
            self.assertLessEqual(tp_leg, -1.5 + 0.05)
            fx_hero = _read_wav(root / 'review/v1/out_hero/fx.wav', sr)
            fx_leg = _read_wav(root / 'review/v1/out_legacy/fx.wav', sr)
            # Hero FX must not be crushed below legacy
            self.assertGreaterEqual(
                float(np.abs(fx_hero[:, s0:s1]).max()),
                float(np.abs(fx_leg[:, s0:s1]).max()) * 0.95,
            )


class TestFocusTrace(unittest.TestCase):
    def test_centroid_jump_short_and_sheet(self):
        with tempfile.TemporaryDirectory(prefix='test_ft_') as td:
            td = Path(td)
            vid = td / 'synth.mp4'
            edl = td / 'edl.json'
            out_json = td / 'ft.json'
            out_sheet = td / 'ft.jpg'

            w, h, fps = 320, 180, 30
            writer = cv2.VideoWriter(str(vid), cv2.VideoWriter_fourcc(*'mp4v'), fps, (w, h))
            # Shot 0 (0-60f, 2.0s): bright high-contrast box on LEFT (x=45, y=80)
            for _ in range(60):
                fr = np.full((h, w, 3), 24, dtype=np.uint8)
                cv2.rectangle(fr, (20, 50), (80, 115), (245, 240, 230), -1)
                # Put a bright subtitle bar at bottom to verify subtitle band is ignored!
                cv2.rectangle(fr, (90, 158), (230, 174), (255, 255, 255), -1)
                writer.write(fr)
            # Shot 1 (60-90f, 1.0s -> SHORT!): bright box jumped to FAR RIGHT (x=270, y=80) -> FOCUS_JUMP!
            for _ in range(30):
                fr = np.full((h, w, 3), 24, dtype=np.uint8)
                cv2.rectangle(fr, (240, 50), (300, 115), (245, 240, 230), -1)
                writer.write(fr)
            # Shot 2 (90-150f, 2.0s): bright box stays near RIGHT (x=255, y=85) -> smooth handoff!
            for _ in range(60):
                fr = np.full((h, w, 3), 24, dtype=np.uint8)
                cv2.rectangle(fr, (225, 55), (285, 118), (245, 240, 230), -1)
                writer.write(fr)
            writer.release()

            edl.write_text(json.dumps({'segs': [
                {'kind': 'gfx', 'gfx': 'left_box', 'f0': 0, 'f1': 60, 't0': 0.0, 't1': 2.0},
                {'kind': 'gfx', 'gfx': 'right_short', 'f0': 60, 'f1': 90, 't0': 2.0, 't1': 3.0},
                {'kind': 'gfx', 'gfx': 'right_hold', 'f0': 90, 'f1': 150, 't0': 3.0, 't1': 5.0},
            ]}), encoding='utf-8')

            rc = focus_trace.main([
                '--video', str(vid), '--edl', str(edl),
                '--out-json', str(out_json), '--out-sheet', str(out_sheet),
            ])
            self.assertEqual(rc, 0)
            rep = json.loads(out_json.read_text(encoding='utf-8'))
            self.assertEqual(rep['summary']['cuts_analyzed'], 2)
            c1, c2 = rep['cuts']
            # Cut 1: huge left->right jump + short next shot
            self.assertTrue(c1['focus_jump'])
            self.assertTrue(c1['short_shot'])
            self.assertGreater(c1['dist'], 0.55)
            self.assertGreater(c1['dx'], 0.55)
            # Cut 2: smooth focus handoff (dist < 0.15), flagged only because prev shot was 1.0s
            self.assertFalse(c2['focus_jump'])
            self.assertLess(c2['dist'], 0.15)
            self.assertTrue(out_sheet.exists() and out_sheet.stat().st_size > 2000)


class TestMixLevelsFlatAlert(unittest.TestCase):
    def test_flat_vs_dynamic_music_and_lra(self):
        sr = 48000
        dur_s = 40
        n = dur_s * sr
        t = np.arange(n, dtype=np.float32) / sr

        with tempfile.TemporaryDirectory(prefix='test_ml_') as td:
            td = Path(td)
            # Speech with pauses
            env_sp = ((np.floor(t) % 3) != 2).astype(np.float32)
            nar = 0.22 * env_sp * np.sin(2 * np.pi * 240 * t)
            nar_wav = td / 'nar.wav'
            _write_wav(nar_wav, np.vstack([nar, nar]), sr)

            # Case A: flat music (constant level) -> music_range_db < 8 & lra_lu < 2.5
            mus_flat = 0.045 * np.sin(2 * np.pi * 330 * t)
            mus_flat_wav = td / 'mus_flat.wav'
            mix_flat_wav = td / 'mix_flat.wav'
            _write_wav(mus_flat_wav, np.vstack([mus_flat, mus_flat]), sr)
            _write_wav(mix_flat_wav, np.vstack([nar + mus_flat, nar + mus_flat]), sr)

            out_a = td / 'a.json'
            mix_levels.main([
                '--narration', str(nar_wav), '--music', str(mus_flat_wav),
                '--mix', str(mix_flat_wav), '--target-lufs', '-14', '--json', str(out_a),
            ])
            ra = json.loads(out_a.read_text(encoding='utf-8'))
            self.assertIn('music_range_db', ra)
            self.assertIn('lra_lu', ra)
            self.assertIn('flat_mix_alert', ra)
            self.assertTrue(ra['flat_mix_alert']['triggered'])
            self.assertLess(ra['music_range_db'], 8.0)
            # Legacy keys preserved
            self.assertEqual(ra['music']['level_span_p10_p90_db'], ra['music_range_db'])
            self.assertEqual(ra['mix']['lra_lu'], ra['lra_lu'])

            # Case B: dynamic music (3 tiers spanning > 12 dB) + dynamic narration/mix (LRA > 3 LU)
            mus_env = np.where(t < 15, 0.015, np.where(t < 28, 0.055, 0.14)).astype(np.float32)
            mus_dyn = mus_env * np.sin(2 * np.pi * 330 * t)
            nar_dyn = np.where(t < 20, 0.12, 0.30).astype(np.float32) * env_sp * np.sin(2 * np.pi * 240 * t)
            mus_dyn_wav = td / 'mus_dyn.wav'
            mix_dyn_wav = td / 'mix_dyn.wav'
            _write_wav(mus_dyn_wav, np.vstack([mus_dyn, mus_dyn]), sr)
            _write_wav(mix_dyn_wav, np.vstack([nar_dyn + mus_dyn, nar_dyn + mus_dyn]), sr)

            out_b = td / 'b.json'
            mix_levels.main([
                '--narration', str(nar_wav), '--music', str(mus_dyn_wav),
                '--mix', str(mix_dyn_wav), '--target-lufs', '-14', '--json', str(out_b),
            ])
            rb = json.loads(out_b.read_text(encoding='utf-8'))
            self.assertGreaterEqual(rb['music_range_db'], 8.0)
            self.assertGreaterEqual(rb['lra_lu'], 2.5)
            self.assertFalse(rb['flat_mix_alert']['triggered'])


if __name__ == '__main__':
    unittest.main()
