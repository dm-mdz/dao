"""Measure how much the picture actually moves: static stretches, cuts and sudden jumps.

Samples small grayscale frames every 1/fps s and compares neighbours (mean absolute luma
difference, 0-255). It reports where the picture is (nearly) frozen and where motion spikes;
it cannot judge whether a still is an intended pause or whether motion looks good.

    python video_motion.py film.mp4 [--json out.json] [--max-static 2] [--fail-on static]
"""
import argparse
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock, decode_gray_frames, mean_abs_diff  # noqa: E402


def analyse(diffs, step, static_diff, max_static, cut_diff):
    t = lambda i: (i + 1) * step  # diff i compares frame i and i+1
    runs, start = [], None
    for i, d in enumerate(diffs + [float('inf')]):
        if d < static_diff:
            start = i if start is None else start
        elif start is not None:
            length = (i - start) * step
            if length >= max_static:
                runs.append({'kind': 'static', 'start': round(start * step, 2), 'end': round(i * step, 2),
                             'duration_s': round(length, 2)})
            start = None
    cuts = [i for i, d in enumerate(diffs) if d >= cut_diff]
    jumps = []
    for i, d in enumerate(diffs):
        if d >= cut_diff:
            continue
        around = [x for x in diffs[max(0, i - 4):i] + diffs[i + 1:i + 5] if x < cut_diff]
        base = statistics.median(around) if around else 0
        if d >= 4 and d >= 3 * max(base, 0.5):
            jumps.append({'kind': 'motion_spike', 'start': round(t(i) - step, 2), 'end': round(t(i), 2),
                          'diff': round(d, 2), 'neighbour_median': round(base, 2),
                          'hint': 'sudden motion inside a shot: jerky push/zoom, nod or frame repeat?'})
    for c in runs + jumps:
        c['at'] = clock(c['start'])
    near_static = sum(d < static_diff for d in diffs) / max(1, len(diffs))
    summary = {'duration_s': round(len(diffs) * step, 1), 'cuts': len(cuts),
               'near_static_share': round(near_static, 3), 'static_runs': len(runs),
               'longest_static_s': max((r['duration_s'] for r in runs), default=0),
               'motion_spikes': len(jumps)}
    return summary, sorted(runs + jumps, key=lambda c: c['start']), [round(t(i), 2) for i in cuts]


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('video', type=Path)
    p.add_argument('--fps', type=float, default=4, help='sampling rate for comparison (default 4/s)')
    p.add_argument('--static-diff', type=float, default=0.6,
                   help='below this mean luma change per step the picture counts as static (96x54 gray)')
    p.add_argument('--max-static', type=float, default=2.0, help='report static stretches at least this long (s)')
    p.add_argument('--cut-diff', type=float, default=25)
    p.add_argument('--json', type=Path)
    p.add_argument('--fail-on', choices=['none', 'static', 'any'], default='none')
    a = p.parse_args(argv)
    diffs, prev = [], None
    for frame in decode_gray_frames(a.video, a.fps):
        if prev is not None:
            diffs.append(mean_abs_diff(frame, prev))
        prev = frame
    if not diffs:
        raise SystemExit('no frames decoded')
    summary, candidates, cuts = analyse(diffs, 1 / a.fps, a.static_diff, a.max_static, a.cut_diff)
    report = {'tool': 'qa/video_motion', 'input': str(a.video),
              'thresholds': {'sample_fps': a.fps, 'static_diff': a.static_diff, 'max_static_s': a.max_static,
                             'cut_diff': a.cut_diff, 'frame_size': '96x54 gray'},
              'summary': summary, 'candidates': candidates, 'cuts_at_s': cuts,
              'scope': 'measurement only: intended holds must be declared in the director script'}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    print(f"[video_motion] {summary['static_runs']} static runs >= {a.max_static}s "
          f"(longest {summary['longest_static_s']}s), near-static {summary['near_static_share']:.0%}, "
          f"{summary['motion_spikes']} spikes, {summary['cuts']} cuts", file=sys.stderr)
    bad = {'none': 0, 'static': summary['static_runs'], 'any': len(candidates)}[a.fail_on]
    return 1 if bad else 0


if __name__ == '__main__':
    raise SystemExit(main())
