import hashlib
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import threading
import unittest
import wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def wav_bytes():
    buffer = io.BytesIO()
    with wave.open(buffer, 'wb') as audio:
        audio.setparams((1, 2, 22050, 0, 'NONE', 'not compressed'))
        audio.writeframes(b'\0\0' * 2205)
    return buffer.getvalue()


PARAMS = ['emo_control_method', 'prompt', 'text', 'emo_ref_path', 'emo_weight',
          *['vec' + str(i) for i in range(1, 9)], 'emo_text', 'emo_random',
          'max_text_tokens_per_sentence', *['param_' + str(i) for i in range(16, 24)]]


class VoiceTests(unittest.TestCase):
    def test_pronunciation_projection_is_actual_provider_input(self):
        import sys
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        from projection import project, digest
        projection = project('260年。', '〔260｜二百六十〕年。', 'script-r2')
        info = self.mod.synthesize(self.profile, projection['spoken_text'], self.output, projection=projection)
        self.assertEqual(self.posts[0]['data'][2], '二百六十年。')
        self.assertEqual(info['projection']['projection_sha256'], digest(projection))
        self.assertEqual(info['projection']['script_version'], 'script-r2')

    def test_projection_mismatch_blocks_before_any_request(self):
        import sys
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        from projection import project
        projection = project('260年。', '〔260｜二百六十〕年。', 'script-r2')
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, projection['display_text'], self.output, projection=projection)
        self.assertEqual(self.posts, [])

    def setUp(self):
        path = Path(__file__).resolve().parents[1] / 'indextts.py'
        self.assertTrue(path.exists(), 'IndexTTS adapter has not been implemented')
        spec = importlib.util.spec_from_file_location('indextts_adapter', path)
        self.mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.mod)
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.work = Path(self.tmp.name)
        self.audio = wav_bytes()
        self.posts = []
        self.external_result = False
        self.fail_stream = False
        self.bad_schema = False
        owner = self

        class Handler(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def send(self, data, mime='application/json'):
                self.send_response(200)
                self.send_header('Content-Type', mime)
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                if self.path == '/config':
                    data = {'version': '5.45.0', 'components': [{'props': {'key': 'prompt_audio', 'value':
                        {'path': 'server-reference.wav', 'url': '/reference', 'meta': {'_type': 'gradio.FileData'}}}}]}
                elif self.path == '/gradio_api/info':
                    names = PARAMS[::-1] if owner.bad_schema else PARAMS
                    data = {'named_endpoints': {'/gen_single': {'parameters': [{'parameter_name': p} for p in names]}}}
                elif self.path in ('/reference', '/output'):
                    return self.send(owner.audio, 'audio/wav')
                elif self.path == '/gradio_api/call/gen_single/job1':
                    if owner.fail_stream:
                        return self.send(b'event: heartbeat\ndata: null\n\n', 'text/event-stream')
                    url = 'https://example.invalid/output' if owner.external_result else '/output'
                    payload = json.dumps([{'value': {'url': url}}]).encode()
                    return self.send(b': comment\n\nevent: heartbeat\ndata: null\n\nevent: complete\ndata: ' + payload + b'\n\n', 'text/event-stream')
                else:
                    self.send_error(404)
                    return
                self.send(json.dumps(data).encode())

            def do_POST(self):
                owner.posts.append(json.loads(self.rfile.read(int(self.headers['Content-Length']))))
                self.send(b'{"event_id":"job1"}')

        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.profile = self.work / 'profile.json'
        self.profile.write_text(json.dumps({'schema_version': 1, 'base_url': f'http://127.0.0.1:{self.server.server_port}',
            'expected_reference_sha256': hashlib.sha256(self.audio).hexdigest(), 'timeout_seconds': 5}), encoding='utf-8')
        self.output = self.work / 'voice.wav'

    def test_synthesis_keeps_text_and_records_pending_human_review(self):
        info = self.mod.synthesize(self.profile, '这是一个小块儿。', self.output)
        self.assertEqual(self.posts[0]['data'][2], '这是一个小块儿。')
        self.assertEqual(len(self.posts[0]['data']), 24)
        self.assertEqual(self.output.read_bytes(), self.audio)
        self.assertEqual(info['human_review'], 'pending')
        self.assertFalse(info['debreath_applied'])
        self.assertAlmostEqual(info['duration_seconds'], .1)

    def test_schema_drift_fails_before_submission(self):
        self.bad_schema = True
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertEqual(self.posts, [])

    def test_changed_reference_fails_before_submission(self):
        profile = json.loads(self.profile.read_text())
        profile['expected_reference_sha256'] = '0' * 64
        self.profile.write_text(json.dumps(profile))
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertEqual(self.posts, [])

    def test_incomplete_stream_resumes_without_duplicate_generation(self):
        self.fail_stream = True
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertEqual(len(self.posts), 1)
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertEqual(len(self.posts), 1)
        self.fail_stream = False
        self.mod.synthesize(self.profile, '检查', self.output, resume=True)
        self.assertEqual(len(self.posts), 1)
        self.assertTrue(self.output.exists())

    def test_external_download_is_rejected_and_original_not_overwritten(self):
        self.external_result = True
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertFalse(self.output.exists())
        self.output.write_bytes(b'existing recording')
        with self.assertRaises(self.mod.VoiceError):
            self.mod.synthesize(self.profile, '检查', self.output)
        self.assertEqual(self.output.read_bytes(), b'existing recording')


if __name__ == '__main__':
    unittest.main()
