"""Synthetic checks for continuity.py (no production media)."""
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import continuity  # noqa: E402


def ff(*args):
    subprocess.run(['ffmpeg', '-v', 'error', '-y', *args], check=True)


@unittest.skipUnless(shutil.which('ffmpeg'), 'ffmpeg required')
class ContinuityTest(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())

    def run_tool(self, *args):
        out = self.dir / 'r.json'
        continuity.main([*args, '--json', str(out)])
        return json.loads(out.read_text(encoding='utf-8'))

    def test_jump_short_shot_and_thin_bed(self):
        v = self.dir / 'v.mp4'
        ff('-f', 'lavfi', '-i', 'color=c=0x202020:s=320x180:d=2:r=30', '-f', 'lavfi', '-i', 'color=c=0xf0f0f0:s=320x180:d=0.8:r=30',
           '-f', 'lavfi', '-i', 'color=c=0x303030:s=320x180:d=2:r=30',
           '-f', 'lavfi', '-i', 'sine=f=300:d=1.5', '-f', 'lavfi', '-i', 'anullsrc=r=44100:cl=mono:d=1', '-f', 'lavfi', '-i', 'sine=f=300:d=2.3',
           '-filter_complex', '[0:v][1:v][2:v]concat=n=3:v=1:a=0[v];[3:a][4:a][5:a]concat=n=3:v=0:a=1[a]',
           '-map', '[v]', '-map', '[a]', '-pix_fmt', 'yuv420p', str(v))
        r = self.run_tool('--video', str(v), '--mix', str(v))
        kinds = {c['kind'] for c in r['candidates']}
        self.assertIn('luma_jump', kinds)
        self.assertIn('short_shot', kinds)
        self.assertIn('sound_hole', kinds)
        self.assertGreater(r['summary']['luma_jump_share'], 0.5)

    def test_matched_cut_passes(self):
        v = self.dir / 'm.mp4'
        ff('-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=30', '-f', 'lavfi', '-i', 'testsrc2=s=320x180:d=3:r=30',
           '-filter_complex', '[1:v]hflip[b];[0:v][b]concat=n=2:v=1:a=0[v]', '-map', '[v]', '-pix_fmt', 'yuv420p', str(m := v))
        r = self.run_tool('--video', str(m))
        self.assertEqual(r['summary']['short_shots'], 0)
        self.assertLessEqual(r['summary']['luma_jump_share'], 0.15)


if __name__ == '__main__':
    unittest.main()
