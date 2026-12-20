"""Strict annotated-script projections and captions; never rewrites the approved text."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import unicodedata


def require(ok, message):
    if not ok:
        raise ValueError(message)


def digest(value):
    if not isinstance(value, str):
        value = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(',', ':'), allow_nan=False)
    return hashlib.sha256(value.encode('utf-8')).hexdigest()


def read_text(path):
    # Path.read_text uses universal newlines. That would hide a changed approved manuscript.
    with Path(path).open(encoding='utf-8-sig', newline='') as stream:
        return stream.read()


def read_json(path):
    return json.loads(read_text(path))


def write_new(path, value):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open('x', encoding='utf-8', newline='\n') as stream:
        stream.write(value if isinstance(value, str) else json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + '\n')


def lexical(text):
    """Chinese characters and non-Chinese alphanumeric words, with original offsets."""
    result, i = [], 0
    while i < len(text):
        char = text[i]
        if not char.isalnum():
            i += 1
            continue
        end = i + 1
        if not ('\u3400' <= char <= '\u9fff' or '\U00020000' <= char <= '\U0003134f'):
            while end < len(text) and (text[end].isalnum() or text[end] in "'’") and not ('\u3400' <= text[end] <= '\u9fff'):
                end += 1
        result.append((i, end, text[i:end]))
        i = end
    return result


def project(master, annotated, script_version):
    require(isinstance(master, str) and isinstance(annotated, str) and isinstance(script_version, str) and script_version.strip(), 'projection: manuscript and version required')
    display, spoken, units, anchors, open_ranges, seen, breaks = '', '', [], [], {}, set(), [0]

    def append(left, right, dual=False):
        nonlocal display, spoken
        ds, ss = len(display), len(spoken)
        if dual:
            require(lexical(right) and lexical(left), 'projection: dual text must contain speech and display units')
            spans = [(0, len(right), right)]
        else:
            spans = lexical(right)
        for a, b, value in spans:
            units.append({'id': 'u' + str(len(units) + 1), 'text': value, 'spoken': value,
                          'display': left if dual else value, 'display_start': ds if dual else ds + a,
                          'display_end': ds + len(left) if dual else ds + b,
                          'spoken_start': ss + a, 'spoken_end': ss + b, 'dual': dual})
        display += left
        spoken += right

    i = 0
    while i < len(annotated):
        if annotated[i] == '\\':
            require(i + 1 < len(annotated) and annotated[i + 1] in '\\〔〕@|', 'projection: invalid escape')
            append(annotated[i + 1], annotated[i + 1]); i += 2
        elif annotated.startswith('〔', i):
            end = annotated.find('〕', i + 1)
            require(end >= 0, 'projection: unclosed dual text')
            value = annotated[i + 1:end]
            require(value.count('｜') == 1 and not any(x in value for x in ('〔', '@{', '||', '\\')), 'projection: invalid/nested dual text')
            left, right = value.split('｜')
            require(left and right, 'projection: empty dual text')
            append(left, right, True); i = end + 1
        elif annotated.startswith('@{', i):
            match = re.match(r'@\{(~)?(/)?([A-Za-z][A-Za-z0-9_.-]{0,63})(!)?\}', annotated[i:])
            require(match is not None, 'projection: invalid anchor marker')
            affinity, close, name, moment = match.groups()
            require(not (close and (moment or affinity)) and not (affinity and not moment), 'projection: invalid anchor affinity')
            if close:
                require(name in open_ranges, 'projection: closing unknown anchor ' + name)
                start = open_ranges.pop(name)
                anchors.append({'id': name, 'kind': 'range', 'display_start': start, 'display_end': len(display)})
            else:
                require(name not in seen, 'projection: duplicate anchor ' + name)
                seen.add(name)
                if moment:
                    anchors.append({'id': name, 'kind': 'moment', 'display_start': len(display),
                                    'display_end': len(display), 'boundary': 'end' if affinity else 'start'})
                else:
                    open_ranges[name] = len(display)
            i += len(match.group())
        elif annotated.startswith('||', i):
            require(len(display) > breaks[-1], 'projection: empty caption')
            breaks.append(len(display)); i += 2
        else:
            require(annotated[i] != '〕', 'projection: unmatched dual closing marker')
            end = i + 1
            while end < len(annotated) and annotated[end] not in '\\〔〕' and not annotated.startswith(('@{', '||'), end):
                end += 1
            append(annotated[i:end], annotated[i:end]); i = end
    require(not open_ranges, 'projection: unclosed range anchor')
    require(display == master, 'projection: stripped annotated text differs from approved manuscript')
    require(bool(units), 'projection: no spoken units')
    for anchor in anchors:
        if anchor['kind'] == 'range':
            selected = [u for u in units if u['display_start'] >= anchor['display_start'] and u['display_end'] <= anchor['display_end']]
            require(selected, 'projection: empty range ' + anchor['id'])
            anchor.update(start_unit=selected[0]['id'], end_unit=selected[-1]['id'])
        else:
            if anchor['boundary'] == 'start':
                selected = [u for u in units if u['display_start'] >= anchor['display_start']]
                unit = selected[0] if selected else None
            else:
                selected = [u for u in units if u['display_end'] <= anchor['display_start']]
                unit = selected[-1] if selected else None
            require(unit is not None, 'projection: moment has no adjacent speech ' + anchor['id'])
            anchor.update(start_unit=unit['id'], end_unit=unit['id'])
    if breaks[-1] != len(display):
        breaks.append(len(display))
    captions = []
    for a, b in zip(breaks, breaks[1:]):
        selected = [u['id'] for u in units if a <= u['display_start'] and u['display_end'] <= b]
        require(selected, 'projection: caption without spoken units')
        captions.append({'id': 'c' + str(len(captions) + 1), 'text': display[a:b], 'unit_ids': selected})
    return {'schema': 'voice-projection/1', 'script_version': script_version, 'master_sha256': digest(master),
            'annotation_sha256': digest(annotated), 'annotated_text': annotated, 'display_text': display,
            'spoken_text': spoken, 'units': units, 'anchors': anchors, 'captions': captions}


def validate_projection(value):
    require(isinstance(value, dict) and value.get('schema') == 'voice-projection/1', 'projection: unsupported schema')
    expected = project(value['display_text'], value['annotated_text'], value['script_version'])
    require(expected == value, 'projection: stale or altered derived document')
    return value


def captions(projection, alignment):
    from align import validate_alignment
    validate_projection(projection)
    validate_alignment(alignment)
    require(alignment.get('schema') == 'voice-alignment/1' and alignment.get('projection_sha256') == digest(projection)
            and alignment.get('script_version') == projection['script_version'], 'captions: alignment is from another projection/version')
    lookup = {u['id']: u for u in alignment['units']}
    require(len(lookup) == len(alignment['units']), 'captions: duplicate aligned unit')
    result = []
    for caption in projection['captions']:
        timing = [lookup.get(uid) for uid in caption['unit_ids']]
        require(all(t and t.get('basis') == 'measured' for t in timing), 'captions: missing, removed or interpolated timing needs review')
        start, end = timing[0]['start'], timing[-1]['end']
        require(0 <= start < end and (not result or result[-1]['end'] <= start), 'captions: invalid or overlapping timing')
        result.append({**caption, 'start': start, 'end': end, 'words': [
            {'text': u['display'], 'start': u['start'], 'end': u['end'], 'basis': u['basis']} for u in timing]})
    return result


def srt(rows):
    def timestamp(seconds):
        ms = round(seconds * 1000)
        return f'{ms // 3600000:02}:{ms // 60000 % 60:02}:{ms // 1000 % 60:02},{ms % 1000:03}'
    return '\n\n'.join(f"{i}\n{timestamp(r['start'])} --> {timestamp(r['end'])}\n{r['text']}" for i, r in enumerate(rows, 1)) + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('project')
    p.add_argument('--master', required=True); p.add_argument('--annotated', required=True)
    p.add_argument('--script-version', required=True); p.add_argument('--output', required=True)
    p = sub.add_parser('captions')
    p.add_argument('--projection', required=True); p.add_argument('--alignment', required=True)
    p.add_argument('--format', choices=['srt', 'json'], default='srt'); p.add_argument('--output', required=True)
    args = parser.parse_args()
    try:
        if args.command == 'project':
            result = project(read_text(args.master), read_text(args.annotated), args.script_version)
        else:
            rows = captions(read_json(args.projection), read_json(args.alignment))
            result = srt(rows) if args.format == 'srt' else {'schema': 'voice-captions/1', 'captions': rows}
        write_new(args.output, result)
        print(json.dumps({'ok': True, 'output': str(args.output), 'human_listened': False})); return 0
    except (ValueError, KeyError, TypeError, OSError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)})); return 1


if __name__ == '__main__':
    raise SystemExit(main())
