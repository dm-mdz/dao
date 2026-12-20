"""Copy a verified refined WAV to the listening handoff location, without overwriting."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import tempfile
import wave
from fine_edit_gate import evaluate


def deliver(record_path, output):
    record_path, output = Path(record_path).resolve(), Path(output).resolve()
    record = json.loads(record_path.read_text(encoding='utf-8-sig'))
    report = evaluate(record, record_path.parent)
    if report['status'] == 'blocked':
        raise ValueError('Audio handoff blocked: ' + '; '.join(report['errors']))
    source = (record_path.parent / record['assets']['edited']['path']).resolve()
    if output.suffix.lower() != '.wav' or source == output or output.exists():
        raise ValueError('Choose a new WAV handoff path; original files are never overwritten')
    with wave.open(str(source), 'rb') as audio:
        if audio.getnframes() <= 0 or audio.getnchannels() not in (1, 2):
            raise ValueError('Invalid WAV candidate')
    output.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix='.audio-handoff-', dir=output.parent)
    temp = Path(temporary)
    try:
        with os.fdopen(fd, 'wb') as target, source.open('rb') as original:
            shutil.copyfileobj(original, target)
        with temp.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        if digest != record['assets']['edited']['sha256']:
            raise ValueError('Source changed after audit; handoff blocked')
        # Exclusive destination creation prevents replacing a concurrently created version.
        with output.open('xb') as target, temp.open('rb') as original:
            shutil.copyfileobj(original, target)
        return {'status': report['status'], 'can_claim_complete': report['can_claim_complete'],
                'output': str(output), 'audio_sha256': digest,
                'script_sha256': record['assets']['script']['sha256'],
                'audit_sha256': hashlib.sha256(record_path.read_bytes()).hexdigest()}
    finally:
        temp.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        report = deliver(args.record, args.output)
    except (OSError, ValueError, KeyError, TypeError, wave.Error) as error:
        print(json.dumps({'status': 'blocked', 'error': str(error)}, ensure_ascii=False))
        return 1
    print(json.dumps(report, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
