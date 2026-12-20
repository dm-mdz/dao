"""Production contract checks with explicitly selected data profiles; no services or scoring."""
from datetime import datetime
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import re
import stat
# Consumers also load this module directly by file path in public-only packages.
_anchor_spec = importlib.util.spec_from_file_location('production_anchor_clock', Path(__file__).with_name('anchor_clock.py'))
_anchor_clock = importlib.util.module_from_spec(_anchor_spec)
_anchor_spec.loader.exec_module(_anchor_clock)
anchor_frame, resolve_plan = _anchor_clock.anchor_frame, _anchor_clock.resolve_plan


def require(condition, message):
    if not condition:
        raise ValueError(message)


def text(value):
    return isinstance(value, str) and bool(value.strip())


def integer(value, minimum=0):
    return type(value) is int and value >= minimum


def canonical_hash(value):
    return hashlib.sha256(json.dumps(value, ensure_ascii=False, sort_keys=True,
                                    separators=(',', ':'), allow_nan=False).encode()).hexdigest()


def index(items, label, key='id'):
    require(isinstance(items, list), label + ': list required')
    require(all(isinstance(x, dict) and text(x.get(key)) for x in items), label + ': objects/IDs required')
    result = {x[key]: x for x in items}
    require(len(result) == len(items), label + ': duplicate ID')
    return result


def refs(values, available, label, nonempty=True):
    require(isinstance(values, list) and (bool(values) or not nonempty), label + ': references required')
    require(all(text(x) and x in available for x in values), label + ': unknown reference')
    require(len(set(values)) == len(values), label + ': duplicate reference')


def frames(plan):
    fps = plan.get('fps')
    require(type(fps) is int and 1 <= fps <= 240, 'clock: integer fps required')
    scenes = index(plan.get('scenes'), 'scene')
    result = {}
    cursor = 0
    for sid, s in scenes.items():
        bounds = []
        for key in ('start', 'end'):
            v = s.get(key)
            require(type(v) in (int, float) and math.isfinite(v), 'clock: finite scene time required')
            f = round(v * fps)
            require(abs(v * fps - f) < .001, 'clock: scene time not on frame boundary')
            bounds.append(f)
        a, b = bounds
        require(a == cursor and b > a, 'clock: incomplete scene coverage')
        result[sid] = (a, b); cursor = b
    require(result and abs(plan['duration'] * fps - cursor) < .001, 'clock: duration mismatch')
    return fps, cursor, result


def derive(contract, plan, alignment=None):
    require(isinstance(contract, dict) and isinstance(plan, dict), 'contract: objects required')
    require(contract.get('schema') == 'pyramid-production/1', 'contract: unsupported schema')
    plan = resolve_plan(plan, alignment)
    fps, duration, scenes = frames(plan)
    visual, audio = [], []
    for eid, e in index(contract.get('events'), 'event').items():
        require(e.get('scene_id') in scenes, 'event: unknown scene ' + eid)
        a, b = scenes[e['scene_id']]
        local, length = e.get('local_frame'), e.get('duration_frames')
        if 'anchor' in e:
            require('local_frame' not in e, 'event: anchor and local_frame are mutually exclusive ' + eid)
            require(type(e.get('offset_frames', 0)) is int, 'event: integer anchor offset required ' + eid)
            local = anchor_frame(alignment, e['anchor'], fps) + e.get('offset_frames', 0) - a
        else:
            require('offset_frames' not in e, 'event: offset_frames requires anchor ' + eid)
        require(integer(local) and integer(length, 1) and a + local + length <= b, 'event: invalid range ' + eid)
        require(all(text(e.get(k)) for k in ('target', 'action', 'reason')), 'event: design missing ' + eid)
        require(e.get('motion') in ('contact', 'continuous', 'transition'), 'event: motion required ' + eid)
        f = a + local
        visual.append({'id': eid, 'scene_id': e['scene_id'], 'frame': f,
                       'end_frame': f + length, 'target': e['target'], 'action': e['action']})
        sound = e.get('sound')
        require(isinstance(sound, dict) and text(sound.get('reason')), 'sound: explicit decision/reason required ' + eid)
        require(sound.get('mode') in ('cue', 'silence'), 'sound: cue or silence required ' + eid)
        if sound['mode'] == 'silence':
            continue
        require(text(sound.get('asset_id')), 'sound: asset required ' + eid)
        for key in ('source_in_frame', 'source_transient_frame', 'duration_frames'):
            require(integer(sound.get(key), 1 if key == 'duration_frames' else 0), 'sound: invalid ' + key)
        offset = sound.get('offset_frames')
        require(type(offset) is int, 'sound: integer offset required')
        source_in, transient = sound['source_in_frame'], sound['source_transient_frame']
        require(source_in <= transient < source_in + sound['duration_frames'], 'sound: transient outside source trim')
        start = f + offset - (transient - source_in)
        require(0 <= start < start + sound['duration_frames'] <= duration, 'sound: cue outside film')
        audio.append({'id': eid, 'asset_id': sound['asset_id'], 'start_frame': start,
                      'duration_frames': sound['duration_frames'], 'source_in_frame': source_in,
                      'source_transient_frame': transient, 'transient_frame': f + offset,
                      'offset_frames': offset})
    result = {'schema': 'production-clock/1', 'fps': fps, 'duration_frames': duration,
              'visual': visual, 'audio': audio}
    if alignment is not None:
        result.update(alignment_sha256=canonical_hash(alignment), audio_sha256=alignment['audio_sha256'],
                      script_version=alignment['script_version'],
                      scenes=[{'id': sid, 'start_frame': bounds[0], 'end_frame': bounds[1]} for sid, bounds in scenes.items()])
    return result


def load_profile(profile_id, profile_path=None, repository=None):
    require(text(profile_id) and re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_-]{0,99}', profile_id),
            'profile: explicit single-segment profile ID required')
    if profile_id == 'generic':
        require(profile_path is None, 'profile: generic does not use a configuration file')
        return None
    root = Path(repository).resolve() if repository is not None else Path(__file__).resolve().parents[5]
    # A production strategy is reusable logic, not a machine secret. Resolve
    # the bundled definition in public; a caller can explicitly supply its
    # own external strategy, but cannot silently replace it from private.
    allowed = root / 'shi/public' / profile_id
    path = Path(profile_path).absolute() if profile_path is not None else allowed / 'production-profile.json'
    require('..' not in path.parts, 'profile: parent traversal not permitted')
    resolved = path.resolve()
    require(not resolved.is_relative_to(root) or resolved.is_relative_to(allowed),
            'profile: repository configuration must stay within the selected public profile')
    try:
        for part in (path, *path.parents):
            if part.exists() or part.is_symlink():
                info = part.lstat()
                require(not part.is_symlink() and not (getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT),
                        'profile: symlink/reparse point not permitted')
        require(path.is_file(), 'profile: selected configuration unavailable')
        document = json.loads(path.read_text(encoding='utf-8-sig'))
    except OSError:
        raise ValueError('profile: selected configuration unavailable') from None
    require(isinstance(document, dict) and document.get('schema') == 'production-profile/1'
            and document.get('id') == profile_id, 'profile: configuration identity/schema mismatch')
    return document


def structure(contract, plan, profile=None):
    _, _, scenes = frames(plan)
    segments = index(contract.get('segments'), 'structure', 'scene_id')
    require(set(segments) == set(scenes), 'structure: every scene needs one design')
    for sid, seg in segments.items():
        require(all(text(seg.get(k)) for k in ('role', 'source', 'ip_role', 'goal', 'rhythm', 'visual', 'audio', 'transition')),
                'structure: missing decision ' + sid)
    profile_id = contract.get('profile')
    if profile is None:
        profile = load_profile(profile_id)
    if profile_id == 'generic':
        require(profile is None, 'profile: generic cannot inherit a private configuration')
        return segments
    require(isinstance(profile, dict) and profile.get('schema') == 'production-profile/1'
            and profile.get('id') == profile_id, 'profile: configuration identity/schema mismatch')
    allowed, mandatory = profile.get('ordered_roles'), profile.get('required_roles')
    require(isinstance(allowed, list) and allowed and all(text(role) for role in allowed)
            and len(set(allowed)) == len(allowed), 'profile: ordered roles required')
    require(isinstance(mandatory, list) and mandatory and all(role in allowed for role in mandatory)
            and len(set(mandatory)) == len(mandatory), 'profile: required roles invalid')
    modes, mode_field = profile.get('modes'), profile.get('mode_field')
    require(text(mode_field) and isinstance(modes, dict) and modes
            and text(profile.get('default_mode')) and profile['default_mode'] in modes,
            'profile: mode configuration required')
    selected_mode = contract.get(mode_field, profile['default_mode'])
    require(isinstance(selected_mode, str) and selected_mode in modes, 'structure: unknown ' + mode_field.replace('_', ' '))
    mode = modes[selected_mode]
    require(isinstance(mode, dict), 'profile: invalid mode configuration')
    role_rules, mode_rules = profile.get('role_requirements'), mode.get('role_requirements')
    all_rules = mode.get('segment_requirements')
    def fields(rules):
        return isinstance(rules, dict) and all(text(key) and type(value) in (str, bool) for key, value in rules.items())
    require(fields(all_rules), 'profile: invalid segment requirements')
    for rules in (role_rules, mode_rules):
        require(isinstance(rules, dict) and all(role in allowed and fields(values) for role, values in rules.items()),
                'profile: invalid role requirements')
    ordered = [segments[sid] for sid in scenes]
    sequence = [s['role'] for s in ordered]
    require(all(r in allowed for r in sequence), 'structure: unknown role')
    ranks = [allowed.index(r) for r in sequence]
    require(ranks == sorted(ranks), 'structure: fixed role order changed')
    require(set(mandatory) <= set(sequence), 'structure: missing mandatory role')
    for s in ordered:
        role = s['role']
        for requirements in (all_rules, role_rules.get(role, {}), mode_rules.get(role, {})):
            for field, expected in requirements.items():
                actual = s.get(field)
                require(type(actual) is type(expected) and actual == expected,
                        'structure: profile requirement ' + s['scene_id'] + '.' + field)
    return segments


def bound(values, assets, label):
    require(isinstance(values, dict) and values, label + ': hashes required')
    for key, digest in values.items():
        require(key in assets and assets[key]['sha256'] == digest, label + ': stale asset ' + str(key))


STEP_STATUSES = {'planned', 'running', 'waiting', 'blocked', 'failed', 'cancelled', 'done', 'reused', 'not_applicable'}


def adopted(step):
    return step.get('status') in ('done', 'reused') and step.get('adopted', True) is True


def actual_time(value):
    if value in (None, ''): return None
    try:
        result = datetime.fromisoformat(value)
        require(result.tzinfo is not None, 'step: timezone-aware actual timestamp required')
        return result
    except (TypeError, ValueError) as exc:
        raise ValueError('step: invalid actual timestamp') from exc


def audio_usage(contract, plan, receipt, assets):
    """Explicit role inventory reconciles plan and actual timeline receipt.

    Legacy contracts keep their stricter all-audio stages. Neither a silent
    event nor a missing stage alone declares the entire film silent.
    """
    roles = ('narration', 'music', 'sound')
    media = contract.get('media')
    if media is None: return {role: True for role in roles}
    require(isinstance(media, dict) and set(media) == set(roles), 'media: three audio role decisions required')
    actual = receipt.get('audio_assets')
    require(isinstance(actual, dict) and set(actual) == set(roles), 'media: actual audio inventory required in receipt')
    for role in roles:
        decision = media[role]
        require(isinstance(decision, dict) and text(decision.get('reason')), 'media: usage reason required')
        refs(decision.get('asset_ids'), assets, 'media ' + role, False)
        refs(actual.get(role), assets, 'actual audio ' + role, False)
        require(set(decision['asset_ids']) == set(actual[role]), 'media: actual audio differs from declared usage')
    spoken = {p.get('audio_asset') for p in plan.get('phrases', []) if p.get('audio_asset')}
    cues = {e['sound'].get('asset_id') for e in contract.get('events', []) if e.get('sound', {}).get('mode') == 'cue'}
    require(spoken <= set(actual['narration']), 'media: narration used by phrases cannot be not_applicable')
    require(cues <= set(actual['sound']), 'media: actual cues cannot be not_applicable')
    return {role: bool(actual[role]) for role in roles}


def modern_timing(contract):
    return 'media' in contract or any(any(k in s for k in ('execution_started', 'execution_finished', 'clock_domain', 'clock_verified', 'submitted', 'wait_kind')) for s in contract.get('steps', []))


def execution_time(step, modern):
    if not modern:
        # Legacy contracts defined started/finished as execution on one clock.
        return actual_time(step.get('started')), actual_time(step.get('finished')), 'legacy-execution'
    start, finish = actual_time(step.get('execution_started')), actual_time(step.get('execution_finished'))
    require(not (start and finish) or start <= finish, 'step: invalid server execution range')
    require('clock_verified' not in step or type(step['clock_verified']) is bool, 'step: clock_verified must be boolean')
    domain = step.get('clock_domain') if step.get('clock_verified') is True and text(step.get('clock_domain')) else None
    return start, finish, domain


def executions(contract, assets, usage=None):
    steps = {sid: {'depends_on': [], 'resources': [], 'inputs': {}, 'outputs': {}, **s}
             for sid, s in index(contract.get('steps'), 'step').items()}
    require(steps, 'step: execution history required')
    times, ancestors = {}, {}
    for sid, s in steps.items():
        require(s.get('status') in STEP_STATUSES, 'step: unsupported status ' + sid)
        require(s.get('planned_order') is None or integer(s['planned_order']), 'step: invalid planned order')
        fields = ('stage', 'executor', 'reason', 'alternative', 'handoff') if adopted(s) else ('stage', 'reason')
        require(all(text(s.get(k)) for k in fields), 'step: execution rationale missing ' + sid)
        refs(s.get('depends_on'), steps, 'step dependencies', False)
        resources = s.get('resources')
        require(isinstance(resources, list) and all(text(r) for r in resources), 'step: resource list required')
        require(isinstance(s.get('inputs'), dict), 'step: input map required')
        require(isinstance(s.get('outputs'), dict), 'step: output map required')
        if adopted(s):
            if s['inputs']: bound(s['inputs'], assets, 'step input')
            bound(s['outputs'], assets, 'step output')
        # Failed/replaced attempts retain old fingerprints; they do not validate
        # the current export and must not be rehashed to look current.
        for values in (s['inputs'], s['outputs']):
            require(all(text(k) and isinstance(v, str) and re.fullmatch(r'[0-9a-f]{64}', v) for k, v in values.items()), 'step: invalid fingerprint')
        start, finish = actual_time(s.get('started')), actual_time(s.get('finished'))
        require(not (start and finish) or start <= finish, 'step: invalid actual execution range')
        if s.get('retry_of'):
            require(s['retry_of'] in steps and s['retry_of'] != sid
                    and steps[s['retry_of']]['status'] in ('failed', 'cancelled'), 'step: retry must reference failed/cancelled attempt')
        times[sid] = execution_time(s, modern_timing(contract))
    def visit(sid, visiting):
        require(sid not in visiting, 'step: dependency cycle')
        if sid in ancestors: return ancestors[sid]
        parents = set(steps[sid]['depends_on'])
        result = set(parents)
        for pid in parents:
            if adopted(steps[sid]):
                require(adopted(steps[pid]), 'step: adopted consumer requires completed current parent ' + sid)
                if times[pid][2] and times[pid][2] == times[sid][2] and times[pid][1] and times[sid][0]:
                    require(times[pid][1] <= times[sid][0], 'step: consumer started before handoff ' + sid)
                require(set(steps[pid]['outputs']) & set(steps[sid]['inputs']), 'step: missing parent output binding ' + sid)
            result |= visit(pid, visiting | {sid})
        ancestors[sid] = result
        return result
    for sid in steps: visit(sid, set())
    # Narration, music, visual and sound may co-design and execute in parallel.
    # Actual dependencies above still require completed, hash-bound handoffs.
    usage = usage or {'narration': True, 'music': True, 'sound': True}
    audio_stages = {role for role, used in usage.items() if used}
    if 'media' in contract:
        unused = {role for role, used in usage.items() if not used} | ({'mix'} if not audio_stages else set())
        require(not any(adopted(s) and s['stage'] in unused for s in steps.values()),
                'media: absent audio role contradicts adopted audio/mix stage; retain unused attempts as adopted=false')
    required = {'rhythm', 'visual', 'render', 'review'} | audio_stages | ({'mix'} if audio_stages else set())
    mix_parents = audio_stages if 'media' in contract else {'sound'}
    stage_parents = {'mix': mix_parents, 'render': {'mix'} if audio_stages else {'visual'}, 'review': {'render'}}
    require(required <= {s['stage'] for s in steps.values() if adopted(s)},
            'step: missing production stage (reused outputs still need verification steps)')
    for sid, s in steps.items():
        if not adopted(s): continue
        require(stage_parents.get(s['stage'], set()) <= {steps[p]['stage'] for p in ancestors[sid] if adopted(steps[p])},
                'step: production precedence violated ' + sid)
    keys = list(steps)
    for i, sid in enumerate(keys):
        for other in keys[i+1:]:
            if (times[sid][2] and times[sid][2] == times[other][2] and all(times[sid][:2] + times[other][:2])
                    and times[sid][0] < times[other][1] and times[other][0] < times[sid][1]):
                require(not set(steps[sid]['resources']) & set(steps[other]['resources']), 'step: exclusive resource conflict')
                require(not set(steps[sid]['outputs']) & set(steps[other]['outputs']), 'step: concurrent output writers')
    return steps


def validate(contract, plan, assets, output, receipt, review_source, profile=None, alignment=None):
    plan = resolve_plan(plan, alignment)
    require(isinstance(contract, dict) and isinstance(plan, dict), 'contract: objects required')
    require(text(contract.get('goal')) and text(contract.get('baseline')), 'contract: goal and adopted baseline required')
    usage = audio_usage(contract, plan, receipt, assets)
    readiness = contract.get('readiness')
    require(isinstance(readiness, dict) and readiness.get('script') == 'approved'
            and readiness.get('audio_gate') in (('passed', 'user_exception') if any(usage.values()) else ('passed', 'not_applicable')),
            'readiness: script/audio gate incomplete or blocked')
    require(readiness.get('evidence_asset') in assets, 'readiness: actual gate evidence required')
    if readiness['audio_gate'] == 'user_exception':
        require(readiness.get('approval_evidence_asset') in assets, 'readiness: audio exception requires explicit user approval')
    segments = structure(contract, plan, profile=profile)
    clock = derive(contract, plan, alignment)
    steps = executions(contract, assets, usage)
    checks = index(contract.get('checks'), 'evidence')
    require(output in assets, 'evidence: output missing')
    for cid, c in checks.items():
        require(c.get('kind') in ('measurement', 'visual', 'listening'), 'evidence: unsupported kind')
        require(c.get('status') in ('pass', 'pending'), 'evidence: unsupported status')
        require(integer(c.get('start_frame')) and integer(c.get('end_frame'), 1)
                and c['start_frame'] < c['end_frame'] <= clock['duration_frames'], 'evidence: invalid coverage')
        require(isinstance(c.get('layers'), list) and c['layers'] and all(text(x) for x in c['layers']), 'evidence: layers required')
        require(text(c.get('note')), 'evidence: concrete findings required')
        bound(c.get('bindings'), assets, 'evidence')
        require(c['bindings'].get(output) == assets[output]['sha256'], 'evidence: current output must be bound')
        if c['status'] == 'pass':
            require(c.get('evidence_asset') in assets, 'evidence: actual evidence file required')
    require(any(c['kind'] == 'measurement' and c['status'] == 'pass' and c['start_frame'] == 0
                and c['end_frame'] == clock['duration_frames'] for c in checks.values()), 'evidence: full technical check missing')
    for sid, seg in segments.items():
        refs(seg.get('step_ids'), steps, 'structure step')
        refs(seg.get('check_ids'), checks, 'structure evidence')
        a, b = frames(plan)[2][sid]
        require(any(checks[c]['start_frame'] <= a and checks[c]['end_frame'] >= b for c in seg['check_ids']),
                'evidence: scene has no covering check or explicit pending check ' + sid)
    methods = index(contract.get('methods'), 'method')
    # Application and evidence are required; author-family quotas are not.
    coverage = set()
    for mid, m in methods.items():
        require(all(text(m.get(k)) for k in ('family', 'source', 'source_sha256', 'locator', 'decision', 'alternative', 'reason')),
                'method: actual source, decision and rationale required ' + mid)
        refs(m.get('scene_ids'), segments, 'method scene')
        refs(m.get('step_ids'), steps, 'method implementation')
        refs(m.get('check_ids'), checks, 'method evidence')
        refs(m.get('stages'), {'rhythm', 'visual', 'audio'}, 'method stage')
        for sid in m['scene_ids']:
            a, b = frames(plan)[2][sid]
            require(any(checks[c]['start_frame'] <= a and checks[c]['end_frame'] >= b for c in m['check_ids']),
                    'method: application evidence does not cover scene ' + sid)
        coverage |= {(sid, stage) for sid in m['scene_ids'] for stage in m['stages']}
    require(all((sid, stage) in coverage for sid in segments for stage in ('rhythm', 'visual', 'audio')),
            'method: scene/stage lacks applied method decision')
    require(isinstance(receipt, dict) and receipt.get('schema') == 'production-receipt/1', 'receipt: required')
    require(receipt.get('schedule_sha256') == canonical_hash(clock), 'receipt: stale event clock')
    require(receipt.get('output_sha256') == assets[output]['sha256'], 'receipt: wrong exported video')
    require(receipt.get('timeline_asset') in assets, 'receipt: actual timeline export required')
    for field in ('visual', 'audio'):
        expected = index(clock[field], 'clock')
        actual = index(receipt.get(field), 'receipt')
        require(set(expected) == set(actual), 'receipt: missing/extra ' + field + ' events')
        # Source trims, transient location and semantic targets must match exactly.
        # Native subframe placement must be normalized to the declared project frame grid.
        require(expected == actual, 'receipt: implemented ' + field + ' differs from event clock')
    actual_segments = index(receipt.get('segments'), 'receipt', 'scene_id')
    require(set(actual_segments) == set(segments), 'receipt: segment coverage mismatch')
    for sid, seg in segments.items():
        require(all(actual_segments[sid].get(k) == seg[k] for k in ('role', 'source', 'ip_role')), 'receipt: actual structure mismatch')
    for cue in clock['audio']:
        require(cue['asset_id'] in assets, 'sound: unverified source asset')
    originals = index(review_source, 'review source')
    resolutions = index(contract.get('reviews'), 'review')
    require(set(originals) == set(resolutions), 'review: source comments missing/extra in closure ledger')
    pending = []
    for rid, original in originals.items():
        item = resolutions[rid]
        require(integer(original.get('start_frame')) and integer(original.get('end_frame'), 1)
                and original['start_frame'] < original['end_frame'] <= clock['duration_frames'], 'review: exact range required')
        refs(original.get('layers'), {'narration', 'captions', 'visual', 'audio', 'mix', 'output', 'rhythm'}, 'review layers')
        required = set(original['layers']) | {'output'}
        if original.get('kind') == 'text':
            required |= {'captions', 'visual'}
            if usage['narration']: required.add('narration')
            if any(usage.values()): required.add('mix')
        if item.get('status') == 'open':
            require(original.get('blocking') is False, 'review: unresolved blocking issue ' + rid)
            pending.append(rid); continue
        if item.get('status') == 'tolerated':
            require(item.get('approval_evidence_asset') in assets, 'review: tolerance requires explicit user evidence')
            continue
        require(item.get('status') == 'resolved', 'review: invalid status ' + rid)
        layers = item.get('layers', {})
        require(isinstance(layers, dict) and required <= set(layers), 'review: incomplete cross-layer closure ' + rid)
        for layer in required:
            fix = layers[layer]
            require(fix.get('step_id') in steps and fix.get('check_id') in checks and text(fix.get('reason')), 'review: missing repair/check rationale')
            c = checks[fix['check_id']]
            if layer in ('narration', 'audio', 'mix'):
                require(c['kind'] == 'listening', 'review: measurements cannot close a listening issue ' + rid)
            if layer in ('visual', 'captions'):
                require(c['kind'] == 'visual', 'review: measurements cannot close a visual issue ' + rid)
            require(c['status'] == 'pass' and layer in c['layers'] and c['start_frame'] <= original['start_frame']
                    and c['end_frame'] >= original['end_frame'], 'review: insufficient current evidence ' + rid)
    pending_checks = [cid for cid, c in checks.items() if c['status'] == 'pending']
    # Lack of a human check is explicit, not silently considered a pass.
    for kind in (('visual', 'listening') if any(usage.values()) else ('visual',)):
        cursor = 0
        for c in sorted((x for x in checks.values() if x['kind'] == kind and x['status'] == 'pass'), key=lambda x: x['start_frame']):
            if c['start_frame'] <= cursor: cursor = max(cursor, c['end_frame'])
        if cursor < clock['duration_frames']: pending_checks.append(kind + ': incomplete full-film review')
    return {'schema': 'production-gate-result/1', 'ok': True, 'human_accepted': False,
            'audio_usage': usage,
            'unverified_execution_times': [sid for sid, s in steps.items() if adopted(s) and not all(execution_time(s, modern_timing(contract)))],
            'pending_reviews': pending, 'pending_checks': pending_checks,
            'output_sha256': assets[output]['sha256'], 'clock_sha256': canonical_hash(clock),
            'limits': 'Checks recorded facts and dependencies; cannot infer truthful observation, aesthetics or listening.'}


def markdown(contract, plan, result):
    from production_record import render_markdown
    return render_markdown(contract, plan, result)
