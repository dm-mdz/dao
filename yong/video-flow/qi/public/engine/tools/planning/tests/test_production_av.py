"""Real lossless synthetic AV: same clock consumed by pixels and trimmed sound."""
from array import array
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import wave

from production_contract import derive
from test_production_gate import fixture


@unittest.skipUnless(shutil.which('ffmpeg') and shutil.which('ffprobe'), 'installed FFmpeg/FFprobe required; never install automatically')
class ProductionAVTests(unittest.TestCase):
    def render_and_measure(self, shift):
        c, p, _ = fixture()
        clock = derive(c, p)
        fps, rate = clock['fps'], 48000
        ticks = rate // fps
        video_events = [v['frame'] for v in clock['visual']]
        pixels = b''.join(bytes([255 if f in video_events else 0]) * (16 * 16)
                          for f in range(clock['duration_frames']))
        samples = array('h', [0]) * (ticks * clock['duration_frames'])
        # Source has leading silence; source-in is not the sound's transient.
        for cue in clock['audio']:
            source = array('h', [0]) * (ticks * (cue['source_in_frame'] + cue['duration_frames']))
            source[ticks * cue['source_transient_frame']] = 20000
            trimmed = source[ticks * cue['source_in_frame']:]
            at = ticks * (cue['start_frame'] + shift)
            samples[at:at + len(trimmed)] = trimmed
        with tempfile.TemporaryDirectory(prefix='production-av-') as folder:
            root = Path(folder); wav = root / 'synthetic.wav'; film = root / 'synthetic.mkv'
            with wave.open(str(wav), 'wb') as out:
                out.setnchannels(1); out.setsampwidth(2); out.setframerate(rate); out.writeframes(samples.tobytes())
            flags = subprocess.CREATE_NO_WINDOW if hasattr(subprocess, 'CREATE_NO_WINDOW') else 0
            encoded = subprocess.run(['ffmpeg', '-v', 'error', '-f', 'rawvideo', '-pixel_format', 'gray',
                '-video_size', '16x16', '-framerate', str(fps), '-i', 'pipe:0', '-i', str(wav),
                '-c:v', 'ffv1', '-c:a', 'pcm_s16le', '-y', str(film)], input=pixels,
                capture_output=True, timeout=30, creationflags=flags)
            self.assertEqual(encoded.returncode, 0, encoded.stderr.decode(errors='replace'))
            def call(args):
                r = subprocess.run(args, capture_output=True, timeout=30, creationflags=flags)
                self.assertEqual(r.returncode, 0, r.stderr.decode(errors='replace'))
                return r.stdout
            info = json.loads(call(['ffprobe', '-v', 'error', '-count_frames', '-show_streams', '-of', 'json', str(film)]))
            self.assertEqual(int(info['streams'][0]['nb_read_frames']), clock['duration_frames'])
            decoded_v = call(['ffmpeg', '-v', 'error', '-i', str(film), '-map', '0:v:0', '-pix_fmt', 'gray', '-f', 'rawvideo', 'pipe:1'])
            decoded_a = array('h'); decoded_a.frombytes(call(['ffmpeg', '-v', 'error', '-i', str(film), '-map', '0:a:0', '-f', 's16le', 'pipe:1']))
            measured_v = [f for f in range(clock['duration_frames']) if decoded_v[f * 256] > 200]
            measured_a = [i // ticks for i, s in enumerate(decoded_a) if s > 10000]
            self.assertEqual(measured_v, video_events)
            return measured_v, measured_a

    def test_rendered_flash_and_source_transient_coincide(self):
        visual, audio = self.render_and_measure(0)
        self.assertEqual(visual, audio)

    def test_real_four_frame_audio_shift_is_detected(self):
        visual, audio = self.render_and_measure(4)
        self.assertNotEqual(visual, audio)
        self.assertEqual([a - v for v, a in zip(visual, audio)], [4] * len(visual))


if __name__ == '__main__': unittest.main()

