"""Resolve named speech anchors without guessing, and report moved scene/event clocks."""
import copy
import importlib.util
from pathlib import Path
import sys

VOICE = Path(__file__).resolve().parents[1] / 'voice'
if str(VOICE) not in sys.path: sys.path.insert(0, str(VOICE))
from align import validate_alignment
from projection import digest, require


def anchor_frame(alignment, reference, fps):
    require(alignment is not None, 'anchor: alignment input required')
    validate_alignment(alignment)
    require(alignment['fps'] == fps, 'anchor: fps mismatch')
    if isinstance(reference, str): reference = {'id': reference, 'boundary': 'start'}
    require(isinstance(reference, dict) and reference.get('boundary') in ('start', 'end'), 'anchor: explicit start/end boundary required')
    matches = [a for a in alignment['anchors'] if a['id'] == reference.get('id')]
    require(len(matches) == 1, 'anchor: missing or ambiguous ' + str(reference.get('id')))
    item = matches[0]
    require(item['basis'] == 'measured', 'anchor: removed or only interpolated ' + item['id'])
    return item['frame_' + reference['boundary']]


def resolve_plan(plan, alignment=None):
    result = copy.deepcopy(plan)
    resolved = False
    for scene in result.get('scenes', []):
        if 'bounds' not in scene and 'resolved_from_bounds' not in scene: continue
        if 'bounds' in scene:
            require('start' not in scene and 'end' not in scene, 'scene: bounds and authored seconds are mutually exclusive')
            bounds = scene.pop('bounds')
        else:
            bounds = scene['resolved_from_bounds']
        resolved = True
        before, after = bounds.get('pad_before', 0), bounds.get('pad_after', 0)
        require(type(before) is int and before >= 0 and type(after) is int and after >= 0, 'scene: integer nonnegative padding required')
        a = anchor_frame(alignment, bounds['from_anchor'], result['fps']) - before
        b = anchor_frame(alignment, bounds['to_anchor'], result['fps']) + after
        require(0 <= a < b, 'scene: invalid anchor bounds')
        scene.update(start=a / result['fps'], end=b / result['fps'], resolved_from_bounds=bounds)
    if resolved:
        result['resolved_alignment_sha256'] = digest(alignment)
    if result.get('duration') is None and result.get('scenes'):
        result['duration'] = result['scenes'][-1]['end']
    # Contiguity is validated by production_contract.frames; no silent clipping or gap filling.
    return result


def rebind_report(previous, current):
    require(previous.get('schema') == current.get('schema') == 'production-clock/1', 'rebind: two derived clocks required')
    require(previous['fps'] == current['fps'], 'rebind: changed fps needs explicit clock conversion')
    changes = []
    for collection, keys in (('visual', ('frame', 'end_frame')), ('scenes', ('start_frame', 'end_frame'))):
        old = {v['id']: v for v in previous.get(collection, [])}
        new = {v['id']: v for v in current.get(collection, [])}
        for name in sorted(set(old) | set(new)):
            a, b = old.get(name), new.get(name)
            before = {k: a[k] for k in keys} if a else None
            after = {k: b[k] for k in keys} if b else None
            if before != after:
                changes.append({'kind': collection, 'id': name, 'before': before, 'after': after,
                                'delta_frames': {k: b[k] - a[k] for k in keys} if a and b else None})
    return {'schema': 'production-rebind/1', 'previous_sha256': digest(previous), 'current_sha256': digest(current),
            'fps': current['fps'], 'changes': changes, 'rhythm_review': 'pending', 'human_listened': False}
