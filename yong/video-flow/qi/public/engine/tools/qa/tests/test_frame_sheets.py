"""Synthetic checks for frame_sheets.py (no production media)."""
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import frame_sheets  # noqa: E402


def ff(*args):
    subprocess.run(['ffmpeg', '-v', 'error', '-y', *args], check=True)


@unittest.skipUnless(shutil.which('ffmpeg') and frame_sheets.np is not None, 'ffmpeg and numpy required')
class FrameSheetsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.dir = Path(tempfile.mkdtemp())
        # 0-59: flat grey with a box that sits still; frame 40 alone has the box moved (a one-frame pop);
        # 60-119: colour bars (the cut, f0=60 in the edit list); frames 60-62 heavily blurred (soft start)
        cls.v = cls.dir / 'v.mp4'
        ff('-f', 'lavfi', '-i', 'color=c=0x707070:s=320x180:r=30:d=2', '-f', 'lavfi', '-i', 'smptebars=s=320x180:r=30:d=2',
           '-filter_complex',
           "[0:v]drawbox=x=40:y=40:w=60:h=60:c=red:t=fill:enable='not(eq(n,40))',"
           "drawbox=x=200:y=40:w=60:h=60:c=red:t=fill:enable='eq(n,40)'[a];"
           "[1:v]split[b1][b2];[b1]trim=end_frame=3,boxblur=12:3[bb];[b2]trim=start_frame=3,setpts=PTS-STARTPTS[bc];"
           "[a][bb][bc]concat=n=3:v=1:a=0,format=yuv420p[v]",
           '-map', '[v]', '-c:v', 'libx264', '-g', '50', '-bf', '2', str(cls.v))
        cls.edl = cls.dir / 'edl.json'
        cls.edl.write_text(json.dumps({'segs': [{'kind': 'gfx', 'gfx': 'a', 'f0': 0, 'f1': 60},
                                                {'kind': 'broll', 'note': 'bars', 'md5': 'abcdef0123', 'f0': 60, 'f1': 120}]}),
                           encoding='utf-8')

    def test_seek_and_full_pass_agree(self):
        info = frame_sheets.video_info(self.v)
        few = frame_sheets.grab(self.v, info, [39, 40, 41], 160)
        many = frame_sheets.grab(self.v, info, [39, 40, 41, 3, 10, 20, 50, 70, 90, 110], 160)
        np = frame_sheets.np
        for f in (39, 40, 41):
            self.assertLess(float(np.abs(np.asarray(few[f], float) - np.asarray(many[f], float)).mean()), 0.5, f)

    def test_grid_flags_one_frame_pop(self):
        out = self.dir / 'g'
        frame_sheets.main(['grid', '--video', str(self.v), '--frames', '30-59', '--rows', '3', '--cols', '5',
                           '--cell', '160', '--out', str(out), '--name', 'g'])
        rep = json.loads((out / 'g.json').read_text(encoding='utf-8'))
        job = rep['jobs'][0]
        self.assertEqual(len(job['frames_detail']), 30)          # every frame, nothing skipped
        self.assertEqual(len(job['pages']), 2)                    # 30 frames / 15 per page
        self.assertEqual([(x['f'], x['kind']) for x in job['flagged']], [(40, '单帧突变')])

    def test_crop_original_size(self):
        out = self.dir / 'c'
        frame_sheets.main(['crop', '--video', str(self.v), '--frames', '40-41', '--box', '180,30,100,80', '--zoom', '2',
                           '--out', str(out), '--name', 'c'])
        files = sorted(out.glob('c_f*.png'))
        self.assertEqual(len(files), 2)
        from PIL import Image
        with Image.open(files[0]) as im:
            self.assertEqual(im.size, (200, 160))
        self.assertTrue(list(out.glob('c_f40-f41_crop_*.jpg')))

    def test_cuts_row_and_soft_start(self):
        out = self.dir / 'k'
        frame_sheets.main(['cuts', '--video', str(self.v), '--edl', str(self.edl), '--cell', '160', '--out', str(out)])
        rep = json.loads((out / '切点首尾帧.json').read_text(encoding='utf-8'))
        self.assertEqual(rep['summary']['cuts'], 1)
        cut = rep['cuts'][0]
        self.assertEqual(cut['f'], 60)
        self.assertEqual(cut['max_change_offset'], 0)             # biggest change sits exactly on the edit-list cut
        self.assertEqual([x['f'] for x in cut['frames']], [57, 58, 59, 60, 61, 62])
        self.assertTrue(any('虚' in h for h in cut['hints']), cut['hints'])
        self.assertEqual(len(rep['pages']), 1)


if __name__ == '__main__':
    unittest.main()
