"""Check frame rate and frame cadence: declared fps, variable frame rate and repeated frames.

A 24 fps animation delivered at 30 fps repeats a frame in a fixed pattern, which makes slow
pushes stutter. This tool reports the declared rate and how often consecutive frames are
identical while the picture is otherwise moving.

    python video_cadence.py film.mp4 [--expect-fps 30] [--json out.json]
"""
import argparse
import json
import sys
from fractions import Fraction
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import decode_gray_frames, mean_abs_diff, probe  # noqa: E402


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('video', type=Path)
    p.add_argument('--expect-fps', type=float)
    p.add_argument('--json', type=Path)
    a = p.parse_args(argv)
    info = probe(a.video)
    stream = next(s for s in info['streams'] if s.get('codec_type') == 'video')
    r = float(Fraction(stream.get('r_frame_rate', '0/1')))
    avg = float(Fraction(stream.get('avg_frame_rate', '0/1') or '0/1'))
    diffs, prev = [], None
    for frame in decode_gray_frames(a.video, r or 30, 64, 36):
        if prev is not None:
            diffs.append(mean_abs_diff(frame, prev))
        prev = frame
    # A repeat inside motion: identical frame whose neighbours both move.
    repeats = sum(1 for i in range(1, len(diffs) - 1)
                  if diffs[i] < 0.05 and diffs[i - 1] > 0.3 and diffs[i + 1] > 0.3)
    moving = sum(1 for d in diffs if d > 0.3)
    ratio = repeats / moving if moving else 0
    issues = []
    if a.expect_fps and abs(r - a.expect_fps) > 0.01:
        issues.append(f'declared {r:.3f} fps differs from delivery {a.expect_fps} fps')
    if r and avg and abs(r - avg) / r > 0.01:
        issues.append(f'variable frame rate (r={r:.3f}, avg={avg:.3f})')
    if ratio > 0.1:
        issues.append(f'{ratio:.0%} repeated frames during motion: likely rate conversion (e.g. 24->30); '
                      'render the source at the delivery rate')
    report = {'tool': 'qa/video_cadence', 'input': str(a.video), 'r_frame_rate': r, 'avg_frame_rate': avg,
              'width': stream.get('width'), 'height': stream.get('height'),
              'repeated_frames_in_motion': repeats, 'moving_frames': moving,
              'repeat_ratio': round(ratio, 3), 'issues': issues,
              'scope': 'measurement only'}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    print('[video_cadence] ' + ('; '.join(issues) if issues else f'{r:.3f} fps, cadence ok'), file=sys.stderr)
    return 1 if issues else 0


if __name__ == '__main__':
    raise SystemExit(main())
