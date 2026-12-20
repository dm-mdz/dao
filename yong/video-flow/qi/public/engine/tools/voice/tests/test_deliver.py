import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest

MODULE=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(MODULE))
from deliver import deliver


class DeliverTests(unittest.TestCase):
    def test_incomplete_audio_never_creates_handoff(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); record=root/'audit.json'; record.write_text(json.dumps({'schema_version':2,'assets':{}}))
            output=root/'review.wav'
            with self.assertRaises(ValueError):deliver(record,output)
            self.assertFalse(output.exists())

    def test_raw_generation_metadata_cannot_be_delivered(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory); record=root/'voice.json'; record.write_text(json.dumps({'stage':'downloaded','human_review':'pending','debreath_applied':False}))
            with self.assertRaises(ValueError):deliver(record,root/'review.wav')
            self.assertEqual(sorted(p.name for p in root.iterdir()),['voice.json'])


if __name__=='__main__':unittest.main()
