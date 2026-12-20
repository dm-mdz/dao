"""Read-only pre-render check for a CutBuddy project snapshot.

CutBuddy itself already rejects clips beyond the timeline or source range and fails
when media is missing or offline. This adds the timeline facts it allows but that
often mean a mistake: stretches with no picture, sound running past the last
picture, and overlapping clips on one track. Every finding is a candidate for a
human decision (an intentional black or overlap stays valid), never an auto-fix.

Usage:
  python qi/public/engine/tools/workbench.py --config <machine> api --project-id ID project > project.json
  python qi/public/engine/tools/planning/render_check.py project.json [--json]
"""
import argparse
import json
from pathlib import Path
import sys

AUDIO_KINDS = {'audio'}
PICTURE_KINDS = {'video', 'image', 'text', 'component'}


def _merge(intervals):
    merged = []
    for start, end in sorted(intervals):
        if end <= start:
            continue
        if merged and start <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], end)
        else:
            merged.append([start, end])
    return merged


def _gaps(covered, start, end):
    gaps, cursor = [], start
    for a, b in covered:
        if a > cursor:
            gaps.append((cursor, min(a, end)))
        cursor = max(cursor, b)
        if cursor >= end:
            break
    if cursor < end:
        gaps.append((cursor, end))
    return [(a, b) for a, b in gaps if b > a]


def _sequence_has(project, sequence_id, kinds_tracks, seen=None):
    """Whether a compound sequence contains an enabled clip on a track of the given kind."""
    seen = seen or set()
    if sequence_id in seen:
        return False
    seen = seen | {sequence_id}
    sequence = next((s for s in project.get('sequences', []) if s.get('id') == sequence_id), None)
    if not sequence:
        return False
    tracks = {t['id']: t for t in sequence.get('tracks', [])}
    for clip in sequence.get('clips', []):
        track = tracks.get(clip.get('trackId'))
        if not track or clip.get('enabled', True) is False or track.get('kind') not in kinds_tracks:
            continue
        if clip.get('sequenceId'):
            if _sequence_has(project, clip['sequenceId'], kinds_tracks, seen):
                return True
        else:
            return True
    return False


def check(project):
    if isinstance(project, dict) and isinstance(project.get('project'), dict):
        project = project['project']
    if not isinstance(project, dict) or not isinstance(project.get('clips'), list) or not isinstance(project.get('tracks'), list):
        raise ValueError('not a CutBuddy project snapshot')
    fps = project.get('fps') or 30
    duration = int(project.get('duration') or 0)
    assets = {a.get('id'): a for a in project.get('assets', []) if isinstance(a, dict)}
    tracks = {t.get('id'): t for t in project['tracks'] if isinstance(t, dict)}
    picture, sound, by_track = [], [], {}
    for clip in project['clips']:
        if not isinstance(clip, dict) or clip.get('enabled', True) is False:
            continue
        track = tracks.get(clip.get('trackId'))
        if not track:
            continue
        start = int(clip.get('start', 0)); end = start + int(clip.get('duration', 0))
        by_track.setdefault(track['id'], []).append((start, end, clip.get('id')))
        asset = assets.get(clip.get('assetId'), {})
        kind = track.get('kind')
        if kind == 'visual' and track.get('visualEnabled', True) is not False:
            if clip.get('sequenceId'):
                if _sequence_has(project, clip['sequenceId'], {'visual'}):
                    picture.append((start, end))
            elif asset.get('kind') in PICTURE_KINDS:
                picture.append((start, end))
        if kind == 'audio' and not track.get('muted', False) and float(clip.get('volume', 1)) > 0:
            sound.append((start, end))
    findings = []
    covered = _merge(picture)
    picture_end = covered[-1][1] if covered else 0
    sound_end = max((b for _, b in sound), default=0)
    span_end = max(duration, sound_end)
    for a, b in _gaps(covered, 0, span_end):
        findings.append({'kind': 'no_picture', 'start_frame': a, 'end_frame': b,
                         'message': f'{a / fps:.2f}–{b / fps:.2f} 秒没有任何画面（导出为黑场）；若不是有意黑场，补画面或收短时间线'})
    if sound_end > picture_end:
        findings.append({'kind': 'sound_after_picture', 'start_frame': picture_end, 'end_frame': sound_end,
                         'message': f'声音持续到 {sound_end / fps:.2f} 秒，最后的画面在 {picture_end / fps:.2f} 秒结束'})
    for track_id, spans in by_track.items():
        spans.sort()
        for (a1, b1, c1), (a2, b2, c2) in zip(spans, spans[1:]):
            if a2 < b1:
                name = tracks[track_id].get('name') or track_id
                findings.append({'kind': 'same_track_overlap', 'track_id': track_id, 'clip_ids': [c1, c2],
                                 'start_frame': a2, 'end_frame': min(b1, b2),
                                 'message': f'轨道“{name}”上两个片段在 {a2 / fps:.2f}–{min(b1, b2) / fps:.2f} 秒重叠；确认是有意叠放'})
    return {'schema': 'render-check/1', 'projectId': project.get('id'), 'revision': project.get('revision'),
            'fps': fps, 'durationFrames': duration, 'readOnly': True, 'candidatesOnly': True,
            'clean': not findings, 'findings': findings}


def main(argv=None):
    parser = argparse.ArgumentParser(description='CutBuddy 渲染前检查（只读）')
    parser.add_argument('project', help='CutBuddy 工程快照 JSON；用 - 从标准输入读取')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args(argv)
    raw = sys.stdin.read() if args.project == '-' else Path(args.project).read_text(encoding='utf-8-sig')
    try:
        result = check(json.loads(raw))
    except ValueError as error:
        print('渲染前检查失败：' + str(error), file=sys.stderr)
        return 2
    sys.stdout.reconfigure(encoding='utf-8')
    if args.json:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        head = f"渲染前检查：工程 {result['projectId']}，版本 {result['revision']}"
        if result['clean']:
            print(head + '\n未发现空白画面、画面后多余声音或同轨重叠。素材缺失与越界由 CutBuddy 渲染时检查。')
        else:
            print(head + f"\n发现 {len(result['findings'])} 处需要确认（可能是有意安排）：")
            for finding in result['findings']:
                print('- ' + finding['message'])
    return 0 if result['clean'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
