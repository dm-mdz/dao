"""Check a review package before handoff to the review tool: only the current version, nothing extra.

Expected folder (see qi/public/reference/HANDOFF.md#送审包):
    picture.mp4  narration.wav  music.wav  sfx.wav

Checks: exactly these files (an archive/ subfolder is ignored); durations agree within one frame;
no stem is silent; optionally a review project export has no muted/zero-volume/disabled
audio clips and no audio from outside the package.

    python3 review_package.py review/ [--review-project project.json] [--fps 30]
    (Backward-compatible alias: --cutbuddy-project)
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import decode_audio, probe, window_db  # noqa: E402

FILES = ('picture.mp4', 'narration.wav', 'music.wav', 'sfx.wav')
STEMS = FILES[1:]


def duration(path):
    info = probe(path)
    values = [float(s['duration']) for s in info.get('streams', []) if s.get('duration')]
    if info.get('format', {}).get('duration'):
        values.append(float(info['format']['duration']))
    return max(values) if values else 0.0


def check_folder(folder, fps, silent_db):
    problems, facts = [], {}
    present = sorted(p.name for p in folder.iterdir() if p.is_file() and not p.name.startswith('.'))
    missing = [f for f in FILES if f not in present]
    extra = [f for f in present if f not in FILES]
    if missing:
        problems.append('missing: ' + ', '.join(missing))
    if extra:
        problems.append('extra files (move old versions to archive/): ' + ', '.join(extra))
    durations = {f: round(duration(folder / f), 3) for f in FILES if f not in missing}
    facts['durations_s'] = durations
    if durations:
        spread = max(durations.values()) - min(durations.values())
        if spread > 1.0 / fps + 1e-6:
            problems.append(f'durations differ by {spread:.3f}s (> 1 frame at {fps}fps): {durations}')
    levels = {}
    for stem in STEMS:
        if stem in missing:
            continue
        db = window_db(decode_audio(folder / stem)[0], 48000, 100)
        loud = sorted(db, reverse=True)[:max(1, len(db) // 10)]  # loudest 10% of the stem
        levels[stem] = round(sum(loud) / len(loud), 1)
        if levels[stem] < silent_db:
            problems.append(f'{stem} is silent (loudest 10% average {levels[stem]} dBFS)')
    facts['stem_level_db'] = levels
    pic = folder / 'picture.mp4'
    if pic.exists() and not any(s.get('codec_type') == 'video' for s in probe(pic).get('streams', [])):
        problems.append('picture.mp4 has no video stream')
    return problems, facts


def check_cutbuddy(project, package_dir='review'):
    problems = []
    doc = project.get('project', project)
    tracks = {t['id']: t for t in doc.get('tracks', [])}
    assets = {a['id']: a for a in doc.get('assets', [])}
    for clip in doc.get('clips', []):
        track = tracks.get(clip.get('trackId'), {})
        asset = assets.get(clip.get('assetId'), {})
        if track.get('kind') != 'audio' and asset.get('kind') != 'audio':
            continue
        raw = str(asset.get('path', '')).replace('\\', '/')
        name = Path(raw).name
        label = f"{clip.get('id')} ({asset.get('name') or name})"
        if track.get('muted') or clip.get('enabled') is False or clip.get('volume') == 0:
            problems.append('silent or muted audio clip kept on timeline: ' + label)
        # Same file name in another folder (e.g. audio/r7/music.wav) is an older version, not the package.
        if raw and not (name in STEMS and Path(raw).parent.name == package_dir):
            problems.append('audio from outside the review package: ' + label)
    return problems


def build_parser():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('folder', type=Path)
    p.add_argument(
        '--review-project',
        '--cutbuddy-project',
        dest='cutbuddy_project',
        type=Path,
        help='Offline review project export JSON (alias: --cutbuddy-project)',
    )
    p.add_argument('--fps', type=float, default=30)
    p.add_argument('--silent-db', type=float, default=-60)
    p.add_argument('--json', type=Path)
    return p


def main(argv=None):
    a = build_parser().parse_args(argv)
    problems, facts = check_folder(a.folder, a.fps, a.silent_db)
    if a.cutbuddy_project:
        problems += check_cutbuddy(json.loads(a.cutbuddy_project.read_text(encoding='utf-8-sig')), a.folder.resolve().name)
    report = {'tool': 'qa/review_package', 'folder': str(a.folder), 'ok': not problems,
              'problems': problems, **facts}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    print('[review_package] ' + ('ok' if not problems else f'{len(problems)} problem(s)'), file=sys.stderr)
    return 0 if not problems else 1


if __name__ == '__main__':
    raise SystemExit(main())
