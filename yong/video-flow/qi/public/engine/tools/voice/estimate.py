"""Estimate speech duration from measured samples of the selected voice; not timing evidence."""
import argparse
import json
import math
import re
from projection import digest, lexical, read_json, require, validate_projection, write_new


def estimate(projection, calibration, voice_id, padding_seconds=0):
    validate_projection(projection)
    require(calibration.get('schema') == 'voice-calibration/1' and calibration.get('voice_id') == voice_id, 'estimate: measured calibration for this exact voice required')
    require(isinstance(voice_id, str) and voice_id.strip() and re.fullmatch('[a-f0-9]{64}', calibration.get('reference_sha256') or ''),
            'estimate: voice ID and reference SHA256 required')
    samples = calibration.get('samples', [])
    require(samples, 'estimate: no measured history; no default speaking rate is assumed')
    units = duration = 0
    for sample in samples:
        require(sample.get('basis') == 'measured' and re.fullmatch('[a-f0-9]{64}', sample.get('audio_sha256') or '')
                and sample.get('reference_sha256') == calibration.get('reference_sha256'), 'estimate: unbound sample or changed voice reference')
        count = len(lexical(sample['spoken_text']))
        seconds = sample.get('duration_seconds')
        require(count > 0 and type(seconds) in (int, float) and math.isfinite(seconds) and seconds > 0, 'estimate: invalid measured sample')
        units += count; duration += seconds
    require(type(padding_seconds) in (int, float) and math.isfinite(padding_seconds) and padding_seconds >= 0, 'estimate: invalid extra duration')
    count = len(lexical(projection['spoken_text'])); rate = units / duration
    return {'schema': 'voice-estimate/1', 'alignment_status': 'estimated', 'voice_id': voice_id,
            'reference_sha256': calibration['reference_sha256'], 'calibration_sha256': digest(calibration), 'projection_sha256': digest(projection),
            'script_version': projection['script_version'], 'spoken_units': count, 'measured_units_per_second': rate,
            'padding_seconds': padding_seconds, 'duration_seconds': count / rate + padding_seconds,
            'calibration_audio_sha256': [s['audio_sha256'] for s in samples], 'usable_as_event_timing': False}


def main():
    p = argparse.ArgumentParser(description=__doc__); p.add_argument('--projection', required=True)
    p.add_argument('--calibration', required=True); p.add_argument('--voice-id', required=True)
    p.add_argument('--padding-seconds', type=float, default=0); p.add_argument('--output', required=True)
    args = p.parse_args()
    try:
        write_new(args.output, estimate(read_json(args.projection), read_json(args.calibration), args.voice_id, args.padding_seconds)); return 0
    except (ValueError, TypeError, KeyError, OSError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)})); return 1


if __name__ == '__main__': raise SystemExit(main())
