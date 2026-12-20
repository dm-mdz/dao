"""Assemble selected PCM ranges without resampling, gain changes, or model calls."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import tempfile
import wave


def sha(path):
    with Path(path).open('rb') as stream: return hashlib.file_digest(stream, 'sha256').hexdigest()


def build(document, root, output):
    if not isinstance(document, dict): raise ValueError('Assembly object required')
    if document.get('schema') != 'voice-assembly/1' or not document.get('parts'):
        raise ValueError('voice-assembly/1 and parts required')
    root, output = Path(root).resolve(), Path(output).resolve()
    pieces, records, ids, source_paths = [], [], set(), set()
    if not isinstance(document['parts'], list): raise ValueError('Parts list required')
    format_ = None; cursor = 0
    for part in document['parts']:
        if not isinstance(part, dict): raise ValueError('Part object required')
        key = part['id']
        if not isinstance(key, str) or not key or key in ids: raise ValueError('Unique part IDs required')
        ids.add(key)
        if Path(part['path']).is_absolute(): raise ValueError('Project-relative source required')
        source = (root / part['path']).resolve()
        if not source.is_relative_to(root): raise ValueError('Source escapes project root')
        source_paths.add(source)
        if part['kind'] not in ('recorded', 'synthesized'): raise ValueError('Explicit source kind required')
        if sha(source) != part['sha256']: raise ValueError('Source fingerprint changed: ' + key)
        with wave.open(str(source), 'rb') as w:
            current = (w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getcomptype())
            if current[1] not in (2, 3, 4) or current[3] != 'NONE':
                raise ValueError('Use signed uncompressed PCM WAV')
            if format_ is None: format_ = current
            if current != format_: raise ValueError('Convert differing PCM formats explicitly before assembly')
            start, end, gap = part['in_sample'], part['out_sample'], part.get('gap_samples', 0)
            if any(type(n) is not int for n in (start, end, gap)) or not 0 <= start < end <= w.getnframes() or not 0 <= gap <= current[2] * 60:
                raise ValueError('Invalid sample selection or gap')
            w.setpos(start); pcm = w.readframes(end - start)
        if sha(source) != part['sha256']: raise ValueError('Source changed during assembly')
        frame_bytes = current[0] * current[1]
        if len(pcm) != (end - start) * frame_bytes: raise ValueError('Truncated source')
        pieces.extend([pcm, b'\x00' * (gap * frame_bytes)])
        records.append({**part, 'start_sample': cursor, 'end_sample': cursor + end - start, 'gap_samples': gap})
        cursor += end - start + gap
    if output in source_paths: raise ValueError('Never replace a source')
    pcm = b''.join(pieces)
    reused = output.exists()
    if reused:
        with wave.open(str(output), 'rb') as w:
            matches = (w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getcomptype()) == format_ and w.readframes(w.getnframes()) == pcm
        if not matches: raise ValueError('Existing master is stale; choose a new output path')
    else:
        output.parent.mkdir(parents=True, exist_ok=True)
        handle, name = tempfile.mkstemp(prefix='.voice-', suffix='.wav', dir=output.parent)
        os.close(handle); temp = Path(name)
        try:
            with wave.open(str(temp), 'wb') as w:
                w.setparams((*format_[:3], 0, 'NONE', 'not compressed')); w.writeframes(pcm)
            # Windows rename refuses an existing target; preserve the same behavior elsewhere.
            with output.open('xb') as out, temp.open('rb') as src:
                while block := src.read(1024 * 1024): out.write(block)
        finally:
            temp.unlink(missing_ok=True)
    with wave.open(str(output), 'rb') as w:
        if w.readframes(w.getnframes()) != pcm: raise ValueError('Actual master sample mismatch')
    report = {'schema': 'voice-assembly-result/1', 'sha256': sha(output), 'samples_verified': True,
              'sample_rate': format_[2], 'channels': format_[0], 'sample_width': format_[1],
              'sample_count': cursor, 'duration': cursor / format_[2], 'parts': records, 'reused': reused,
              'human_acceptance': 'not_inferred'}
    output.with_suffix('.assembly.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest', type=Path); parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True); args = parser.parse_args()
    try:
        repo = Path(__file__).resolve().parents[5]
        if args.output.resolve().is_relative_to(repo): raise ValueError('Production output must stay outside repository')
        result = build(json.loads(args.manifest.read_text(encoding='utf-8-sig')), args.root, args.output)
        print(json.dumps(result, ensure_ascii=False)); return 0
    except (ValueError, KeyError, TypeError, OSError, wave.Error) as error:
        print(json.dumps({'ok': False, 'error': str(error)}, ensure_ascii=False)); return 1


if __name__ == '__main__': raise SystemExit(main())
