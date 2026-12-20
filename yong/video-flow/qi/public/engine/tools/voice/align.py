"""Deterministic manuscript/evidence alignment, sample edit maps and explicit overrides."""
import argparse
import copy
import hashlib
import json
import math
from pathlib import Path
import re
import unicodedata
import wave

from projection import digest, read_json, require, validate_projection, write_new


def normalize(text):
    return ''.join(c for c in unicodedata.normalize('NFKC', text).casefold() if c.isalnum())


def wav_identity(path):
    with Path(path).open('rb') as stream:
        sha = hashlib.file_digest(stream, 'sha256').hexdigest()
    with wave.open(str(path), 'rb') as audio:
        require(audio.getcomptype() == 'NONE' and audio.getnframes() > 0, 'audio: nonempty PCM WAV required')
        count, rate = audio.getnframes(), audio.getframerate()
        require(len(audio.readframes(count)) == count * audio.getnchannels() * audio.getsampwidth(), 'audio: truncated WAV')
    return {'audio_sha256': sha, 'sample_rate': rate, 'sample_count': count}


def distance(a, b):
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        next_row = [i]
        for j, y in enumerate(b, 1):
            next_row.append(min(next_row[-1] + 1, row[j] + 1, row[j - 1] + (x != y)))
        row = next_row
    return row[-1]


def groups(source, evidence, max_group=4):
    """Bounded monotonic M:N alignment, plus arbitrarily long exact unit expansions."""
    left, right = [normalize(x['text']) for x in source], [normalize(x['text']) for x in evidence]
    n, m = len(left), len(right)
    require((n + 1) * (m + 1) <= 4_000_000, 'alignment: split long input into authored segments')
    costs = [[float('inf')] * (m + 1) for _ in range(n + 1)]
    paths = {}; costs[0][0] = 0
    for i in range(n + 1):
        for j in range(m + 1):
            if not math.isfinite(costs[i][j]):
                continue
            options = [(a, b) for a in range(1, min(max_group, n - i) + 1) for b in range(1, min(max_group, m - j) + 1)]
            if i < n:
                options.append((1, 0))
                value = ''
                for b in range(1, m - j + 1):
                    value += right[j + b - 1]
                    if value == left[i] and b > max_group: options.append((1, b))
                    if not left[i].startswith(value): break
            if j < m:
                options.append((0, 1))
            for a, b in options:
                x, y = ''.join(left[i:i + a]), ''.join(right[j:j + b])
                if not a or not b:
                    penalty = 1.1 * max(len(x), len(y), 1)
                else:
                    penalty = distance(x, y) + (0.025 * (a + b - 2))
                value = costs[i][j] + penalty
                if value + 1e-9 < costs[i + a][j + b]:
                    costs[i + a][j + b] = value
                    paths[i + a, j + b] = (i, j, a, b)
    result = []; at = (n, m)
    while at != (0, 0):
        i, j, a, b = paths[at]
        relation = 'omission' if b == 0 else 'insertion' if a == 0 else 'exact' if a == b == 1 and left[i] == right[j] else 'split' if a == 1 and b > 1 else 'merge' if a > 1 and b == 1 else 'replacement'
        result.append({'source_start': i, 'source_count': a, 'evidence_start': j, 'evidence_count': b, 'relation': relation})
        at = i, j
    return result[::-1]


def timing_fields(a, b, rate, fps):
    return {'sample_start': a, 'sample_end': b, 'start': a / rate, 'end': b / rate,
            'frame_start': a * fps // rate, 'frame_end': (b * fps + rate - 1) // rate}


def validate_alignment(doc):
    require(doc.get('schema') == 'voice-alignment/1' and re.fullmatch('[a-f0-9]{64}', doc.get('audio_sha256', '')),
            'alignment: schema/audio fingerprint required')
    require(type(doc.get('sample_rate')) is int and doc['sample_rate'] > 0 and type(doc.get('sample_count')) is int
            and doc['sample_count'] > 0 and type(doc.get('fps')) is int and 1 <= doc['fps'] <= 240, 'alignment: invalid clock')
    require(isinstance(doc.get('script_version'), str) and bool(doc['script_version']), 'alignment: script version required')
    for collection in ('units', 'anchors'):
        require(isinstance(doc.get(collection), list), 'alignment: missing ' + collection)
        require(len({x['id'] for x in doc[collection]}) == len(doc[collection]), 'alignment: duplicate ' + collection)
        for item in doc[collection]:
            require(item.get('basis') in ('measured', 'interpolated', 'removed'), 'alignment: unknown evidence basis')
            if item['basis'] == 'removed': continue
            a, b = item['sample_start'], item['sample_end']
            require(type(a) is int and type(b) is int and 0 <= a <= b <= doc['sample_count'], 'alignment: invalid sample interval')
            expected = timing_fields(a, b, doc['sample_rate'], doc['fps'])
            if item.get('timing_source') == 'manual-frame':
                require(item.get('override_reason') and doc.get('overrides'), 'alignment: manual frame needs override provenance')
                for edge in ('start', 'end'):
                    frame = item['frame_' + edge]
                    require(type(frame) is int and abs(item['sample_' + edge] - frame * doc['sample_rate'] / doc['fps']) <= .5,
                            'alignment: inconsistent manual frame/sample clock')
                require(item['start'] == a / doc['sample_rate'] and item['end'] == b / doc['sample_rate'], 'alignment: inconsistent seconds')
            else:
                require(all(item[k] == v for k, v in expected.items()), 'alignment: inconsistent sample/frame clock')
    return doc


def build_anchors(projection, units, rate, fps):
    lookup = {u['id']: u for u in units}; result = []
    for anchor in projection['anchors']:
        first, last = lookup[anchor['start_unit']], lookup[anchor['end_unit']]
        ids = [u['id'] for u in units]
        chosen = units[ids.index(first['id']):ids.index(last['id']) + 1]
        basis = 'removed' if any(u['basis'] == 'removed' for u in chosen) else 'interpolated' if any(u['basis'] != 'measured' for u in chosen) else 'measured'
        item = {**anchor, 'basis': basis}
        if basis != 'removed':
            a, b = first['sample_start'], last['sample_end']
            if anchor['kind'] == 'moment':
                a = b = first['sample_start'] if anchor['boundary'] == 'start' else last['sample_end']
            item.update(timing_fields(a, b, rate, fps))
        result.append(item)
    return result


def align(projection, evidence, audio=None, fps=30):
    validate_projection(projection)
    require(evidence.get('schema') == 'voice-evidence/1', 'evidence: unsupported schema')
    require(type(fps) is int and 1 <= fps <= 240, 'alignment: invalid fps')
    identity = {key: evidence.get(key) for key in ('audio_sha256', 'sample_rate', 'sample_count')}
    if audio is not None:
        require(identity == wav_identity(audio), 'evidence: audio file fingerprint/clock mismatch')
    rate, count = identity['sample_rate'], identity['sample_count']
    require(type(rate) is int and rate > 0 and type(count) is int and count > 0, 'evidence: sample clock required')
    require(re.fullmatch('[a-f0-9]{64}', identity['audio_sha256'] or ''), 'evidence: SHA256 required')
    words = []
    previous = 0
    for word in evidence.get('words', []):
        require(isinstance(word.get('text'), str), 'evidence: text required')
        if not normalize(word['text']): continue
        item = dict(word)
        a, b = word.get('start'), word.get('end')
        require((a is None) == (b is None), 'evidence: partial timing')
        if a is not None:
            require(all(type(v) in (int, float) and math.isfinite(v) for v in (a, b)) and 0 <= a < b <= count / rate,
                    'evidence: invalid word interval')
            require(a >= previous, 'evidence: reversed/overlapping timing')
            previous = b
            item.update(sample_start=round(a * rate), sample_end=round(b * rate))
        if 'score' in item:
            require(type(item['score']) in (int, float) and math.isfinite(item['score']) and 0 <= item['score'] <= 1, 'evidence: invalid confidence')
        words.append(item)
    require(words, 'evidence: no recognized words')
    mapping = groups(projection['units'], words)
    units = [dict(u, basis='interpolated', relation='omission', confidence=None) for u in projection['units']]
    for group in mapping:
        i, a, j, b = (group[k] for k in ('source_start', 'source_count', 'evidence_start', 'evidence_count'))
        selected = words[j:j + b]
        for unit in units[i:i + a]: unit['relation'] = group['relation']
        if a == 1 and b and all('sample_start' in x for x in selected):
            # An N:M display patch stays one unit; a multi-source split has no measured interior boundaries.
            units[i].update(timing_fields(selected[0]['sample_start'], selected[-1]['sample_end'], rate, fps), basis='measured',
                            confidence=sum(x.get('score', 0.5) for x in selected) / b)
    i = 0
    while i < len(units):
        if units[i]['basis'] == 'measured': i += 1; continue
        end = i + 1
        while end < len(units) and units[end]['basis'] != 'measured': end += 1
        left = units[i - 1]['sample_end'] if i else 0
        right = units[end]['sample_start'] if end < len(units) else count
        weights = [max(len(normalize(u['text'])), 1) for u in units[i:end]]
        require(right - left >= len(weights), 'alignment: no room to interpolate missing units')
        total, used, cursor = sum(weights), 0, left
        for n, (unit, weight) in enumerate(zip(units[i:end], weights)):
            used += weight
            boundary = right if n == len(weights) - 1 else max(cursor + 1, min(right - (len(weights) - n - 1), left + round((right - left) * used / total)))
            unit.update(timing_fields(cursor, boundary, rate, fps)); cursor = boundary
        i = end
    result = {'schema': 'voice-alignment/1', **identity, 'fps': fps, 'script_version': projection['script_version'],
              'projection_sha256': digest(projection), 'evidence_sha256': digest(evidence), 'units': units,
              'anchors': build_anchors(projection, units, rate, fps), 'groups': mapping,
              'human_listened': False, 'pronunciation_correct': None}
    return validate_alignment(result)


def remap(alignment, edit_map, output_audio=None):
    validate_alignment(alignment)
    require(edit_map.get('source_sha256') == alignment['audio_sha256'] and edit_map.get('sample_rate') == alignment['sample_rate'], 'remap: source audio/clock mismatch')
    rate, fps = alignment['sample_rate'], alignment['fps']
    parts, cursor, source_cursor = edit_map.get('mapping', []), 0, 0
    require(parts, 'remap: empty mapping')
    for part in parts:
        a, b = part['out_start_sample'], part['out_end_sample']
        require(type(a) is int and type(b) is int and a == cursor < b, 'remap: output coverage gap/overlap')
        # room_tone is a non-speech noise bed like silence; it carries no speech units.
        require(part.get('type') in ('source', 'silence', 'room_tone'), 'remap: unknown mapping type')
        cursor = b
        if part['type'] == 'source':
            x, y = part['raw_start_sample'], part['raw_end_sample']
            require(type(x) is int and type(y) is int and source_cursor <= x < y <= alignment['sample_count'] and y - x == b - a, 'remap: invalid/repeated/reversed source interval')
            source_cursor = y
    if output_audio is not None:
        require(wav_identity(output_audio) == {'audio_sha256': edit_map.get('sha256'), 'sample_rate': rate, 'sample_count': cursor}, 'remap: output fingerprint/clock mismatch')
    result = copy.deepcopy(alignment)
    result.update(audio_sha256=edit_map['sha256'], sample_count=cursor, edit_map_sha256=digest(edit_map), source_alignment_sha256=digest(alignment))
    result['override_status'] = 'invalidated-audio-change' if alignment.get('overrides') else 'none'
    result.pop('overrides', None)
    removed = []
    for collection in ('units', 'anchors'):
        for item in result[collection]:
            if 'override_original' in item:
                original = item.pop('override_original'); item.update(original)
                item.pop('override_reason', None)
                item.pop('timing_source', None)
            if item['basis'] == 'removed': continue
            if collection == 'anchors' and item.get('kind') == 'range':
                # A range spans its authored speech units, including any pauses between them.
                # Removing only a pause must not invalidate retained words. Units have already
                # been remapped above, so derive the range from their new clocks and evidence.
                item.update(build_anchors({'anchors': [item]}, result['units'], rate, fps)[0])
                if item['basis'] == 'removed':
                    removed.append({'id': item['id'], 'kind': collection, 'reason': 'speech interval partly or wholly deleted'})
                    for key in timing_fields(0, 0, rate, fps): item.pop(key, None)
                continue
            a, b = item['sample_start'], item['sample_end']
            overlaps = []
            for part in parts:
                if part['type'] != 'source': continue
                x, y = part['raw_start_sample'], part['raw_end_sample']
                lo, hi = max(a, x), min(b, y)
                if (a == b and x <= a <= y) or lo < hi:
                    overlaps.append((lo, hi, part['out_start_sample'] - x))
            covered = sum(y - x for x, y, _ in overlaps)
            if not overlaps or covered != b - a:
                item['basis'] = 'removed'; removed.append({'id': item['id'], 'kind': collection, 'reason': 'speech interval partly or wholly deleted'})
                for key in timing_fields(0, 0, rate, fps): item.pop(key, None)
            else:
                if a == b and len(overlaps) > 1:
                    # Boundary at a cut follows its explicitly declared affinity.
                    overlaps = [overlaps[-1] if item.get('boundary', 'start') == 'start' else overlaps[0]]
                item.update(timing_fields(overlaps[0][0] + overlaps[0][2], overlaps[-1][1] + overlaps[-1][2], rate, fps))
    result['removed'] = removed
    return validate_alignment(result)


def apply_overrides(alignment, overrides):
    validate_alignment(alignment)
    require(overrides.get('schema') == 'alignment-override/1', 'override: unsupported schema')
    require(overrides.get('audio_sha256') == alignment['audio_sha256'] and overrides.get('script_version') == alignment['script_version']
            and overrides.get('projection_sha256') == alignment['projection_sha256'], 'override: invalidated by audio/script/projection change')
    result = copy.deepcopy(alignment); lookup = {a['id']: a for a in result['anchors']}; seen = set()
    require(not result.get('overrides'), 'override: supply original alignment, not stacked overrides')
    for change in overrides.get('anchors', []):
        name = change['id']
        require(name in lookup and name not in seen, 'override: unknown or duplicate anchor')
        seen.add(name); item = lookup[name]
        require(item['basis'] != 'removed', 'override: deleted speech cannot be restored by a timing correction')
        require(isinstance(change.get('reason'), str) and change['reason'].strip() and isinstance(change.get('checked_by'), str) and change['checked_by'].strip(), 'override: reason and reviewer required')
        a, b = change['frame_start'], change['frame_end']
        require(type(a) is int and type(b) is int and 0 <= a <= b and b / result['fps'] <= result['sample_count'] / result['sample_rate'], 'override: out-of-bounds/reversed interval')
        require((item['kind'] == 'moment' and a == b) or (item['kind'] == 'range' and a < b), 'override: wrong interval kind')
        item['override_original'] = {k: item.get(k) for k in [*timing_fields(0, 0, 1, 1), 'basis'] if k in item}
        item.update(timing_fields(round(a * result['sample_rate'] / result['fps']), round(b * result['sample_rate'] / result['fps']), result['sample_rate'], result['fps']),
                    basis='measured', override_reason=change['reason'], timing_source='manual-frame')
        item.update(frame_start=a, frame_end=b)
    result['overrides'] = {'sha256': digest(overrides), 'anchors': overrides.get('anchors', [])}
    return validate_alignment(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__); sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('align'); p.add_argument('--projection', required=True); p.add_argument('--evidence', required=True)
    p.add_argument('--audio', required=True); p.add_argument('--fps', type=int, default=30); p.add_argument('--output', required=True)
    p = sub.add_parser('remap'); p.add_argument('--alignment', required=True); p.add_argument('--edit-map', required=True)
    p.add_argument('--audio', required=True); p.add_argument('--output', required=True)
    p = sub.add_parser('override'); p.add_argument('--alignment', required=True); p.add_argument('--overrides', required=True); p.add_argument('--output', required=True)
    args = parser.parse_args()
    try:
        if args.command == 'align': result = align(read_json(args.projection), read_json(args.evidence), args.audio, args.fps)
        elif args.command == 'remap': result = remap(read_json(args.alignment), read_json(args.edit_map), args.audio)
        else: result = apply_overrides(read_json(args.alignment), read_json(args.overrides))
        write_new(args.output, result); print(json.dumps({'ok': True, 'human_listened': False})); return 0
    except (ValueError, KeyError, TypeError, OSError, wave.Error) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)})); return 1


if __name__ == '__main__': raise SystemExit(main())
