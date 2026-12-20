"""Scan a narration track for seam defects: orphan fragments, hard cuts into silence, micro dropouts.

Every hit is a *candidate* with time, length and level. It locates where to look; it does not
prove a defect or replace listening (see shu/public/methods/breath-gap-review.md).

    python audio_seams.py narration.wav [--json out.json] [--fail-on audible]
"""
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock, decode_audio, np, window_db  # noqa: E402

WIN_MS = 10


def percentile(values, q):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, max(0, int(round(q / 100 * (len(ordered) - 1)))))]


def scan(db, silence_db, fragment_ms, audible_db, edge_db, micro_gap_ms):
    n = len(db)
    silent = [v < silence_db for v in db]
    runs, start = [], None
    for i, s in enumerate(silent):
        if not s and start is None:
            start = i
        if s and start is not None:
            runs.append((start, i)); start = None
    if start is not None:
        runs.append((start, n))
    t = lambda i: i * WIN_MS / 1000
    candidates = []
    for k, (a, b) in enumerate(runs):
        dur = (b - a) * WIN_MS
        peak = max(db[a:b])
        bounded = (a > 0) and (b < n)
        if dur <= fragment_ms and bounded:
            candidates.append({'kind': 'orphan_fragment', 'start': round(t(a), 2), 'end': round(t(b), 2),
                               'duration_ms': dur, 'peak_db': round(peak, 1),
                               'audible': peak > audible_db,
                               'hint': 'isolated sound between silences: leftover syllable/breath/click? check semantics first'})
            continue
        # Hard = still loud right before silence AND no decay over the last 30 ms (a fade decays).
        if b < n and db[b - 1] > edge_db and db[b - 1] >= db[max(a, b - 4)] - 6:
            candidates.append({'kind': 'hard_cut_out', 'start': round(t(b - 1), 2), 'end': round(t(b), 2),
                               'level_before_db': round(db[b - 1], 1), 'audible': True,
                               'hint': 'signal drops straight into silence: add a short fade or room tone, re-place the cut'})
        if a > 0 and db[a] > edge_db and db[a] >= db[min(b - 1, a + 3)] - 6:
            candidates.append({'kind': 'hard_cut_in', 'start': round(t(a), 2), 'end': round(t(a + 1), 2),
                               'level_after_db': round(db[a], 1), 'audible': False,
                               'hint': 'abrupt onset after silence; often fine for plosives, check if consonant attack was clipped'})
    gaps = [(runs[k - 1][1], runs[k][0]) for k in range(1, len(runs))]
    micro = [g for g in gaps if (g[1] - g[0]) * WIN_MS < micro_gap_ms]
    for a, b in micro:
        candidates.append({'kind': 'micro_dropout', 'start': round(t(a), 2), 'end': round(t(b), 2),
                           'duration_ms': (b - a) * WIN_MS, 'audible': False,
                           'hint': 'very short silence inside speech: gated dropout or intended joint?'})
    candidates.sort(key=lambda c: (c['start'], c['kind']))
    for c in candidates:
        c['at'] = clock(c['start'])
    summary = {
        'duration_s': round(n * WIN_MS / 1000, 2),
        'speech_blocks': len(runs),
        'orphan_fragments': sum(c['kind'] == 'orphan_fragment' for c in candidates),
        'audible_fragments': sum(c['kind'] == 'orphan_fragment' and c['audible'] for c in candidates),
        'hard_cuts_out': sum(c['kind'] == 'hard_cut_out' for c in candidates),
        'hard_cuts_in': sum(c['kind'] == 'hard_cut_in' for c in candidates),
        'micro_dropouts': len(micro),
        'silent_share': round(sum(silent) / max(1, n), 3),
    }
    return summary, candidates


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('audio', type=Path)
    p.add_argument('--silence-db', type=float, default=None,
                   help='below = silence. Default: -90 (digital silence); if the track has continuous noise, '
                        'auto = 5th percentile + 6 dB')
    p.add_argument('--fragment-ms', type=int, default=200)
    p.add_argument('--audible-db', type=float, default=-50)
    p.add_argument('--edge-db', type=float, default=-40)
    p.add_argument('--micro-gap-ms', type=int, default=100)
    p.add_argument('--json', type=Path)
    p.add_argument('--fail-on', choices=['none', 'audible', 'any'], default='none',
                   help='exit 1 when audible fragments/hard cuts (audible) or any candidate (any) remain')
    a = p.parse_args(argv)
    samples, rate = decode_audio(a.audio)
    db = window_db(samples, rate, WIN_MS)
    if not db:
        raise SystemExit('empty audio')
    mode = 'given'
    silence_db = a.silence_db
    if silence_db is None:
        digital = sum(v < -90 for v in db) / len(db)
        if digital >= 0.01:
            silence_db, mode = -90.0, 'digital_silence'
        else:
            silence_db, mode = percentile(db, 5) + 6, 'noise_floor_auto'
    summary, candidates = scan(db, silence_db, a.fragment_ms, a.audible_db, a.edge_db, a.micro_gap_ms)
    report = {'tool': 'qa/audio_seams', 'input': str(a.audio), 'sample_rate': rate,
              'thresholds': {'window_ms': WIN_MS, 'silence_db': round(silence_db, 1), 'silence_mode': mode,
                             'fragment_ms': a.fragment_ms, 'audible_db': a.audible_db,
                             'edge_db': a.edge_db, 'micro_gap_ms': a.micro_gap_ms},
              'summary': summary, 'candidates': candidates,
              'scope': 'measurement only: candidates must each get a semantic decision; not a listening result'}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    print(f"[audio_seams] {summary['audible_fragments']} audible fragments, {summary['hard_cuts_out']} hard cuts, "
          f"{summary['micro_dropouts']} micro dropouts ({mode} at {silence_db:.0f} dB)", file=sys.stderr)
    bad = {'none': 0,
           'audible': summary['audible_fragments'] + summary['hard_cuts_out'],
           'any': len(candidates)}[a.fail_on]
    return 1 if bad else 0


if __name__ == '__main__':
    raise SystemExit(main())
