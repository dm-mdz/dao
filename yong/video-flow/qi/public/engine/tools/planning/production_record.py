"""Append compact production facts and regenerate one comment-preserving report.

No provider calls, media generation, hidden reasoning, automatic acceptance or
invented execution timestamps. Event recorded_at is the ingestion time only.
"""
import argparse
from contextlib import contextmanager
import copy
from datetime import datetime, timezone
import hashlib
import html
import json
import os
from pathlib import Path
import re
import tempfile
from urllib.parse import quote

from production_contract import STEP_STATUSES, actual_time, canonical_hash, index, require, text

SECTIONS = ['本版送审摘要', '制作目标与采用依据', '音画设计与理由', '计划与实际制作流程',
            '修订与根因追踪', '检查和评审记录', '交付、资源收尾与经验']
REVIEW_HEADERS = ['意见/记录来源', '评审者', '原话或本次说明/回应', '结论与版本资格', '证据', '授权与范围/工程版本']
ORIGINAL_REVIEW_HEADERS = ['原意见 ID', '原话', '原版本与范围', '后续处理记录']
REVIEW_MESSAGE_HEADERS = ['意见/消息 ID 与类型', '消息角色与署名（原记录）', '消息原文', '记录时刻', '工程版本、范围与附件']
KINDS = {'task', 'decision', 'issue', 'check', 'review', 'cleanup', 'change'}
SHA = r'[0-9a-f]{64}'


def file_hash(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def external(path, root):
    # Shared path policy with the gate. Imports are delayed to avoid cycles.
    from production_gate import inside, no_links, REPO
    root = Path(root).absolute(); no_links(root)
    root = root.resolve()
    require(root.is_dir() and not root.is_relative_to(REPO) and not REPO.is_relative_to(root), 'root: external episode required')
    return inside(Path(path), root)


@contextmanager
def locked(path):
    lock = path.with_name(path.name + '.lock')
    try:
        handle = lock.open('x', encoding='utf-8')
    except FileExistsError as exc:
        raise ValueError('record: writer conflict; do not remove another writer lock') from exc
    try:
        with handle: handle.write(str(os.getpid()))
        yield
    finally:
        lock.unlink()


def replace_text(path, value, previous):
    require((path.read_bytes() if path.exists() else None) == previous, 'record: concurrent file conflict')
    descriptor, name = tempfile.mkstemp(prefix='.production-', dir=path.parent)
    try:
        with os.fdopen(descriptor, 'w', encoding='utf-8', newline='\n') as stream:
            stream.write(value); stream.flush(); os.fsync(stream.fileno())
        require((path.read_bytes() if path.exists() else None) == previous, 'record: concurrent file conflict')
        os.replace(name, path)
    finally:
        if os.path.exists(name): os.unlink(name)


def event_schema():
    fields = {
        'task': ['id'], 'decision': ['id', 'target', 'goal', 'treatment', 'reason', 'source', 'timing', 'alternatives', 'result'],
        'issue': ['id', 'symptom', 'version', 'root_cause_status'], 'review': ['id', 'comment', 'dimension', 'version', 'decision'],
        'check': ['id', 'kind', 'status', 'version', 'scope', 'note'], 'cleanup': ['id', 'resource', 'owner', 'status', 'reason'],
        'change': ['subject', 'before', 'after', 'reason', 'affected_steps', 'reused_steps', 'evidence']}
    branches = []
    for kind, required in fields.items():
        props = {key: {'type': 'string', 'minLength': 1} for key in required}
        for key in ('affected_steps', 'reused_steps', 'evidence'):
            if key in props: props[key] = {'type': 'array', 'items': {'type': 'string', 'minLength': 1}}
        if kind == 'task': props['status'] = {'enum': sorted(STEP_STATUSES)}
        if kind == 'decision': props['timing'] = {'enum': ['before', 'during', 'after']}
        if kind == 'issue': props['root_cause_status'] = {'enum': ['confirmed', 'inference', 'unknown']}
        if kind == 'check':
            props['kind'] = {'enum': ['measurement', 'visual', 'listening']}
            props['status'] = {'enum': ['pass', 'fail', 'pending', 'not_applicable']}
        if kind == 'review':
            props['dimension'] = {'enum': ['video', 'process']}
            props['decision'] = {'enum': ['accepted', 'changes_requested', 'deferred', 'pending']}
        branches.append({'if': {'properties': {'kind': {'const': kind}}},
                         'then': {'properties': {'data': {'required': required, 'properties': props}}}})
    return {'$schema': 'https://json-schema.org/draft/2020-12/schema', 'title': 'Compact production event',
            'type': 'object', 'required': ['schema', 'id', 'kind', 'data'], 'additionalProperties': False,
            'properties': {'schema': {'const': 'production-event/1'}, 'id': {'type': 'string', 'minLength': 1, 'maxLength': 128},
                'kind': {'enum': sorted(KINDS)}, 'observed_at': {'type': ['string', 'null'], 'format': 'date-time'},
                'data': {'type': 'object', 'properties': {'media': {'type': 'array', 'items': {
                    'type': 'object', 'required': ['path', 'version', 'scene_ids', 'start_frame', 'end_frame', 'layer', 'label'],
                    'properties': {'path': {'type': 'string'}, 'version': {'type': 'string', 'minLength': 1},
                        'scene_ids': {'type': 'array', 'items': {'type': 'string', 'minLength': 1}},
                        'start_frame': {'type': 'integer', 'minimum': 0}, 'end_frame': {'type': 'integer', 'minimum': 1},
                        'layer': {'type': 'string', 'minLength': 1}, 'label': {'type': 'string', 'minLength': 1}}}}}}}, 'allOf': branches,
            'notes': {'task': 'id, stage for new task, status; updates are patches; retry uses a new id and retry_of',
                      'decision': 'id, target, goal, treatment, reason, source, timing (before/during/after), alternatives, result',
                      'issue': 'id, symptom, version, root_cause_status (confirmed/inference/unknown), evidence; optional links to D/T/shot/review and old/new timebases',
                      'review': 'id, comment, dimension(video/process), version, decision; accepted also requires matching seen_version and evidence; preserve actor, authorization, scope, contentRevision and revision from the actual acceptance receipt; absent actor remains unknown',
                      'change': 'subject, before, after, affected_steps, reused_steps, reason, evidence',
                      'check': 'id, kind, status, version, scope, evidence, note',
                      'cleanup': 'id, resource, owner, status, reason; evidence for released; retained_shared is not stopped',
                      'media': 'Optional data.media cards must use actual data.evidence paths. Global frame range and exact output version are declared; no automatic capture or approval.'}}


def validate_event(event):
    require(isinstance(event, dict) and set(event) <= {'schema', 'id', 'kind', 'data', 'observed_at'}, 'event: unsupported fields')
    require(event.get('schema') == 'production-event/1' and text(event.get('id')) and len(event['id']) <= 128, 'event: schema/id required')
    require(event.get('kind') in KINDS and isinstance(event.get('data'), dict), 'event: kind/data required')
    if event.get('observed_at'): actual_time(event['observed_at'])
    d, kind = event['data'], event['kind']
    if 'evidence' in d:
        require(isinstance(d['evidence'], list) and all(text(x) for x in d['evidence']), 'evidence: file references must be a list')
    if 'media' in d:
        require(isinstance(d['media'], list), 'media: list required')
        for media in d['media']:
            require(isinstance(media, dict) and media.get('path') in d.get('evidence', []), 'media: register each path as evidence')
            require(all(text(media.get(k)) for k in ('version', 'layer', 'label')), 'media: version/layer/label required')
            require(isinstance(media.get('scene_ids'), list) and all(text(s) for s in media['scene_ids']), 'media: stable scene IDs required')
            require(type(media.get('start_frame')) is int and type(media.get('end_frame')) is int and
                    0 <= media['start_frame'] < media['end_frame'], 'media: global frame range required')
    required = {'task': ['id'], 'decision': ['id', 'target', 'goal', 'treatment', 'reason', 'source', 'timing', 'alternatives', 'result'],
                'issue': ['id', 'symptom', 'version', 'root_cause_status'], 'review': ['id', 'comment', 'dimension', 'version', 'decision'],
                'check': ['id', 'kind', 'status', 'version', 'scope', 'note'], 'cleanup': ['id', 'resource', 'owner', 'status', 'reason'],
                'change': ['subject', 'before', 'after', 'reason']}[kind]
    require(all(text(d.get(k)) for k in required), kind + ': required factual fields missing')
    if kind == 'task':
        require('status' not in d or d['status'] in STEP_STATUSES, 'task: unsupported status')
        for k in ('started', 'finished', 'submitted', 'execution_started', 'execution_finished'):
            if k in d: actual_time(d[k])
        require(d.get('wait_kind') in (None, 'resource', 'input', 'unknown'), 'task: wait_kind must distinguish queue/input')
        require('clock_verified' not in d or type(d['clock_verified']) is bool, 'task: clock_verified must be boolean')
        for a, b in (('started', 'finished'), ('execution_started', 'execution_finished')):
            start, finish = actual_time(d.get(a)), actual_time(d.get(b))
            require(not (start and finish) or finish >= start, 'task: actual interval reversed')
    if kind == 'decision': require(d['timing'] in ('before', 'during', 'after'), 'decision: formation time required')
    if kind == 'issue':
        require(d['root_cause_status'] in ('confirmed', 'inference', 'unknown'), 'issue: evidence certainty required')
        if d['root_cause_status'] != 'unknown': require(d.get('evidence'), 'issue: cause evidence required')
    if kind == 'review':
        require(d['dimension'] in ('video', 'process'), 'review: video/process dimension required')
        require(d['decision'] in ('accepted', 'changes_requested', 'deferred', 'pending'), 'review: unsupported decision')
        if d['decision'] == 'accepted':
            require(d.get('seen_version') == d['version'] and d.get('evidence'), 'review: acceptance requires seen version and evidence')
    if kind == 'check':
        require(d['kind'] in ('measurement', 'visual', 'listening'), 'check: unsupported kind')
        require(d['status'] in ('pass', 'fail', 'pending', 'not_applicable'), 'check: unsupported status')
        if d['status'] in ('pass', 'fail'): require(d.get('evidence'), 'check: observation evidence required')
    if kind == 'cleanup' and d['status'] == 'released': require(d.get('evidence'), 'cleanup: release evidence required')
    if kind == 'change':
        require(d.get('evidence') and all(isinstance(d.get(k), list) and all(text(x) for x in d[k]) for k in ('affected_steps', 'reused_steps')), 'change: scope/evidence required')
        require(not set(d['affected_steps']) & set(d['reused_steps']), 'change: affected and reused overlap')
    require(len(json.dumps(event, ensure_ascii=False)) <= 64000, 'event: compact facts only, not full chat/logs')


def record_event(root, contract_path, event, expected_sha256=None):
    validate_event(event)
    path = external(contract_path, root)
    with locked(path):
        before = path.read_bytes(); contract = json.loads(before.decode('utf-8-sig'))
        require(isinstance(contract, dict) and contract.get('schema') == 'pyramid-production/1', 'contract: production object required')
        history = contract.setdefault('process_events', [])
        require(isinstance(history, list), 'event: invalid history')
        index(history, 'event history')
        fingerprint = canonical_hash(event)
        prior = next((e for e in history if e['id'] == event['id']), None)
        if prior:
            require(prior.get('request_sha256') == fingerprint, 'event: id conflict')
            return {'ok': True, 'replayed': True, 'contract_sha256': hashlib.sha256(before).hexdigest()}
        require(expected_sha256 is None or expected_sha256 == hashlib.sha256(before).hexdigest(), 'event: stale writer conflict')
        data = copy.deepcopy(event['data'])
        evidence = []
        for relative in data.get('evidence', []):
            require(isinstance(relative, str) and not Path(relative).is_absolute(), 'evidence: project-relative file required')
            source = external(Path(root) / relative, root)
            require(source.is_file() and source.stat().st_size > 0, 'evidence: actual file missing ' + relative)
            evidence.append({'path': relative, 'sha256': file_hash(source)})
        if event['kind'] == 'task':
            steps = contract.setdefault('steps', [])
            index(steps, 'steps')
            previous = next((s for s in steps if s['id'] == data['id']), None)
            if previous:
                require(previous['status'] not in ('done', 'reused', 'failed', 'cancelled', 'not_applicable')
                        or all(previous.get(k) == v for k, v in data.items()), 'task: terminal attempt is immutable; use a new task id or a separate correction/issue event')
                validate_event({**event, 'data': {**previous, **data}})
                previous.update(data)
            else:
                require(text(data.get('stage')) and data.get('status') in STEP_STATUSES, 'task: new task needs stage/status')
                if data.get('retry_of'):
                    require(any(s['id'] == data['retry_of'] and s['status'] in ('failed', 'cancelled') for s in steps), 'task: retry target not confirmed failed/cancelled')
                steps.append(data)
        elif event['kind'] == 'change':
            steps = {s['id']: s for s in contract.get('steps', [])}
            require(set(data['affected_steps'] + data['reused_steps']) <= set(steps), 'change: unknown step')
            for sid in data['affected_steps']:
                steps[sid]['adopted'] = False
                steps[sid]['superseded_by_event'] = event['id']
        stamp = datetime.now(timezone.utc).isoformat()
        history.append({**copy.deepcopy(event), 'recorded_at': stamp, 'request_sha256': fingerprint,
                        **({'evidence_files': evidence} if evidence else {})})
        contract['updated_at'] = stamp
        replace_text(path, json.dumps(contract, ensure_ascii=False, indent=2, allow_nan=False) + '\n', before)
        return {'ok': True, 'replayed': False, 'event_id': event['id'], 'contract_sha256': file_hash(path)}


def safe(value):
    if value is None or value == '': return '未记录'
    if isinstance(value, (dict, list)): value = json.dumps(value, ensure_ascii=False)
    value = re.sub(r'\b([0-9a-f]{12})[0-9a-f]{52}\b', r'\1…', str(value))
    return value.replace('|', '／').replace('\n', ' ').replace('<', '＜').replace('>', '＞')


def table(headers, rows):
    return ['| ' + ' | '.join(headers) + ' |', '|' + '|'.join(['---'] * len(headers)) + '|'] + [
        '| ' + ' | '.join(safe(c) for c in row) + ' |' for row in rows]


def complete_ai_receipt(data):
    """Check the A1 receipt's data shape; this never authenticates its author."""
    ident = lambda value: isinstance(value, str) and re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.:-]{0,127}', value) is not None
    integer = lambda value: type(value) is int and 0 <= value <= 9007199254740991
    prose = lambda value, limit: isinstance(value, str) and bool(value.strip()) and len(value) <= limit
    actor, authority, scope = data.get('actor'), data.get('authorization'), data.get('scope')
    if not (data.get('kind') == 'ai' and isinstance(actor, dict) and set(actor) == {'kind', 'id'}
            and actor['kind'] == 'agent' and ident(actor['id']) and ident(data.get('projectId'))
            and integer(data.get('contentRevision')) and integer(data.get('revision'))
            and prose(data.get('note'), 4000) and isinstance(data.get('evidence'), list)
            and 1 <= len(data['evidence']) <= 20 and all(prose(e, 2000) for e in data['evidence'])):
        return False
    if not (isinstance(authority, dict) and set(authority) == {'policyId', 'roomId', 'taskId', 'reference', 'fromRevision', 'throughRevision'}
            and all(ident(authority[k]) for k in ('policyId', 'roomId', 'taskId'))
            and prose(authority['reference'], 2000) and integer(authority['fromRevision']) and integer(authority['throughRevision'])):
        return False
    if (data['revision'] != data['contentRevision'] + 1 or
            not authority['fromRevision'] <= data['contentRevision'] <= authority['throughRevision']):
        return False
    return (isinstance(scope, dict) and {'type', 'id'} <= set(scope)
            and set(scope) <= {'type', 'id', 'clipId', 'sequenceId', 'start', 'end'}
            and scope['type'] in ('review', 'shot') and ident(scope['id'])
            and all(ident(scope[k]) for k in ('clipId', 'sequenceId') if k in scope)
            and all(integer(scope[k]) for k in ('start', 'end') if k in scope))


def review_version_state(data, versions, output):
    current = output if data.get('dimension') == 'video' else versions.get('process')
    if data.get('invalidated'):
        return 'invalidated', '验收记录已失效；不沿用为当前接受'
    if data.get('version') and data['version'] != current:
        return 'historical', '历史版本；不沿用为当前接受'
    if data.get('projectId') and data['projectId'] != versions.get('project_id'):
        return 'other_project', '其他工程记录；不沿用为本期接受'
    expected = versions.get('project_revision')
    snapshot = data.get('_review_snapshot', {})
    exact_snapshot = (snapshot.get('projectId') == versions.get('project_id') and
                      expected is not None and snapshot.get('revision') == expected)
    if exact_snapshot and snapshot.get('status') != 'accepted':
        return 'reopened', '当前快照未保持接受；保留原验收记录'
    if complete_ai_receipt(data) and data['projectId'] == versions.get('project_id') and data['scope']['id'] == data.get('id'):
        # Acceptance itself advances N -> N+1 without changing the inspected content.
        # Snapshot attribution also needs the current status event: a later human
        # acceptance can inspect the old AI submission revision without adopting its actor.
        status_messages = [m for m in snapshot.get('messages', []) if isinstance(m, dict) and m.get('kind') == 'status']
        last_status = status_messages[-1] if status_messages else {}
        snapshot_receipt = (exact_snapshot and snapshot.get('contentRevision') == data['revision']
                            and last_status.get('role') == 'ai' and last_status.get('author') == data['actor']['id']
                            and last_status.get('revision') == data['revision']
                            and last_status.get('contentRevision') == data['contentRevision'])
        if (not snapshot and expected == data['revision']) or snapshot_receipt:
            return 'current', '当前已记录 AI 验收（受检内容版与验收提交版分别列出）'
    if data.get('contentRevision') is not None:
        return 'unverified', '工程版本关系待核对；不能仅凭 revision 差异认定内容改变或沿用接受'
    return 'recorded', '本版登记记录' if data.get('version') == current else '版本关系未记录'


def review_rows(records, versions, output):
    """Display receipt provenance without certifying or inventing actor identity."""
    rows = []
    for data in records:
        actor = data.get('actor')
        kind = actor.get('kind') if isinstance(actor, dict) else None
        if kind == 'agent':
            identity = 'AI：' + safe(actor.get('id'))
            if not data.get('authorization'):
                identity += '（授权未记录，不据此认定授权验收）'
        elif kind == 'human':
            identity = '人工：' + safe(actor.get('id'))
        else:
            identity = '身份未记录（不推断人工验收）'
        _, qualification = review_version_state(data, versions, output)
        rows.append([
            [data.get('id'), data.get('dimension'), data.get('record_source')], identity,
            [data.get('comment', data.get('note')), data.get('response'), data.get('revision_note'), data.get('recheck')],
            [data.get('decision', data.get('kind')), data.get('version'), qualification], data.get('evidence'),
            {'authorization': data.get('authorization'), 'scope': data.get('scope'),
             'projectId': data.get('projectId'), 'contentRevision': data.get('contentRevision'),
             'revision': data.get('revision'), 'fingerprint': data.get('fingerprint'),
             'invalidated': data.get('invalidated')}])
    return rows


def review_view(contract, plan, result, root=None, report_path=None):
    """Derive a compact human view; all media must be explicitly registered evidence."""
    versions = contract.get('versions', {})
    output = result.get('output_sha256') or versions.get('output')
    events, steps = contract.get('process_events', []), contract.get('steps', [])
    def start(s):
        value = actual_time(s.get('execution_started') if s.get('clock_verified') is True else s.get('started'))
        return (value is None, value.timestamp() if value else 0, str(s.get('id')))
    flow = []
    for step in sorted(steps, key=start):
        overlap = []
        begin, end = actual_time(step.get('execution_started')), actual_time(step.get('execution_finished'))
        if step.get('clock_verified') is True and step.get('clock_domain') and begin and end:
            for other in steps:
                a, b = actual_time(other.get('execution_started')), actual_time(other.get('execution_finished'))
                if (other is not step and other.get('clock_verified') is True and other.get('clock_domain') == step['clock_domain']
                        and a and b and begin < b and a < end): overlap.append(other['id'])
        dependencies = step.get('depends_on', [])
        actual = '实际并行未核实；不推断串行'
        if step.get('clock_verified') is True and step.get('clock_domain') and begin and end:
            actual = step['execution_started'] + ' → ' + step['execution_finished'] + '；' + (
                '已核实执行重叠：' + ', '.join(overlap) if overlap else '该区间无已证实重叠；不推断跨主机顺序')
        flow.append([step['id'] + ' / ' + step.get('stage', ''),
                     ('合流：' if len(dependencies) > 1 else '前置：') + ', '.join(dependencies) if dependencies else '无强制前置',
                     actual,
                     step.get('reason'), step.get('status'),
                     '、'.join(step.get('outputs', {})) + '；' + safe(step.get('handoff'))])
    scene_plan = {s['id']: s for s in plan.get('scenes', [])}
    phrases = {p['id']: p for p in plan.get('phrases', [])}
    director = []
    for scene in sorted(contract.get('segments', []), key=lambda s: (scene_plan.get(s.get('scene_id'), {}).get('start', float('inf')), str(s.get('scene_id')))):
        ident = scene.get('scene_id'); timing = scene_plan.get(ident, {})
        methods = [m.get('decision', '') + '；' + m.get('reason', '') for m in contract.get('methods', []) if ident in m.get('scene_ids', [])]
        narration = ' '.join(phrases.get(p, {}).get('text', '') for p in timing.get('phrase_ids', []))
        time_range = (str(timing['start']) + '–' + str(timing['end']) + ' 秒') if 'start' in timing and 'end' in timing else '时间未记录'
        director.append([str(ident) + ' / ' + time_range, narration or scene.get('goal'),
                         scene.get('visual'), scene.get('audio'), [scene.get('rhythm'), scene.get('transition'), methods]])
    cards = []
    extensions = {'.png': 'image', '.jpg': 'image', '.jpeg': 'image', '.webp': 'image', '.gif': 'image',
                  '.mp4': 'video', '.webm': 'video', '.mov': 'video', '.mp3': 'audio', '.wav': 'audio', '.m4a': 'audio', '.ogg': 'audio'}
    for event in events:
        data = event.get('data', {})
        registered = {e['path']: e for e in event.get('evidence_files', [])}
        for media in data.get('media', []):
            card = {**media, 'event_id': event['id'], 'review_id': data.get('id'), 'status': '旧版证据' if media.get('version') != output else '本版登记证据',
                    'kind': extensions.get(Path(media.get('path', '')).suffix.lower()), 'url': None, 'absolute': None}
            entry = registered.get(media.get('path'))
            card['sha256'] = entry.get('sha256') if entry else None
            try:
                require(root is not None and entry is not None, '未核验或未登记文件')
                actual = external(Path(root) / media['path'], root)
                require(actual.is_file(), '证据文件缺失')
                require(file_hash(actual) == entry['sha256'], '文件指纹已变')
                require(card['kind'] is not None, '该格式仅保留事实引用，不嵌入播放器')
                card['absolute'] = actual.as_posix()
                card['url'] = quote(Path(os.path.relpath(actual, Path(report_path).parent)).as_posix(), safe='/')
            except (ValueError, OSError, TypeError, KeyError) as exc:
                card['status'] = str(exc)
            cards.append(card)
    questions, latest, latest_checks = [], {}, {}
    originals_view, records, messages_view = [], [], []
    for event in events:
        data = event.get('data', {}); kind = event.get('kind')
        if kind == 'review':
            latest[(data.get('dimension'), data.get('id'))] = data
            records.append({**data, 'revision_note': data.get('revision') if isinstance(data.get('revision'), str) else None,
                            'record_source': 'event:' + event['id']})
        elif kind == 'issue':
            questions.append({'id': 'issue:' + data['id'], 'dimension': 'video', 'version': data.get('new_version') or data['version'],
                'text': data['symptom'], 'context': [data.get('root_cause_status'), data.get('revision'), data.get('remaining')],
                'recommended': 'evidence' if data.get('root_cause_status') == 'unknown' else 'revise'})
        elif kind == 'check': latest_checks[(data.get('id'), data.get('version'))] = data
    for data in latest_checks.values():
        if data.get('status') in ('pending', 'fail'):
            questions.append({'id': 'check:' + data['id'], 'dimension': 'video', 'version': data['version'],
                'text': data['note'], 'context': data.get('scope'), 'recommended': 'evidence' if data['status'] == 'pending' else 'revise'})
    for check in contract.get('checks', []):
        if check.get('status') not in ('pending', 'fail') or (check.get('id'), output) in latest_checks: continue
        questions.append({'id': 'check:' + check['id'], 'dimension': 'video', 'version': output,
            'text': check.get('note'), 'context': [check.get('start_frame'), check.get('end_frame'), check.get('layers'), check.get('bindings')],
            'recommended': 'revise' if check['status'] == 'fail' else 'evidence'})
    review_source = None
    relative = plan.get('production', {}).get('reviews')
    if root is not None and relative:
        require(isinstance(relative, str) and not Path(relative).is_absolute(), 'review source: project-relative file required')
        source_path = external(Path(root) / relative, root)
        source = json.loads(source_path.read_text('utf-8-sig'))
        require(source.get('schema') == 'production-review-source/1' and isinstance(source.get('items'), list), 'review source: normalized snapshot required')
        originals = index(source['items'], 'review source')
        resolutions = {r['id']: r for r in contract.get('reviews', [])}
        review_source = {'path': relative, 'sha256': file_hash(source_path)}
        for ident, original in originals.items():
            resolution = resolutions.get(ident, {})
            messages = [m for m in original.get('messages', []) if isinstance(m, dict)]
            first_message = next((m for m in messages if m.get('kind') == 'original' and isinstance(m.get('text'), str)), None)
            original_scope = (
                {'version': original.get('version'), 'projectId': source.get('projectId'),
                 'contentRevision': first_message.get('contentRevision'), 'revision': first_message.get('revision'),
                 'start_frame': first_message.get('start'), 'end_frame': first_message.get('end'),
                 'clipId': first_message.get('clipId'), 'sequenceId': first_message.get('sequenceId'),
                 'layers': original.get('layers')}
                if first_message is not None else
                {'version': original.get('version'), 'start_frame': original.get('start_frame'),
                 'end_frame': original.get('end_frame'), 'layers': original.get('layers')})
            originals_view.append([ident, first_message['text'] if first_message is not None else original.get('description'),
                                   original_scope, resolution])
            for message in messages:
                messages_view.append([[ident, message.get('id'), message.get('kind')],
                    {'role': message.get('role'), 'author': message.get('author')}, message.get('text'), message.get('createdAt'),
                    {'projectId': source.get('projectId'), 'contentRevision': message.get('contentRevision'),
                     'revision': message.get('revision'), 'clipId': message.get('clipId'),
                     'sequenceId': message.get('sequenceId'), 'start': message.get('start'), 'end': message.get('end'),
                     'attachments': message.get('attachments')}])
            source_records = []
            for number, receipt in enumerate(original.get('acceptanceHistory', [])):
                if isinstance(receipt, dict):
                    source_records.append({**receipt, 'id': ident, 'dimension': 'video',
                        '_review_snapshot': {'projectId': source.get('projectId'), 'revision': source.get('revision'),
                                             'status': original.get('status'), 'contentRevision': original.get('contentRevision'),
                                             'messages': messages},
                        'record_source': relative + '#' + ident + '/acceptanceHistory/' + str(number)})
            records.extend(source_records)
            # Avoid a duplicate question, but never hide the original remark or its version.
            if ('video', ident) in latest: continue
            if original.get('status') == 'accepted' and source_records and review_version_state(source_records[-1], versions, output)[0] == 'current':
                continue
            questions.append({'id': 'original:' + ident, 'dimension': 'video', 'version': output,
                'text': original.get('description'), 'context': {'原版本': original.get('version'),
                    ('当前快照范围' if messages else '原范围'): [original.get('start_frame'), original.get('end_frame')], '处理': resolution},
                'recommended': 'evidence' if resolution.get('status') == 'resolved' else 'revise'})
    for (dimension, ident), data in latest.items():
        current = output if dimension == 'video' else versions.get('process')
        qualification, _ = review_version_state(data, versions, output)
        current_scope = data.get('version') == current and qualification in ('current', 'recorded')
        if data.get('decision') == 'accepted' and current_scope: continue
        questions.append({'id': dimension + ':' + ident, 'dimension': dimension, 'version': data['version'], 'text': data['comment'],
                          'context': [data.get('response'), data.get('revision'), data.get('recheck')],
                          'recommended': 'revise' if data.get('decision') == 'changes_requested' else 'evidence'})
    for question in questions:
        question['options'] = [{'id': 'evidence', 'label': '先补充或核对证据，再决定'},
                               {'id': 'revise', 'label': '继续修改这个范围后复审'},
                               {'id': 'accept', 'label': '我看过所列版本，这个范围可以接受'},
                               {'id': 'defer', 'label': '暂缓决定，保留问题'}]
    return {'project_id': versions.get('project_id'), 'output': output, 'process': versions.get('process'),
            'fact_sha256': canonical_hash(contract), 'plan_sha256': canonical_hash(plan), 'goal': contract.get('goal'),
            'flow': flow, 'director': director, 'media': cards, 'questions': questions, 'review_source': review_source,
            'original_reviews': originals_view, 'review_records': review_rows(records, versions, output),
            'review_messages': messages_view}


def human_markdown(view):
    lines = ['## A. 制作过程与评审报告', '', '### A.1 本版看什么', '',
             '项目：' + safe(view['project_id']) + '；成片版本：' + safe(view['output']) + '；流程版本：' + safe(view['process']),
             '', '目标：' + safe(view['goal']), '', '### A.2 顺序、并行与合流', '',
             *table(['任务', '计划依赖', '实际执行依据', '理由', '状态', '实得/下一步'], view['flow']), '',
             '### A.3 按成片顺序的编导表', '',
             *table(['单元与全局范围', '内容/旁白', '画面与动作', '声音', '节奏、衔接与理由'], view['director']), '',
             '### A.4 同版证据与历史对照', '']
    if not view['media']: lines += ['未登记可看听证据；不据此声称审阅材料齐全。', '']
    for card in view['media']:
        lines += ['**' + safe(card.get('label')) + '** — ' + safe(card['status']),
                  '版本：' + safe(card.get('version')) + '；单元/问题：' + safe([card.get('scene_ids'), card.get('review_id')]) +
                  '；成片帧：' + safe(card.get('start_frame')) + '–' + safe(card.get('end_frame')) + '；声画层：' + safe(card.get('layer'))]
        if card['absolute']:
            prefix = '!' if card['kind'] == 'image' else ''
            lines.append(prefix + '[' + safe(card.get('label')).replace('[', '［').replace(']', '］') + '](<' + card['absolute'] + '>)')
        lines += ['登记和文件校验不代替实际观看/听辨；旧版证据不替新版背书。', '']
    lines += ['### A.5 原意见、后续评审与验收记录', '',
              *table(ORIGINAL_REVIEW_HEADERS, view['original_reviews']), '',
              '消息历史按原角色、时刻与版本保留；状态消息只表示当时记录，不判定当前验收。', '',
              *table(REVIEW_MESSAGE_HEADERS, view['review_messages']), '',
              *table(REVIEW_HEADERS, view['review_records']), '',
              '验收者、授权、证据和所核对版本按原记录展示；缺失身份不推断为人工。报告不认证调用者，也不单独授予 AI 验收权限。', '',
              '### A.6 待评审问题与可选处理', '',
              '所有选项默认未选择。建议不是决定；空白不代表批准。选择和备注保存为意见草稿。文案仍须用户审核；其他环节可按用户已授权范围由 AI 验收，并如实记录验收者、授权、证据及版本。', '']
    if not view['questions']: lines += ['当前未登记待选择问题；这不等于用户已接受。', '']
    for question in view['questions']:
        lines += ['**' + safe(question['id']) + '** · ' + safe(question['text']),
                  '版本/范围：' + safe([question['version'], question['dimension'], question['context']])]
        for option in question['options']:
            lines.append('- [ ] ' + option['label'] + ('（建议）' if option['id'] == question['recommended'] else ''))
        lines += ['选择与补充意见：请写在受管区外或使用同名 HTML 的选项。', '']
    return lines


def managed_block(ident, body):
    return '\n'.join([f'<!-- production:auto:{ident}:start -->',
                      '<!-- production:digest:' + hashlib.sha256(body.encode()).hexdigest() + ' -->', body,
                      f'<!-- production:auto:{ident}:end -->', '', f'<!-- production:user:{ident} -->', ''])


def render_review_html(view, markdown):
    """Offline derived view. Choices are local drafts, never executable acceptance."""
    esc = lambda value: html.escape(safe(value), quote=True)
    def grid(headers, rows):
        return '<div class="scroll"><table><thead><tr>' + ''.join('<th>' + esc(h) + '</th>' for h in headers) + '</tr></thead><tbody>' + ''.join(
            '<tr>' + ''.join('<td>' + esc(c) + '</td>' for c in row) + '</tr>' for row in rows) + '</tbody></table></div>'
    report_hash = hashlib.sha256(markdown.encode('utf-8')).hexdigest()
    identity = {k: view[k] for k in ('project_id', 'output', 'process', 'fact_sha256', 'plan_sha256')}
    identity['report_sha256'] = report_hash
    chunks = ['<!-- production:view:1 -->\n<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">',
        '<meta name="viewport" content="width=device-width,initial-scale=1"><title>制作与声画评审</title>',
        '<style>body{font:16px/1.65 system-ui,sans-serif;background:#f4f6f8;color:#17212a;margin:0}main{max-width:1320px;margin:auto;padding:28px}h1,h2{line-height:1.3}section,details{background:white;border:1px solid #d9e0e5;border-radius:12px;padding:22px;margin:20px 0}.scroll{overflow:auto}table{border-collapse:collapse;width:100%}td,th{text-align:left;vertical-align:top;padding:10px;border-bottom:1px solid #dce3e9;min-width:130px}th{background:#edf4f6}article{padding:16px;border:1px solid #dae1e5;margin:14px 0;border-radius:8px}img,video{max-width:100%;max-height:480px}audio{width:100%}.notice{background:#fff3d5;padding:14px;border-radius:8px}label{display:block;padding:9px}textarea{box-sizing:border-box;width:100%;min-height:90px;font:inherit}button{font:inherit;padding:10px 15px;margin:8px 8px 0 0;border:1px solid #718a92;border-radius:6px;cursor:pointer;background:white}button.primary{background:#145963;color:white}pre{white-space:pre-wrap;overflow-wrap:anywhere;font-size:13px}.muted{color:#52606c}.sticky{position:sticky;bottom:0;background:#f4f6f8ed;padding:12px;border-top:1px solid #c9d4dc}</style></head><body><main>',
        '<h1>制作与声画评审</h1><p>项目 ' + esc(view['project_id']) + ' · 成片 ' + esc(view['output']) + ' · 流程 ' + esc(view['process']) + '</p>',
        '<p class="muted">本页来自同一制作记录。报告版本 ' + report_hash[:12] + '；技术检查、实际观听、人工或授权 AI 验收分别记录。</p>',
        '<section><h2>这版看什么</h2><p>' + esc(view['goal']) + '</p></section>',
        '<section><h2>顺序、并行与合流</h2>' + grid(['任务', '计划依赖', '实际执行依据', '理由', '状态', '实得/下一步'], view['flow']) + '</section>',
        '<section><h2>按成片顺序看设计</h2>' + grid(['单元与全局范围', '内容/旁白', '画面与动作', '声音', '节奏、衔接与理由'], view['director']) + '</section>',
        '<section><h2>真实声画证据</h2><p>本版、旧版与未核验分别标明；文件可读和指纹吻合不等于已经视听通过。</p>']
    if not view['media']: chunks.append('<p class="notice">未登记可看听证据；审阅材料尚不完整。</p>')
    for card in view['media']:
        chunks += ['<article><h3>' + esc(card.get('label')) + '</h3><p>' + esc(card['status']) + ' · 版本 ' + esc(card.get('version')) +
                   ' · 单元/问题 ' + esc([card.get('scene_ids'), card.get('review_id')]) + ' · 成片帧 ' + esc(card.get('start_frame')) + '–' + esc(card.get('end_frame')) + ' · ' + esc(card.get('layer')) + '</p>']
        if card['url']:
            url = html.escape(card['url'], quote=True)
            if card['kind'] == 'image': chunks.append('<img loading="lazy" src="' + url + '" alt="' + esc(card.get('label')) + '">')
            else: chunks.append('<' + card['kind'] + ' controls preload="none" src="' + url + '"></' + card['kind'] + '>')
            chunks.append('<p><a href="' + url + '" target="_blank" rel="noopener">打开登记原件</a></p>')
        else: chunks.append('<p class="notice">未嵌入：' + esc(card['status']) + '</p>')
        chunks.append('</article>')
    chunks += ['</section><section><h2>原意见与后续评审记录</h2>',
               grid(ORIGINAL_REVIEW_HEADERS, view['original_reviews']),
               '<p>消息历史按原角色、时刻与版本保留；状态消息只表示当时记录，不判定当前验收。</p>',
               grid(REVIEW_MESSAGE_HEADERS, view['review_messages']),
               grid(REVIEW_HEADERS, view['review_records']),
               '<p>身份、授权、证据与所核对版本按原记录展示；身份未记录时不推断人工验收。报告不认证调用者或授予验收权限。文案仍须用户审核，其他环节可按用户已授权范围由 AI 验收。</p>',
               '</section><section><h2>逐条评审</h2><p class="notice">选项默认未选择，建议不代表你的决定。选择先保存为本机草稿；下载后交给 AI 核对版本并记录，不会直接修改工程或标记人工通过。报告更新后不会沿用旧版选择，请下载留存；旧版草稿仍绑定旧报告。</p><form id="review">']
    for i, question in enumerate(view['questions']):
        chunks += ['<article data-question="' + str(i) + '"><h3>' + esc(question['id']) + ' · ' + esc(question['text']) + '</h3>',
                   '<p>所评版本：' + esc(question['version']) + '；对象：' + esc(question['dimension']) + '；上下文：' + esc(question['context']) + '</p>']
        for option in question['options']:
            chunks.append('<label><input type="radio" name="q' + str(i) + '" value="' + option['id'] + '"> ' + esc(option['label']) +
                          (' <strong>（建议）</strong>' if option['id'] == question['recommended'] else '') + '</label>')
        chunks += ['<label>你的补充意见<textarea name="note' + str(i) + '" placeholder="可以只留言，留空不代表接受。"></textarea></label></article>']
    if not view['questions']: chunks.append('<p>当前未登记待选问题；这不表示作品或流程已获接受。</p>')
    chunks += ['</form><div class="sticky"><button class="primary" id="download" type="button">下载评审意见草稿</button><button id="clear" type="button">清空本版草稿</button><span id="status" aria-live="polite">未选择</span></div></section>',
               '<details><summary>AI / 技术溯源与保留的用户原话</summary><pre>' + html.escape(markdown) + '</pre></details>',
               '<script type="application/json" id="review-data">' + json.dumps({'identity': identity, 'questions': view['questions']}, ensure_ascii=True).replace('<', '\\u003c') + '</script>',
               '''<script>
const data = JSON.parse(document.getElementById('review-data').textContent);
const form = document.getElementById('review'), status = document.getElementById('status');
const key = 'production-review-draft:' + encodeURIComponent(data.identity.project_id || 'unbound') + ':' + data.identity.report_sha256;
let unsaved = false;
function collect() {
  return data.questions.map((q, i) => ({id:q.id, dimension:q.dimension, version:q.version,
    option:form.querySelector('input[name="q'+i+'"]:checked')?.value || null,
    comment:form.elements['note'+i]?.value || ''}));
}
function save() {
  const rows = collect();
  try { localStorage.setItem(key, JSON.stringify(rows)); unsaved = false;
    status.textContent = '已保存本机草稿；请下载交回，尚未提交'; }
  catch { unsaved = true; status.textContent = '浏览器无法保存草稿，请离开前下载'; }
}
try {
  const saved = JSON.parse(localStorage.getItem(key) || 'null');
  if (Array.isArray(saved)) {
    for (const [i,q] of data.questions.entries()) {
      const row = saved.find(r => r.id === q.id && r.version === q.version && r.dimension === q.dimension);
      if (!row) continue;
      if (q.options.some(o => o.id === row.option)) form.querySelector('input[name="q'+i+'"][value="'+row.option+'"]').checked = true;
      if (typeof row.comment === 'string') form.elements['note'+i].value = row.comment;
    }
    status.textContent = '已恢复本版本机草稿，尚未提交';
  }
} catch { status.textContent = '未选择；本机草稿无法读取，可重新填写后下载'; }
form.addEventListener('input', save); form.addEventListener('change', save);
document.getElementById('download').addEventListener('click', () => {
  const payload = {schema:'production-review-draft/1', ...data.identity, exported_at:new Date().toISOString(),
    status:'draft', items:collect(), note:'Human-selected draft only; blank is not approval. Verify original user evidence before recording acceptance.'};
  const url = URL.createObjectURL(new Blob([JSON.stringify(payload,null,2)],{type:'application/json;charset=utf-8'}));
  const a = document.createElement('a'); a.href = url; a.download = 'production-review-'+data.identity.report_sha256.slice(0,12)+'.json';
  a.click(); setTimeout(() => URL.revokeObjectURL(url), 1000); unsaved = false;
  status.textContent = '已下载意见草稿；尚未写入工程或接受状态';
});
document.getElementById('clear').addEventListener('click', () => {
  form.reset(); try { localStorage.removeItem(key); } catch {} unsaved = false; status.textContent = '未选择';
});
window.addEventListener('beforeunload', e => { if (unsaved) { e.preventDefault(); e.returnValue=''; } });
</script></main></body></html>''']
    return '\n'.join(chunks)


def render_markdown(contract, plan, result, human=None, metadata=None):
    human = human or review_view(contract, plan, result)
    sections = [[] for _ in SECTIONS]
    events = contract.get('process_events', [])
    bykind = lambda kind: [e for e in events if e['kind'] == kind]
    versions = contract.get('versions', {})
    sections[0] += ['当前范围：' + safe(contract.get('scope')), '',
        '状态：' + ('技术门禁通过；实际观听与人工或授权 AI 验收仍独立。' if result.get('ok') is True else '制作中／未运行完整交付门禁；不推断完成或通过。'), '',
        '本版输出：' + safe(result.get('output_sha256') or versions.get('output')), '',
        '待判断：' + safe(result.get('pending_checks', []) + result.get('pending_reviews', [])), '',
        '实际时间未记录：' + safe(result.get('unverified_execution_times', [])), '']
    sections[0] += table(['版本关系', '当前依据'], [[k, versions.get(k)] for k in
        ('project_id', 'series_episode', 'script', 'director_script', 'project_revision', 'process', 'framework', 'methods')]
        + [['报告事实更新时间', contract.get('updated_at')], ['成片帧率与时基', [plan.get('fps'), contract.get('timebase', '片段局部帧；全局位置由场景起点派生')]], ['事实源指纹', canonical_hash(contract)]])
    latest_reviews = {(e['data']['dimension'], e['data']['id']): e['data'] for e in bykind('review')}
    pending = [d['id'] + '：' + d['comment'] for d in latest_reviews.values() if d['decision'] in ('pending', 'changes_requested')]
    if pending: sections[0] += ['', '待评审项：' + safe(pending)]
    sections[1] += ['目标：' + safe(contract.get('goal')), '', '采用基线：' + safe(contract.get('baseline')), '',
                    '观众与风格边界：' + safe(contract.get('audience_style')), '', '已审主稿/来源：' + safe(versions.get('script')), '']
    sections[2] += table(['镜头/目标', '节奏与画面', '声音与衔接', '执行/检查'], [
        [str(s.get('scene_id')) + ' / ' + str(s.get('goal')), str(s.get('rhythm')) + ' / ' + str(s.get('visual')),
         str(s.get('audio')) + ' / ' + str(s.get('transition')), [s.get('step_ids'), s.get('check_ids')]] for s in contract.get('segments', [])])
    sections[2] += ['', '### 决策卡与采用方法', '']
    sections[2] += table(['决策/对象/目标', '采用处理与理由', '重要取舍', '出处/形成时点', '实得结果'], [
        [d.get('id') + ' / ' + d.get('target') + ' / ' + d.get('goal'), d.get('treatment') + '；' + d.get('reason'),
         d.get('alternatives'), d.get('source') + ' / ' + d.get('timing'), d.get('result')] for d in [e['data'] for e in bykind('decision')]])
    sections[2] += ['', *table(['方法/来源', '采用与未选', '理由', '作用范围/执行/检查'], [
        [m.get('id'), [m.get('decision'), m.get('alternative')], m.get('reason'),
         [m.get('source'), m.get('source_sha256'), m.get('source_version'),
          {'入口': m.get('entry_id'), '入口路径': m.get('entry_source')},
          m.get('scene_ids'), m.get('step_ids'), m.get('check_ids')]] for m in contract.get('methods', [])]), '',
          '本次门禁方法核验：' + safe(result.get('adopted_methods', '未运行门禁；仅展示已记录采用事实')), '']
    sections[2] += table(['事件/本地帧', '对象与动作', '声音决定', '依据'], [
        [str(e.get('id')) + ' / ' + str(e.get('local_frame')), [e.get('target'), e.get('action')], e.get('sound'), e.get('reason')]
        for e in contract.get('events', [])])
    steps = contract.get('steps', [])
    sections[3] += ['计划依赖决定必须等待什么；在途重叠不证明服务器同时执行。资源排队与等待输入分别记录。', '',
                    '只有同一已核对时钟域的 execution_started/execution_finished 才用于判断实际执行重叠；缺时间写未记录。', '',
                    '### 依赖图', '', '```mermaid', 'flowchart LR']
    nodes = {s['id']: 'T' + str(i) for i, s in enumerate(steps)}
    for s in steps:
        label = re.sub(r'[^\w .:-]', '_', s['id'])
        sections[3].append(f'  {nodes[s["id"]]}["{label}"]')
        for parent in s.get('depends_on', []):
            if parent in nodes: sections[3].append(f'  {nodes[parent]} --> {nodes[s["id"]]}')
    sections[3] += ['```', '', '### 原子执行：计划与实际', '']
    def ordering(s):
        stamp = actual_time(s.get('started'))
        return (stamp is None, stamp.timestamp() if stamp else 0, str(s['id']))
    rows = []
    for s in sorted(steps, key=ordering):
        overlap = []
        verified_overlap = []
        start, finish = actual_time(s.get('started')), actual_time(s.get('finished'))
        if start and finish:
            for other in steps:
                a, b = actual_time(other.get('started')), actual_time(other.get('finished'))
                if other is not s and a and b and start < b and a < finish: overlap.append(other['id'])
        ex_start, ex_finish = actual_time(s.get('execution_started')), actual_time(s.get('execution_finished'))
        if s.get('clock_verified') is True and s.get('clock_domain') and ex_start and ex_finish:
            for other in steps:
                a, b = actual_time(other.get('execution_started')), actual_time(other.get('execution_finished'))
                if (other is not s and other.get('clock_verified') is True and other.get('clock_domain') == s['clock_domain']
                        and a and b and ex_start < b and a < ex_finish): verified_overlap.append(other['id'])
        rows.append([s['id'] + ' / ' + s.get('stage', '') + ' / ' + str(s.get('planned_order', '未记录')),
            s.get('status'), [s.get('depends_on'), s.get('reason'), s.get('decision_ids')],
            [s.get('executor'), s.get('tool_version'), s.get('resources')],
            safe(s.get('started')) + ' → ' + safe(s.get('finished')),
            {'提交': s.get('submitted'), '在途重叠': overlap, '等待类型': s.get('wait_kind'), '执行时钟域': s.get('clock_domain'),
             '服务器执行': [s.get('execution_started'), s.get('execution_finished')],
             '实际并行': ('已核实执行重叠：' + ', '.join(verified_overlap)) if verified_overlap else '未证实重叠；不推断串行'},
            [s.get('inputs'), s.get('outputs'), s.get('handoff'), s.get('retry_of'), s.get('adopted')]])
    sections[3] += table(['操作/阶段/计划序', '状态', '前置/原因/决策', '执行者/工具/资源', '在途起止（旧合同为执行起止）', '串并行与等待', '输出与下一步'], rows)
    sections[3] += ['', '计划偏差与合流：' + safe(contract.get('plan_deviations')), '', '并发组/共同输入/写入范围/资源绑定/接收方：' + safe(contract.get('parallel_groups')), '']
    sections[4] += ['<a id="修订闭环"></a>', '', '根因状态保留已证实、推断或待查；原意见和旧版本时码不被新判断覆盖。', '']
    sections[4] += table(['事件/原意见与版本', '根因资格/证据', '设计/任务/产物/方法链', '实际修改/新版/未排除项'], [
        [[d.get('id'), d.get('symptom'), d.get('version'), d.get('review_id'), d.get('original_range')],
         [d.get('root_cause_status'), d.get('root_cause'), d.get('evidence')],
         [d.get('scene_ids'), d.get('decision_ids'), d.get('step_ids'), d.get('input_assets'), d.get('methods')],
         [d.get('revision'), d.get('new_version'), d.get('new_range'), d.get('remaining')]] for d in [e['data'] for e in bykind('issue')]])
    sections[4] += ['', *table(['上游变化', '影响与复用', '理由与证据'], [
        [[e['data'].get('subject'), e['data'].get('before'), e['data'].get('after')],
         [e['data'].get('affected_steps'), e['data'].get('reused_steps')], [e['data'].get('reason'), e['data'].get('evidence')]] for e in bykind('change')]), '',
         '原评审闭环索引：' + safe(contract.get('reviews')), '']
    sections[5] += table(['检查', '范围/版本/类型', '状态与证据', '发现'], [
        [c.get('id'), [c.get('start_frame'), c.get('end_frame'), c.get('bindings'), c.get('kind')],
         [c.get('status'), c.get('evidence_asset')], c.get('note')] for c in contract.get('checks', [])])
    sections[5] += ['', *table(['追加检查事件', '内容'], [[e['id'], e['data']] for e in bykind('check')]), '',
          '**视频效果与制作流程分别接受；技术通过不自动形成验收。** 人工或授权 AI 的验收者、授权范围与证据按实际记录展示。下表不认证调用者身份。', '',
          *table(ORIGINAL_REVIEW_HEADERS, human['original_reviews']), '',
          '消息历史不判定当前验收。', '', *table(REVIEW_MESSAGE_HEADERS, human['review_messages']), '',
          *table(REVIEW_HEADERS, human['review_records'])]
    sections[6] += ['交付与工程入口：' + safe(contract.get('deliverables')), '', '资源收尾（只释放本任务占用，保留共享服务）：', '']
    sections[6] += table(['资源/归属', '状态', '理由/证据'], [[e['data'].get('resource') + ' / ' + e['data'].get('owner'),
        e['data'].get('status'), [e['data'].get('reason'), e['data'].get('evidence')]] for e in bykind('cleanup')])
    sections[6] += ['', '可复用经验与边界：' + safe(contract.get('lessons')), '',
        '版本、真实文件和视听范围需回查原证据；没有记录不倒推工时、原因或用户接受。', '']
    meta = ('<!-- production:source:' + json.dumps(metadata, ensure_ascii=True) + ' -->\n') if metadata else ''
    lines = ['# 金字塔制作记录', '', '每节受管区由同一事实源生成；用户评论写在各受管区之外，重新生成保留原位。', '',
             managed_block('human', meta + '\n'.join(human_markdown(human))), '', '## B. AI / 技术溯源区', '']
    for i, title in enumerate(SECTIONS):
        body = '\n'.join([f'## {i}. {title}', '', *sections[i]])
        digest = hashlib.sha256(body.encode()).hexdigest()
        lines += [f'<!-- production:auto:{i}:start -->', f'<!-- production:digest:{digest} -->', body,
                  f'<!-- production:auto:{i}:end -->', '', f'<!-- production:user:{i} -->', '']
    return '\n'.join(lines)


def write_record(root, contract, plan, result, contract_path=None, plan_path=None):
    """Serialize fact-source and report writers; reject an obsolete source snapshot."""
    require(isinstance(contract, dict) and isinstance(plan, dict) and isinstance(result, dict), 'record: JSON objects required')
    source = external(contract_path or Path(root) / 'production/production.json', root)
    with locked(source):
        require(canonical_hash(json.loads(source.read_text('utf-8-sig'))) == canonical_hash(contract),
                'record: stale contract snapshot; reread current facts before regeneration')
        if plan_path is not None:
            plan_source = external(plan_path, root)
            require(canonical_hash(json.loads(plan_source.read_text('utf-8-sig'))) == canonical_hash(plan), 'record: stale plan snapshot')
        return _write_record(root, contract, plan, result, source, plan_path)


def _write_record(root, contract, plan, result, source, plan_path=None):
    root = Path(root).resolve()
    rel = contract.get('report_path', 'production/金字塔制作记录.md')
    require(isinstance(rel, str) and not Path(rel).is_absolute(), 'record: project-relative report_path required')
    path = external(root / rel, root)
    path.parent.mkdir(parents=True, exist_ok=True)
    human = review_view(contract, plan, result, root, path)
    metadata = {'contract': Path(os.path.relpath(source, root)).as_posix(), 'fact_sha256': canonical_hash(contract),
                'plan': Path(os.path.relpath(plan_path, root)).as_posix() if plan_path is not None else None,
                'plan_sha256': canonical_hash(plan),
                'review_source': human['review_source'],
                'media': [{'path': c['path'], 'sha256': c['sha256']} for c in human['media'] if c['url']]}
    fresh = render_markdown(contract, plan, result, human, metadata)
    html_path = external(path.with_suffix('.html'), root)
    with locked(path):
        html_before = html_path.read_bytes() if html_path.exists() else None
        require(html_before is None or html_before.startswith(b'<!-- production:view:1 -->'),
                'record: HTML target belongs to another document; choose a different report_path')
        before = path.read_bytes() if path.exists() else None
        previous = before.decode('utf-8-sig').replace('\r\n', '\n') if before else ''
        if '<!-- production:auto:' in previous:
            updated = previous
            for i in ['human', *range(7)]:
                pattern = rf'<!-- production:auto:{i}:start -->.*?<!-- production:auto:{i}:end -->'
                if i == 'human' and '<!-- production:auto:human:' not in updated:
                    block = re.search(pattern, fresh, re.S).group(0)
                    updated = block + '\n\n<!-- production:user:human -->\n\n## B. AI / 技术溯源区\n\n' + updated
                    continue
                require(len(re.findall(pattern, updated, re.S)) == 1, 'record: generated markers damaged; preserve file and repair explicitly')
                old = re.search(pattern, updated, re.S).group(0)
                content = re.fullmatch(r'<!-- production:auto:(?:human|\d):start -->\n<!-- production:digest:([0-9a-f]{64}) -->\n(.*)\n<!-- production:auto:(?:human|\d):end -->', old, re.S)
                require(content is not None and hashlib.sha256(content[2].encode()).hexdigest() == content[1],
                        'record: generated text was edited; preserve it and move comments outside managed markers before regeneration')
                block = re.search(pattern, fresh, re.S).group(0)
                updated = re.sub(pattern, lambda _: block, updated, flags=re.S)
        else:
            # Existing hand-written equivalent report is retained in full; no
            # attempt to guess which prose is a human comment.
            updated = fresh + ('\n### 既有记录（原文保留）\n\n' + previous if previous else '')
        if before and '<!-- production:auto:' not in previous:
            history = external(root / 'production/history', root); history.mkdir(parents=True, exist_ok=True)
            snapshot = history / ('record-' + hashlib.sha256(before).hexdigest() + '.md')
            if not snapshot.exists():
                with snapshot.open('xb') as stream: stream.write(before)
        if previous != updated: replace_text(path, updated, before)
        view_html = render_review_html(human, updated)
        if html_before != view_html.encode('utf-8'):
            replace_text(html_path, view_html, html_before)
    return path


def freeze_record(root, path):
    """A small immutable review snapshot, not a second editable master report."""
    path = external(path, root)
    data = path.read_bytes()
    source_match = re.search(r'<!-- production:source:(.*?) -->', data.decode('utf-8-sig'), re.S)
    if source_match:
        metadata = json.loads(source_match[1])
        source = external(Path(root) / metadata['contract'], root)
        require(canonical_hash(json.loads(source.read_text('utf-8-sig'))) == metadata['fact_sha256'], 'record: stale report fact source; regenerate before freeze')
        if metadata.get('plan'):
            plan_source = external(Path(root) / metadata['plan'], root)
            require(canonical_hash(json.loads(plan_source.read_text('utf-8-sig'))) == metadata['plan_sha256'], 'record: stale report plan; regenerate before freeze')
        for media in metadata.get('media', []):
            source = external(Path(root) / media['path'], root)
            require(source.is_file() and file_hash(source) == media['sha256'], 'record: stale report evidence; regenerate before freeze')
        if metadata.get('review_source'):
            review = metadata['review_source']; source = external(Path(root) / review['path'], root)
            require(source.is_file() and file_hash(source) == review['sha256'], 'record: stale review source; regenerate before freeze')
    target = external(Path(root) / 'production/history' / ('record-' + hashlib.sha256(data).hexdigest() + '.md'), root)
    target.parent.mkdir(parents=True, exist_ok=True)
    if not target.exists():
        with target.open('xb') as stream: stream.write(data)
    require(target.read_bytes() == data, 'record: frozen snapshot was changed; preserve and investigate')
    html_path = path.with_suffix('.html')
    if html_path.is_file():
        view = html_path.read_text('utf-8')
        require(view.startswith('<!-- production:view:1 -->') and hashlib.sha256(data).hexdigest() in view,
                'record: stale derived HTML; regenerate before freeze')
        if source_match:
            for media in metadata.get('media', []):
                actual = Path(root) / media['path']
                old_url = quote(Path(os.path.relpath(actual, path.parent)).as_posix(), safe='/')
                new_url = quote(Path(os.path.relpath(actual, target.parent)).as_posix(), safe='/')
                view = view.replace('src="' + old_url + '"', 'src="' + new_url + '"')
                view = view.replace('href="' + old_url + '"', 'href="' + new_url + '"')
        frozen_html = external(target.with_suffix('.html'), root)
        if not frozen_html.exists():
            with frozen_html.open('x', encoding='utf-8') as stream: stream.write(view)
        require(frozen_html.read_text('utf-8') == view, 'record: frozen HTML was changed; preserve and investigate')
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['schema', 'record', 'report', 'freeze'])
    for key in ('root', 'contract', 'event', 'plan'): parser.add_argument('--' + key, type=Path)
    parser.add_argument('--expected-sha256')
    args = parser.parse_args()
    try:
        if args.command == 'schema': result = event_schema()
        else:
            require(args.root is not None and args.contract is not None, 'root/contract required')
            path = external(args.contract, args.root)
            if args.command == 'freeze':
                contract = json.loads(path.read_text('utf-8-sig'))
                require(isinstance(contract, dict), 'contract: object required')
                rel = contract.get('report_path', 'production/金字塔制作记录.md')
                require(isinstance(rel, str) and not Path(rel).is_absolute(), 'record: relative report_path required')
                record = external(args.root / rel, args.root)
                snapshot = freeze_record(args.root, record)
                result = {'ok': True, 'snapshot': str(snapshot), 'report_sha256': file_hash(record)}
                if snapshot.with_suffix('.html').is_file(): result['review_html_snapshot'] = str(snapshot.with_suffix('.html'))
            elif args.command == 'record':
                require(args.event is not None, '--event required')
                event = json.loads(external(args.event, args.root).read_text('utf-8-sig'))
                result = record_event(args.root, path, event, args.expected_sha256)
                if args.plan is not None:
                    contract = json.loads(path.read_text('utf-8-sig'))
                    plan = json.loads(external(args.plan, args.root).read_text('utf-8-sig'))
                    result['report'] = str(write_record(args.root, contract, plan, {}, path, args.plan))
                    result['review_html'] = str(Path(result['report']).with_suffix('.html'))
                    result['production_ready'] = False
            else:
                require(args.plan is not None, '--plan required')
                contract = json.loads(path.read_text('utf-8-sig'))
                plan = json.loads(external(args.plan, args.root).read_text('utf-8-sig'))
                record = write_record(args.root, contract, plan, {}, path, args.plan)
                result = {'ok': True, 'report': str(record), 'review_html': str(record.with_suffix('.html')), 'production_ready': False}
        print(json.dumps(result, ensure_ascii=False)); return 0
    except (ValueError, OSError, KeyError, TypeError, AttributeError) as exc:
        print(json.dumps({'ok': False, 'error': str(exc)}, ensure_ascii=False)); return 1


if __name__ == '__main__': raise SystemExit(main())
