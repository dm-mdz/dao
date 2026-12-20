"""Read-only voice handoff guard for external renderers and review builders.

Checks evidence plus the ACTUAL clean narration input, not a path picked from an
old audit. Does not render, listen, inspect a final mix, or alter review opinions.
"""
import argparse
import hashlib
import json
import math
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fine_edit_gate import evaluate, result


def check(record_path, actual_audio, actual_cues=None):
    record_path, actual_audio = Path(record_path).resolve(), Path(actual_audio).resolve()
    try:
        raw = record_path.read_bytes()
        record = json.loads(raw.decode('utf-8-sig'))
        report = evaluate(record, record_path.parent)
        with actual_audio.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        if digest != record.get('assets', {}).get('edited', {}).get('sha256'):
            report = result([*report['errors'], 'actual narration does not match audited edited audio'])
        subtitle_ok=False
        if actual_cues is not None and report['status']!='blocked':
            assets=record['assets']
            second=json.loads((record_path.parent/assets[record['second_pass']['asset']]['path']).read_text('utf-8-sig'))
            subtitle_asset=second['review_binding']['subtitle_asset']
            expected=json.loads((record_path.parent/assets[subtitle_asset]['path']).read_text('utf-8-sig'))['cues']
            def same(a,b):
                return (all(isinstance(a.get(k),(int,float)) and not isinstance(a[k],bool) and math.isfinite(a[k])
                            and abs(a[k]-b[k])<=.001 for k in ('start','end'))
                        and isinstance(a.get('text'),str) and a['text'].replace('\r\n','\n').strip()==b['text'].replace('\r\n','\n').strip())
            subtitle_ok=(isinstance(actual_cues,list) and bool(actual_cues) and len(actual_cues)==len(expected)
                         and all(same(a,b) for a,b in zip(actual_cues,expected)))
            if not subtitle_ok:report=result([*report['errors'],'actual review cues do not match audited subtitles'])
        report.update(actual_audio_sha256=digest, audit_sha256=hashlib.sha256(raw).hexdigest(),
                      actual_subtitles_verified=subtitle_ok,final_mix_verified=False)
        return report
    except (OSError, ValueError, TypeError, AttributeError, KeyError):
        return result(['audit or actual narration missing/unreadable/invalid'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', type=Path, required=True)
    parser.add_argument('--audio', type=Path, required=True,
                        help='Actual clean narration input used by this render/review build')
    parser.add_argument('--subtitles',type=Path,help='Actual ordered review cues JSON: [{start,end,text}], seconds')
    args = parser.parse_args()
    try:
        cues=json.loads(args.subtitles.read_text('utf-8-sig')) if args.subtitles else None
        report = check(args.record, args.audio,cues)
    except (OSError,ValueError):report=result(['actual review subtitle JSON missing or invalid'])
    print(json.dumps(report, ensure_ascii=False, allow_nan=False))
    return 1 if report['status'] == 'blocked' else 0


if __name__ == '__main__':
    raise SystemExit(main())
