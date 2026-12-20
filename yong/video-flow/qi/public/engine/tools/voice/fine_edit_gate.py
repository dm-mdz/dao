"""Read-only evidence gate. Validates records, never hears or edits speech."""
import argparse
import difflib
import hashlib
import json
import math
from pathlib import Path
import unicodedata


def evaluate_second_pass(record, verified, script_ids, audio_sha):
    """Check parsed v2 evidence; never infer that anyone listened to audio."""
    errors = []
    def require(condition, message):
        if not condition:
            errors.append('second pass: ' + message)
    def nonempty(value):
        return isinstance(value, str) and bool(value.strip())
    def number(value):
        return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)
    def interval(value, duration):
        return isinstance(value, list) and len(value) == 2 and all(number(x) for x in value) \
            and 0 <= value[0] < value[1] <= duration
    def refs(value):
        return isinstance(value, list) and bool(value) and all(isinstance(x, str) and x in verified for x in value)
    def document(name):
        if not isinstance(name, str) or name not in verified:
            raise ValueError('missing report asset')
        value = json.loads(verified[name].read_text(encoding='utf-8-sig'))
        if not isinstance(value, dict):
            raise ValueError('report asset must be an object')
        return value
    def normalized(value):
        if not isinstance(value, str):
            raise TypeError('comparison text must be string')
        return ''.join(c for c in value if not c.isspace() and not unicodedata.category(c).startswith('P'))
    try:
        require(record.get('schema_version') == 2, 'schema_version must be 2')
        reference = record.get('second_pass', {})
        require(isinstance(reference, dict) and reference.get('asset') in verified, 'missing second_pass report')
        if errors:
            return errors
        report = document(reference['asset'])
        assets = record['assets']
        require(report.get('schema_version') == 1, 'report schema_version must be 1')
        require(report.get('audio_sha256') == audio_sha, 'report belongs to another audio')
        require(report.get('script_sha256') == assets['script']['sha256'], 'report belongs to another script')
        require(nonempty(report.get('reviewer')) and nonempty(report.get('method')), 'missing reviewer/method')
        script = document('script')
        output = document('output_asr')
        mapping = document('edit_map')
        rate = mapping['sample_rate']
        frames = mapping['mapping'][-1]['out_end_sample']
        if type(rate) is not int or rate <= 0 or type(frames) is not int or frames <= 0:
            raise ValueError('invalid mapped duration')
        duration = frames / rate
        words = report['word_comparison']
        require(words.get('normalization') == 'punctuation_only_v1', 'unsupported text normalization')
        for name in ('source_asr', 'output_asr'):
            require(words.get(name + '_sha256') == assets[name]['sha256'], 'word comparison has stale ' + name)
        sentences = words['sentences']
        require([row['sentence_id'] for row in sentences] == script_ids, 'word comparison sentence coverage/order mismatch')
        script_texts = {row['id']: row['text'] for row in script['sentences']}
        output_texts = {row['id']: normalized(row['text']) for row in output['segments']}
        audit_rows = {row['sentence_id']: row for row in record['rows']}
        issues = {issue['id']: issue for issue in record['issues']}
        assigned_characters = {key: [] for key in output_texts}
        for row in sentences:
            sid = row['sentence_id']
            expected, observed = row['expected_text'], row['observed_text']
            require(expected == script_texts[sid], 'word comparison changed locked script: ' + sid)
            before, after = normalized(expected), normalized(observed)
            output_ids = row['output_ids']
            require(output_ids == audit_rows[sid].get('output_ids', []), 'word comparison output mapping differs: ' + sid)
            actual_parts = []
            for unit_id in output_ids:
                text = output_texts[unit_id]
                a, b = row.get('output_char_spans', {}).get(unit_id, [0, len(text)])
                require(type(a) is int and type(b) is int and 0 <= a < b <= len(text), 'invalid output character span: ' + sid)
                if type(a) is int and type(b) is int and 0 <= a < b <= len(text):
                    actual_parts.append(text[a:b])
                    assigned_characters[unit_id].append([a, b])
            require(after == ''.join(actual_parts), 'observed words differ from raw output ASR: ' + sid)
            actual_diffs = []
            kinds = {'replace': 'substitution', 'delete': 'omission', 'insert': 'insertion'}
            for kind, a, b, c, d in difflib.SequenceMatcher(None, before, after, autojunk=False).get_opcodes():
                if kind != 'equal':
                    actual_diffs.append((kinds[kind], a, b, c, d, before[a:b], after[c:d]))
            declared_diffs = []
            for diff in row['differences']:
                a, b = diff['script_range']; c, d = diff['output_range']
                require(all(type(x) is int for x in (a, b, c, d)), 'difference positions must be integer: ' + sid)
                declared_diffs.append((diff['kind'], a, b, c, d, diff['expected'], diff['observed']))
                require(diff.get('status') in ('resolved', 'false_positive', 'accepted_variant')
                        and nonempty(diff.get('resolution')) and refs(diff.get('evidence')),
                        'unresolved word difference: ' + sid)
                issue_id = diff.get('issue_id')
                require(issue_id in issues and issues[issue_id].get('status') in ('resolved', 'false_positive', 'accepted_variant'),
                        'word difference lacks closed issue: ' + sid)
            require(declared_diffs == actual_diffs, 'word differences do not cover actual text differences: ' + sid)
        # A shared ASR unit needs explicit character partitions as well as time partitions.
        # Extras remain accounted for by the legacy extra-speech ledger.
        extra_ids = {ref for row in record['extras'] for ref in row.get('output_ids', [])}
        for unit_id, spans in assigned_characters.items():
            if unit_id in extra_ids:
                continue
            cursor = 0
            for a, b in sorted(spans):
                require(a == cursor, 'duplicate or omitted ASR characters: ' + unit_id)
                cursor = b
            require(cursor == len(output_texts[unit_id]), 'incomplete ASR character coverage: ' + unit_id)
        content_kinds = {'content', 'word_omission', 'word_error', 'text', 'repeat', 'repetition', 'order',
                         'wrong_order', 'omission', 'cut_word', 'negation', 'number', 'substitution'}
        for issue in issues.values():
            origin_content = issue.get('original_kind') in content_kinds or issue.get('original_severity') in ('P0', 'P1')
            if origin_content:
                require(issue.get('status') in ('resolved', 'false_positive', 'accepted_variant')
                        and nonempty(issue.get('resolution')) and refs(issue.get('resolution_evidence')),
                        'unresolved original content issue cannot be downgraded: ' + issue['id'])
        boundaries = report['boundaries']
        expected = boundaries['expected']; checked = boundaries['checked']
        expected_ids = [item['id'] for item in expected]
        checked_ids = [item['id'] for item in checked]
        require(bool(expected_ids) and len(expected_ids) == len(set(expected_ids)), 'empty or duplicate boundary inventory')
        require(len(checked_ids) == len(set(checked_ids)) and set(checked_ids) == set(expected_ids), 'omitted or duplicate boundary checks')
        require({'intro', 'outro'} <= {item['kind'] for item in expected}, 'intro/outro boundary coverage missing')
        inventory = {item['id']: item for item in expected}
        for item in expected:
            require(interval(item['range'], duration), 'invalid expected boundary range: ' + item['id'])
            require(item['kind'] in ('intro', 'outro', 'intra_sentence', 'sentence', 'seam', 'extra'), 'unknown boundary kind')
            if interval(item['range'], duration):
                if item['kind'] == 'intro':
                    require(item['range'][0] == 0, 'intro boundary does not cover audio start')
                if item['kind'] == 'outro':
                    require(abs(item['range'][1] - duration) <= 1e-6, 'outro boundary does not cover audio end')
        ranges = boundaries['intra_sentence_scan_ranges']
        require(isinstance(ranges, list) and bool(ranges), 'missing intra-sentence scan coverage')
        cursor = 0
        for span in ranges:
            if not interval(span, duration):
                require(False, 'invalid intra-sentence scan interval')
                continue
            require(abs(span[0] - cursor) <= 1e-6, 'intra-sentence scan coverage has a gap/overlap')
            cursor = span[1]
        require(abs(cursor - duration) <= 1e-6, 'intra-sentence scan does not cover total duration')
        for item in checked:
            identity = item['id']
            require(identity in inventory, 'unknown boundary check: ' + identity)
            if identity not in inventory:
                continue
            require(item.get('kind') == inventory[identity]['kind'] and item.get('range') == inventory[identity]['range'],
                    'boundary check differs from inventory: ' + identity)
            require(nonempty(item.get('checked_by')) and nonempty(item.get('observation')), 'boundary missing reviewer/observation: ' + identity)
            require(item.get('pause_decision') in ('retain', 'trim', 'remove', 'replace', 'needs_listening')
                    and nonempty(item.get('reason')), 'boundary missing pause decision/reason: ' + identity)
            for evidence_kind in ('waveform', 'spectrum'):
                visual = document(item.get(evidence_kind + '_asset'))
                require(visual.get('audio_sha256') == audio_sha, evidence_kind + ' belongs to another audio: ' + identity)
                visual_range = visual.get('range')
                valid = interval(visual_range, duration) and interval(item.get('range'), duration)
                require(valid and visual_range[0] <= item['range'][0] and visual_range[1] >= item['range'][1],
                        evidence_kind + ' does not cover boundary: ' + identity)
                require(visual.get('sample_rate') == rate and visual.get('frame_count') == frames,
                        evidence_kind + ' has stale sample/timebase: ' + identity)
                require(nonempty(visual.get('method')), evidence_kind + ' missing analysis method: ' + identity)
        binding = report['review_binding']
        require(binding.get('audio_sha256') == audio_sha, 'review binding belongs to another audio')
        subtitle_name = binding.get('subtitle_asset')
        subtitle = document(subtitle_name)
        require(binding.get('subtitle_sha256') == assets[subtitle_name]['sha256'], 'review binding has stale subtitle fingerprint')
        require(subtitle.get('audio_sha256') == audio_sha, 'subtitle belongs to another audio')
        require(subtitle.get('script_sha256') == assets['script']['sha256'], 'subtitle belongs to another script')
        require(number(binding.get('timeline_duration')) and abs(binding['timeline_duration'] - duration) <= 1e-6
                and binding.get('sample_rate') == rate, 'review timeline duration/timebase mismatch')
        cues = subtitle['cues']
        require(isinstance(cues, list) and bool(cues), 'empty subtitle track')
        previous_end = None
        subtitle_boundaries = []
        for cue in cues:
            require(interval([cue['start'], cue['end']], duration) and nonempty(cue.get('text')), 'invalid subtitle cue')
            if not interval([cue['start'], cue['end']], duration):
                continue
            if previous_end is not None:
                require(cue['start'] >= previous_end, 'subtitle cues are reversed or overlapping')
                if cue['start'] >= previous_end:
                    subtitle_boundaries.append([previous_end, cue['start']])
            previous_end = cue['end']
        scan = document(boundaries.get('scan_waveform_asset'))
        require(scan.get('audio_sha256') == audio_sha, 'scan waveform belongs to another audio')
        require(scan.get('range') == [0, duration] and scan.get('sample_rate') == rate
                and scan.get('frame_count') == frames and nonempty(scan.get('method')),
                'scan waveform must bind the full output range and timebase')
        candidates = scan.get('candidate_ranges')
        require(isinstance(candidates, list), 'scan waveform lacks candidate_ranges inventory')
        checked_ranges = sorted(item['range'] for item in checked if interval(item.get('range'), duration))
        def covered(span):
            # Check a zero-length subtitle join as a point; merge overlaps for intervals.
            if span[0] == span[1]:
                return any(a <= span[0] <= b for a, b in checked_ranges)
            cursor = span[0]
            for a, b in checked_ranges:
                if b < cursor:
                    continue
                if a > cursor + 1e-6:
                    return False
                cursor = max(cursor, b)
                if cursor >= span[1] - 1e-6:
                    return True
            return False
        if isinstance(candidates, list):
            for candidate in candidates:
                valid = interval(candidate, duration)
                require(valid, 'invalid scan waveform candidate range')
                if valid:
                    require(covered(candidate), 'waveform candidate omitted from checked boundary coverage')
        for boundary in subtitle_boundaries:
            require(covered(boundary), 'adjacent subtitle boundary omitted from checked coverage')
    except (KeyError, TypeError, ValueError, AttributeError, OSError, IndexError) as exc:
        errors.append('second pass: invalid or unreadable evidence: ' + type(exc).__name__)
    return list(dict.fromkeys(errors))


def evaluate(record, base):
    errors = []
    def require(condition, message):
        if not condition:
            errors.append(message)
    try:
        require(record.get('schema_version') == 2, 'schema_version must be 2')
        assets = record['assets']
        verified = {}
        for name in ('script', 'original', 'edited', 'source_asr', 'output_asr', 'edit_map'):
            require(name in assets, 'missing asset: ' + name)
        for name, item in assets.items():
            path = (Path(base) / item['path']).resolve()
            if not path.is_file():
                errors.append('missing file: ' + name)
                continue
            with path.open('rb') as stream:
                actual = hashlib.file_digest(stream, 'sha256').hexdigest()
            require(actual == item['sha256'], 'changed fingerprint: ' + name)
            if actual == item['sha256']:
                verified[name] = path
        def evidence(item):
            refs = item.get('evidence')
            return isinstance(refs, list) and bool(refs) and all(ref in verified for ref in refs)
        if errors:
            return result(errors)
        basis = {name: assets[name]['sha256'] for name in
                 ('script', 'original', 'edited', 'source_asr', 'output_asr', 'edit_map')}
        require(record.get('comparison_basis') == basis, 'comparison evidence belongs to another asset version')
        script_doc = json.loads(verified['script'].read_text(encoding='utf-8-sig'))
        require(all(script_doc.get(key) for key in ('source', 'captured_at', 'version')), 'script provenance incomplete')
        script = script_doc['sentences']
        output_doc = json.loads(verified['output_asr'].read_text(encoding='utf-8-sig'))
        source_doc = json.loads(verified['source_asr'].read_text(encoding='utf-8-sig'))
        units = output_doc['segments']
        source_units = source_doc['segments']
        require(output_doc.get('audio_sha256') == assets['edited']['sha256'], 'output ASR belongs to another audio')
        require(source_doc.get('audio_sha256') == assets['original']['sha256'], 'source ASR belongs to another audio')
        require(bool(source_units), 'empty source ASR')
        mapping = json.loads(verified['edit_map'].read_text(encoding='utf-8-sig'))
        require(mapping.get('source_sha256') == assets['original']['sha256']
                and mapping.get('sha256') == assets['edited']['sha256'], 'edit map belongs to another audio')
        require(isinstance(mapping.get('sample_rate'), int) and mapping['sample_rate'] > 0, 'invalid sample rate')
        mapped = mapping['mapping']
        require(bool(mapped) and any(m.get('type') == 'source' for m in mapped), 'empty source edit mapping')
        last_sample = 0
        for part in mapped:
            start, end = part['out_start_sample'], part['out_end_sample']
            require(type(start) is int and type(end) is int and last_sample == start < end, 'invalid edit map continuity')
            last_sample = end
            require(part.get('type') in ('source', 'silence', 'room_tone'), 'unsupported edit mapping type')
            if part.get('type') == 'source':
                a, b = part['raw_start_sample'], part['raw_end_sample']
                require(type(a) is int and type(b) is int and 0 <= a < b and b - a == end - start,
                        'invalid source sample mapping')
                # Declared gain ramps keep sample positions; they are processing, not unchanged audio.
                fade_in, fade_out = part.get('fade_in_samples', 0), part.get('fade_out_samples', 0)
                require(type(fade_in) is int and type(fade_out) is int and fade_in >= 0 and fade_out >= 0
                        and fade_in + fade_out <= end - start, 'invalid source fade declaration')
                if fade_in or fade_out:
                    require(part.get('fade_curve') in ('linear', 'equal_power', 'cosine'),
                            'source fade needs a declared curve')
            elif part.get('type') == 'room_tone':
                # Bed of the same recording's non-speech noise; never carries script speech.
                a, b = part.get('raw_start_sample'), part.get('raw_end_sample')
                gain = part.get('gain_db')
                require(type(a) is int and type(b) is int and 0 <= a < b, 'room tone needs its raw noise source range')
                require(isinstance(gain, (int, float)) and not isinstance(gain, bool) and math.isfinite(gain)
                        and gain <= 0, 'room tone needs a finite non-positive gain_db')
        script_ids = [item['id'] for item in script]
        output_ids = [item['id'] for item in units]
        require(bool(script_ids) and len(script_ids) == len(set(script_ids)), 'empty or duplicate script IDs')
        require(all(isinstance(item.get('text'), str) and item['text'].strip() for item in script), 'empty script sentence')
        require(bool(output_ids) and len(output_ids) == len(set(output_ids)), 'empty or duplicate output ASR IDs')
        for unit in [*units, *source_units]:
            start, end = unit['start'], unit['end']
            require(isinstance(unit.get('text'), str) and bool(unit['text'].strip()), 'empty ASR speech text')
            require(all(isinstance(n, (float, int)) and not isinstance(n, bool) and math.isfinite(n)
                        for n in (start, end)) and 0 <= start < end, 'invalid ASR interval')
        require(all(u['end'] <= last_sample / mapping['sample_rate'] + .005 for u in units),
                'output ASR exceeds mapped audio duration')
        require(record.get('script_complete') is True, 'current script not completely captured')
        rows = record['rows']
        row_ids = [row['sentence_id'] for row in rows]
        require(row_ids == script_ids, 'script coverage/order mismatch or duplicate rows')
        issues = record['issues']
        issue_ids = [item['id'] for item in issues]
        require(len(issue_ids) == len(set(issue_ids)), 'duplicate issue IDs')
        covered = set()
        unit_lookup = {u['id']: u for u in units}
        assignments = {key: [] for key in output_ids}
        last_sentence_end = -1
        for row in [*rows, *record['extras']]:
            refs = row.get('output_ids', [])
            covered.update(refs)
            spans = []
            for ref in refs:
                unit = unit_lookup[ref]
                span = row.get('output_spans', {}).get(ref, [unit['start'], unit['end']])
                start, end = span
                require(unit['start'] <= start < end <= unit['end'], 'invalid output subinterval')
                spans.append(span)
                assignments[ref].append(span)
            require(spans == sorted(spans), 'row output mapping out of order')
            if spans and 'sentence_id' in row:
                require(spans[0][0] >= last_sentence_end, 'script mapped to reversed or overlapping output')
                last_sentence_end = spans[-1][1]
            require(evidence(row) and bool(row.get('checked_by')) and bool(row.get('finding')),
                    'row missing comparison evidence/reviewer/finding')
            require(row.get('decision') in ('matched', 'variant', 'approved_omission', 'pending'),
                    'unknown row decision')
            require(row.get('decision') != 'pending', 'unresolved sentence or extra speech')
            require(bool(refs) or row.get('decision') == 'approved_omission', 'row has no output mapping')
            require(bool(row.get('source_ranges')) or row.get('decision') == 'approved_omission',
                    'row has no original source mapping')
            for start, end in row.get('source_ranges', []):
                require(all(isinstance(n, (float, int)) and not isinstance(n, bool) and math.isfinite(n)
                            for n in (start, end)) and 0 <= start < end, 'invalid source interval')
            raw_spans = []
            rate = mapping['sample_rate']
            for start, end in spans:
                for part in mapped:
                    if part['type'] != 'source':
                        continue
                    a, b = max(start * rate, part['out_start_sample']), min(end * rate, part['out_end_sample'])
                    if a < b:
                        raw_a = (part['raw_start_sample'] + a - part['out_start_sample']) / rate
                        raw_spans.append([raw_a, raw_a + (b-a)/rate])
            if spans:
                declared = row.get('source_ranges', [])
                overlap = lambda left, right: left[0] < right[1] and right[0] < left[1]
                require(bool(raw_spans) and all(any(overlap(r, d) for d in declared) for r in raw_spans)
                        and all(any(overlap(d, r) for r in raw_spans) for d in declared),
                        'declared source ranges do not correspond to output mapping')
            require(all(ref in issue_ids for ref in row.get('issue_ids', [])), 'unknown linked issue')
            if row.get('decision') in ('variant', 'approved_omission'):
                require(bool(row.get('rationale')), 'variant/omission needs explicit rationale')
        require(covered == set(output_ids), 'output speech not fully accounted for or unknown output IDs')
        for ref, spans in assignments.items():
            cursor = unit_lookup[ref]['start']
            for start, end in sorted(spans):
                require(abs(start - cursor) < 0.005, 'duplicate or incomplete ASR subinterval coverage: ' + ref)
                cursor = end
            require(abs(cursor - unit_lookup[ref]['end']) < 0.005, 'uncovered output ASR: ' + ref)
        for issue in issues:
            status = issue.get('status')
            require(evidence(issue), 'issue missing hashed evidence: ' + issue['id'])
            if status in ('resolved', 'false_positive', 'accepted_variant'):
                require(bool(issue.get('resolution')), 'closed issue missing resolution: ' + issue['id'])
            elif status == 'needs_listening':
                require(issue.get('kind') == 'hearing' and issue.get('triage_complete') is True
                        and bool(issue.get('next_action')), 'untriaged issue cannot be handed off: ' + issue['id'])
                require(issue.get('severity') == 'P2' and bool(issue.get('symptom')) and bool(issue.get('question'))
                        and isinstance(issue.get('triage'), list) and len(issue['triage']) >= 3,
                        'listening handoff lacks severity/question/triage: ' + issue['id'])
                require(all(isinstance(x, str) and x.strip() for x in issue.get('triage', [])),
                        'empty listening triage entries: ' + issue['id'])
                a, b = issue.get('output_range', [None, None])
                require(isinstance(a, (int, float)) and isinstance(b, (int, float)) and 0 <= a < b
                        <= last_sample / mapping['sample_rate'], 'listening handoff lacks valid interval: ' + issue['id'])
            else:
                errors.append('open issue: ' + issue['id'])
        # ASR text cannot establish a polyphonic character's actual reading.
        for issue in issues:
            if issue.get('confirmed_pronunciation_error') is not True:
                continue
            require(issue.get('status') == 'resolved', 'confirmed pronunciation error needs correction: ' + issue['id'])
            ref = issue.get('correction_asset')
            require(ref in verified and ref in issue.get('evidence', []), 'pronunciation correction evidence missing')
            if ref not in verified:
                continue
            proof = json.loads(verified[ref].read_text(encoding='utf-8-sig'))
            require(proof.get('output_audio_sha256') == assets['edited']['sha256'], 'stale pronunciation correction')
            old_sha = proof.get('input_audio_sha256')
            require(isinstance(old_sha, str) and len(old_sha) == 64 and old_sha != assets['edited']['sha256'],
                    'pronunciation correction must change audio, not only captions or metadata')
            require(proof.get('method') in ('phonetic_resynthesis', 'verified_alternate_take', 'manual_phoneme_edit')
                    and bool(proof.get('expected_reading')) and bool(proof.get('context_reason')),
                    'pronunciation correction requires context and expected reading')
            if proof.get('method') == 'phonetic_resynthesis':
                require(bool(proof.get('synthesis_text')), 'phonetic resynthesis text missing')
        pronunciation = record.get('pronunciation_review')
        if record.get('pronunciation_review_required') or pronunciation:
            ref = pronunciation.get('asset') if isinstance(pronunciation, dict) else None
            require(ref in verified, 'current pronunciation review missing')
            if ref in verified:
                review = json.loads(verified[ref].read_text(encoding='utf-8-sig'))
                require(review.get('script_sha256') == assets['script']['sha256']
                        and review.get('audio_sha256') == assets['edited']['sha256'], 'stale pronunciation review')
                require(review.get('scan_complete') is True and bool(review.get('reviewer')), 'pronunciation scan incomplete')
                scans = review.get('sentences', [])
                require([row.get('sentence_id') for row in scans] == script_ids, 'pronunciation scan must cover all script sentences')
                for row in scans:
                    require(isinstance(row.get('checks'), list), 'pronunciation checks missing')
                    for item in row.get('checks', []):
                        require(all(item.get(k) for k in ('text', 'expected_reading', 'context_reason', 'handling')),
                                'pronunciation item lacks context/reading/handling')
        for key in ('source_selection', 'full_output_comparison', 'seams', 'technical'):
            check = record.get('checks', {}).get(key, {})
            require(check.get('status') == 'pass' and evidence(check), 'check incomplete: ' + key)
            require(check.get('basis') == basis, 'check belongs to another asset version: ' + key)
        errors.extend(evaluate_second_pass(record, verified, script_ids, assets['edited']['sha256']))
        human = record.get('human_review', {})
        accepted = human.get('status') == 'accepted'
        if accepted:
            require(human.get('scope') == 'full' and bool(human.get('reviewer')) and evidence(human),
                    'human acceptance must identify full scope/reviewer/evidence')
            for name in ('audio', 'script'):
                key = 'edited' if name == 'audio' else name
                require(human.get(name + '_sha256') == assets[key]['sha256'], 'stale human acceptance: ' + name)
            require(all(i.get('status') in ('resolved', 'false_positive', 'accepted_variant') for i in issues),
                    'human acceptance still has open listening issues')
        require(record.get('claim') in ('candidate', 'complete'), 'unknown claim')
        if record.get('claim') == 'complete':
            require(accepted, 'completion claim requires current human acceptance')
        return result(errors, accepted)
    except (KeyError, TypeError, ValueError, AttributeError, OSError) as exc:
        errors.append('invalid or unreadable evidence record: ' + type(exc).__name__)
        return result(errors)


def result(errors, accepted=False):
    return {'status': 'blocked' if errors else ('accepted' if accepted else 'ready_for_listening'),
            'can_claim_complete': not errors and accepted,
            'errors': list(dict.fromkeys(errors)),
            'scope': 'evidence integrity and declared coverage; not automatic semantic or listening validation'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--record', required=True, type=Path)
    args = parser.parse_args()
    try:
        record = json.loads(args.record.read_text(encoding='utf-8-sig'))
        report = evaluate(record, args.record.resolve().parent)
    except (OSError, ValueError):
        report = result(['record missing or invalid JSON'])
    print(json.dumps(report, ensure_ascii=False, allow_nan=False))
    return 1 if report['status'] == 'blocked' else 0


if __name__ == '__main__':
    raise SystemExit(main())
