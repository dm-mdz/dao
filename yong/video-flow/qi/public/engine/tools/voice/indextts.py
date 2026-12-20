"""Generate one narration segment through an explicitly configured Gradio LAN service."""
import argparse
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import re
import time
import urllib.parse
import urllib.request
import wave

ROOT = Path(__file__).resolve().parents[5]
PARAMS = ['emo_control_method', 'prompt', 'text', 'emo_ref_path', 'emo_weight',
          *['vec' + str(i) for i in range(1, 9)], 'emo_text', 'emo_random',
          'max_text_tokens_per_sentence', *['param_' + str(i) for i in range(16, 24)]]


class VoiceError(RuntimeError):
    pass


def sha(data):
    return hashlib.sha256(data).hexdigest()


def external(path):
    path = Path(path).expanduser().resolve()
    if path.is_relative_to(ROOT):
        raise VoiceError('Voice configuration, text, audio and runtime records must stay outside the repository')
    return path


def save_json(path, value):
    temporary = path.with_name(path.name + '.tmp')
    with temporary.open('x', encoding='utf-8') as stream:
        json.dump(value, stream, ensure_ascii=False, indent=2)
    os.replace(temporary, path)


def read_profile(path):
    path = Path(path).expanduser().resolve()
    if path.is_relative_to(ROOT) and not path.is_relative_to(ROOT / 'qi/private'):
        raise VoiceError('Voice configuration must be external or within qi/private')
    value = json.loads(path.read_text(encoding='utf-8-sig'))
    if value.get('schema_version') != 1:
        raise VoiceError('Unsupported voice profile schema')
    parsed = urllib.parse.urlsplit(value.get('base_url', ''))
    if parsed.scheme not in ('http', 'https') or not parsed.hostname or parsed.username or parsed.password:
        raise VoiceError('An explicit HTTP service origin without embedded credentials is required')
    if parsed.path not in ('', '/') or parsed.query or parsed.fragment:
        raise VoiceError('Configure only the service origin, without paths or query parameters')
    value['base_url'] = value['base_url'].rstrip('/')
    value['timeout_seconds'] = float(value.get('timeout_seconds', 900))
    if not 1 <= value['timeout_seconds'] <= 1800:
        raise VoiceError('Timeout must be between 1 and 1800 seconds')
    return path, value


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        raise VoiceError('Service redirects are disabled')


class Client:
    def __init__(self, profile):
        self.profile = profile
        self.base = profile['base_url']
        self.origin = urllib.parse.urlsplit(self.base)
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), NoRedirect())

    def url(self, value):
        target = urllib.parse.urljoin(self.base + '/', value)
        parsed = urllib.parse.urlsplit(target)
        if (parsed.scheme, parsed.netloc) != (self.origin.scheme, self.origin.netloc):
            raise VoiceError('Cross-origin reference or output download blocked')
        if parsed.username or parsed.password:
            raise VoiceError('Credentials in a download URL are not allowed')
        return urllib.parse.quote(target, safe=':/?=&%')

    def open(self, path, data=None, timeout=15):
        payload = None if data is None else json.dumps(data, ensure_ascii=False).encode('utf-8')
        request = urllib.request.Request(self.url(path), data=payload,
                                         headers={'Content-Type': 'application/json', 'User-Agent': 'Video-Workflow-Voice'})
        return self.opener.open(request, timeout=timeout)

    def get(self, path, limit=2_000_000):
        with self.open(path) as response:
            data = response.read(limit + 1)
        if len(data) > limit:
            raise VoiceError('Service response exceeds the configured size limit')
        return data

    def inspect(self, require_pin=True):
        config = json.loads(self.get('/config'))
        info = json.loads(self.get('/gradio_api/info'))
        params = info.get('named_endpoints', {}).get('/gen_single', {}).get('parameters', [])
        if [p.get('parameter_name') for p in params] != PARAMS:
            raise VoiceError('The live gen_single parameter order changed; inspect before submitting')
        expected_version = self.profile.get('expected_gradio_version')
        if expected_version and config.get('version') != expected_version:
            raise VoiceError('The service version changed; recheck compatibility before generating')
        prompt = next((c.get('props', {}).get('value') for c in config.get('components', [])
                       if c.get('props', {}).get('key') == 'prompt_audio'), None)
        if not isinstance(prompt, dict) or not prompt.get('path') or not prompt.get('url'):
            raise VoiceError('The live server default reference is missing')
        reference = self.get(prompt['url'], 20_000_000)
        reference_info = audio_info(reference)
        fingerprint = sha(reference)
        expected = self.profile.get('expected_reference_sha256')
        if require_pin and (not expected or expected != fingerprint):
            raise VoiceError('The reference is unbound or has changed; explicitly check and bind it first')
        return prompt, {'gradio_version': config.get('version'), 'reference_sha256': fingerprint,
                        'reference_duration_seconds': reference_info['duration_seconds'],
                        'parameter_count': len(params), 'reference_bound': expected == fingerprint}

    def result(self, event_id):
        if not re.fullmatch(r'[A-Za-z0-9_-]{1,200}', event_id):
            raise VoiceError('Invalid generation event ID')
        deadline = time.monotonic() + self.profile['timeout_seconds']
        event, data, total = '', [], 0
        with self.open('/gradio_api/call/gen_single/' + event_id,
                       timeout=self.profile['timeout_seconds']) as response:
            while time.monotonic() < deadline:
                raw = response.readline(65537)
                if not raw:
                    break
                total += len(raw)
                if len(raw) > 65536 or total > 4_000_000:
                    raise VoiceError('Generation event stream exceeds limits')
                line = raw.decode('utf-8').rstrip('\r\n')
                if not line:
                    if event == 'error':
                        raise VoiceError('The service reported a generation error; inspect the existing job')
                    if event == 'complete' and data:
                        value = json.loads('\n'.join(data))
                        if not isinstance(value, list) or len(value) != 1:
                            raise VoiceError('Unexpected generation output count')
                        value = value[0]
                        if isinstance(value, dict):
                            value = value.get('value', value)
                        if not isinstance(value, dict) or not isinstance(value.get('url'), str):
                            raise VoiceError('The generation result has no audio URL')
                        return self.get(value['url'], int(self.profile.get('max_audio_bytes', 50_000_000)))
                    event, data = '', []
                elif line.startswith('event:'):
                    event = line[6:].strip()
                elif line.startswith('data:'):
                    data.append(line[5:].lstrip())
        raise VoiceError('No completed result received; resume the saved job instead of submitting again')


def audio_info(data):
    try:
        with wave.open(io.BytesIO(data), 'rb') as audio:
            frames = audio.getnframes()
            if not frames or audio.getcomptype() != 'NONE':
                raise VoiceError('Expected non-empty PCM WAV audio')
            expected = frames * audio.getnchannels() * audio.getsampwidth()
            if len(audio.readframes(frames)) != expected:
                raise VoiceError('Truncated WAV output')
            return {'sample_rate': audio.getframerate(), 'channels': audio.getnchannels(),
                    'sample_width_bytes': audio.getsampwidth(),
                    'duration_seconds': frames / audio.getframerate()}
    except (wave.Error, EOFError) as error:
        raise VoiceError('The service did not return readable PCM WAV audio') from error


@contextlib.contextmanager
def service_lock(profile):
    path = profile.with_suffix(profile.suffix + '.generation.lock')
    try:
        with path.open('x', encoding='utf-8') as stream:
            json.dump({'pid': os.getpid()}, stream)
    except FileExistsError as error:
        raise VoiceError('A client generation lock exists; check its process before continuing') from error
    try:
        yield
    finally:
        path.unlink()


def synthesize(config, text, output, resume=False, emotion='', projection=None):
    projection_binding = None
    if projection is not None:
        from projection import validate_projection, digest
        validate_projection(projection)
        if text != projection['spoken_text']:
            raise VoiceError('Synthesis text differs from the validated pronunciation projection')
        projection_binding = {'projection_sha256': digest(projection), 'script_version': projection['script_version'],
                              'master_sha256': projection['master_sha256']}
    config_path, profile = read_profile(config)
    output = external(output)
    if output.suffix.lower() != '.wav' or output.exists():
        raise VoiceError('Use a new external WAV output; existing recordings are never overwritten')
    if not text.strip() or len(text) > int(profile.get('max_text_chars', 600)):
        raise VoiceError('Use one non-empty narration segment within the configured character limit')
    if len(emotion) > 300:
        raise VoiceError('Emotion direction is too long')
    output.parent.mkdir(parents=True, exist_ok=True)
    state_path = output.with_suffix('.voice.json')
    request = {'profile': profile, 'text': text, 'emotion': emotion}
    if projection_binding is not None:
        request['projection'] = projection_binding
    request_hash = sha(json.dumps(request, sort_keys=True, ensure_ascii=False).encode())
    with service_lock(config_path):
        client = Client(profile)
        if state_path.exists():
            state = json.loads(state_path.read_text(encoding='utf-8'))
            if not resume or state.get('request_hash') != request_hash or not state.get('event_id'):
                raise VoiceError('An existing or uncertain job requires inspection; use --resume only for the same saved request')
        else:
            if resume:
                raise VoiceError('No saved generation job to resume')
            prompt, inspection = client.inspect()
            data = ['Use emotion text description' if emotion else 'Match prompt audio', prompt, text, None, .8,
                    *([0.0] * 8), emotion, False, 120, True, .8, 30, .75, 0.0, 3, 10.0, 1500]
            state = {'provider': 'indextts2-gradio', 'request_hash': request_hash, 'projection': projection_binding,
                     'reference_sha256': inspection['reference_sha256'], 'stage': 'submission-uncertain'}
            save_json(state_path, state)
            with client.open('/gradio_api/call/gen_single', {'data': data}, timeout=30) as response:
                submission = json.loads(response.read(4096))
            event_id = submission.get('event_id')
            if not isinstance(event_id, str) or not re.fullmatch(r'[A-Za-z0-9_-]{1,200}', event_id):
                raise VoiceError('Submission response had no valid job ID; do not automatically resubmit')
            state.update(event_id=event_id, stage='submitted')
            save_json(state_path, state)
        result = client.result(state['event_id'])
        details = audio_info(result)
        with output.open('xb') as stream:
            stream.write(result)
        state.update(details, stage='downloaded', audio_sha256=sha(result), human_review='pending',
                     debreath_applied=False, speed_changed=False)
        save_json(state_path, state)
        return state


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    doctor = sub.add_parser('doctor')
    doctor.add_argument('--config', required=True)
    doctor.add_argument('--bind-reference', action='store_true', help='Explicitly pin the currently selected server reference')
    generate = sub.add_parser('synthesize')
    generate.add_argument('--config', required=True)
    source = generate.add_mutually_exclusive_group(required=True)
    source.add_argument('--text-file')
    source.add_argument('--projection', help='Validated voice-projection/1; synthesis consumes spoken_text only')
    generate.add_argument('--output', required=True)
    generate.add_argument('--resume', action='store_true')
    generate.add_argument('--emotion', default='')
    args = parser.parse_args()
    try:
        if args.command == 'doctor':
            path, profile = read_profile(args.config)
            _, result = Client(profile).inspect(require_pin=not args.bind_reference)
            if args.bind_reference:
                profile['expected_reference_sha256'] = result['reference_sha256']
                profile['expected_gradio_version'] = result['gradio_version']
                save_json(path, profile)
                result['reference_bound'] = True
            result.update(status='connected', human_review='pending')
        else:
            projection = None
            if args.projection:
                from projection import read_json, validate_projection
                projection = validate_projection(read_json(external(args.projection)))
                text = projection['spoken_text']
            else:
                text = external(args.text_file).read_text(encoding='utf-8-sig')
            result = synthesize(args.config, text, args.output, args.resume, args.emotion, projection)
        print(json.dumps(result, ensure_ascii=False))
    except (VoiceError, OSError, ValueError, KeyError) as error:
        # Network exceptions may embed private origins or service paths.
        message = str(error) if isinstance(error, VoiceError) else type(error).__name__
        print(json.dumps({'status': 'blocked', 'error': message}, ensure_ascii=False))
        raise SystemExit(2)


if __name__ == '__main__':
    main()
