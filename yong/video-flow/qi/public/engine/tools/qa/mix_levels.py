"""Measure the balance between narration, music and sound effects, plus final loudness.

Give the stems you have (each a full-length file on the same timeline):

    python mix_levels.py --narration nar.wav --music music.wav --sfx sfx.wav --mix final.mp4

Reports: music under speech vs narration, music in pauses, how much the music level moves over
the film, every SFX event's level relative to nearby narration, the longest stretch without point
SFX, stacked sounds, SFX louder than speech, and the mix's integrated loudness / true peak
(ffmpeg ebur128). Levels are measurements, not taste: every number is an alarm line, not a pass mark.

SFX measure v2 (2026-10-24):
- fragments closer than --merge-gap-ms are one event (attack/tail pieces are no longer counted);
- each event is compared with speech within --ref-window-s around it (falls back to the whole-film
  median when no speech is near, marked ref="film");
- point sounds and beds are measured apart: give --sfx-plan (JSON list of {"t": seconds,
  "kind": "point"|"bed", optional "end"/"name"}) to measure each planned sound; without a plan,
  events longer than --bed-min-s count as beds (report says "split": "by_duration");
- gaps are measured between point sounds only, so a running bed no longer hides points;
- stacked: two or more point sounds starting within --stack-window-s; over_speech: a point sound's
  peak above nearby narration while someone is speaking.
"""
import argparse
import json
import math
import re
import statistics
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock, decode_audio, require_tool, window_db  # noqa: E402

WIN_MS = 100
MEASURE_VERSION = 2


def blocks(db, size):
    out = []
    for i in range(0, len(db), size):
        part = db[i:i + size]
        if part:
            out.append(10 * math.log10(sum(10 ** (v / 10) for v in part) / len(part)))
    return out


def loudness(path):
    err = subprocess.run([require_tool('ffmpeg'), '-hide_banner', '-nostats', '-i', str(path), '-vn',
                          '-af', 'ebur128=peak=true', '-f', 'null', '-'], capture_output=True, text=True, encoding='utf-8', errors='replace').stderr
    tail = err[err.rfind('Summary:'):]
    i = re.search(r'I:\s+(-?[\d.]+) LUFS', tail)
    tp = re.search(r'Peak:\s+(-?[\d.]+) dBFS', tail)
    lra = re.search(r'LRA:\s+(-?[\d.]+) LU', tail)
    return {'integrated_lufs': float(i.group(1)) if i else None,
            'true_peak_dbtp': float(tp.group(1)) if tp else None,
            'lra_lu': float(lra.group(1)) if lra else None}



def power_mean_db(values):
    values = [v for v in values]
    if not values:
        return -120.0
    return 10 * math.log10(sum(10 ** (v / 10) for v in values) / len(values))


def load_plan(path):
    data = json.loads(Path(path).read_text(encoding='utf-8'))
    items = data.get('sounds', data) if isinstance(data, dict) else data
    plan = []
    for x in items:
        t = x.get('t', x.get('time'))
        kind = x.get('kind', 'point')
        if t is None or kind not in ('point', 'bed', 'hit'):
            raise SystemExit(f'--sfx-plan: each item needs "t" and kind point|bed: {x}')
        plan.append({'t': float(t), 'kind': 'bed' if kind == 'bed' else 'point',
                     'end': float(x['end']) if x.get('end') is not None else None, 'name': x.get('name', '')})
    return sorted(plan, key=lambda x: x['t'])


def sfx_report(a, samples, nar, nar_med, find):
    """SFX measure v2: merge fragments, local reference, point/bed apart, gaps between points."""
    sfx = window_db(samples, 48000, 10)            # 10 ms windows
    per_nar = WIN_MS // 10                         # 10 ms windows per narration window
    ref_n = int(a.ref_window_s * 1000 / WIN_MS)

    def local_ref(t0, t1):
        lo, hi = max(0, int(t0 * 1000 / WIN_MS) - ref_n), min(len(nar), int(t1 * 1000 / WIN_MS) + ref_n + 1)
        near = [nar[k] for k in range(lo, hi) if nar[k] > a.speech_db]
        return (statistics.median(near), 'local') if near else (nar_med, 'film')

    def speaking_peak(t0, t1):
        lo, hi = int(t0 * 1000 / WIN_MS), int(t1 * 1000 / WIN_MS) + 1
        vals = [nar[k] for k in range(max(0, lo), min(len(nar), hi)) if nar[k] > a.speech_db]
        return max(vals) if vals else None

    # raw runs above the floor, then merge fragments
    runs, i = [], 0
    while i < len(sfx):
        if sfx[i] > a.sfx_floor_db:
            j = i
            while j < len(sfx) and sfx[j] > a.sfx_floor_db:
                j += 1
            runs.append([i, j]); i = j
        else:
            i += 1
    gap_w = max(1, int(a.merge_gap_ms / 10))
    merged = []
    for r in runs:
        if merged and r[0] - merged[-1][1] < gap_w:
            merged[-1][1] = r[1]
        else:
            merged.append(list(r))

    events = []
    if a.sfx_plan:
        plan = load_plan(a.sfx_plan)
        for n, x in enumerate(plan):
            t0 = x['t']
            if x['kind'] == 'point':
                t1 = min(t0 + 1.0, plan[n + 1]['t'] if n + 1 < len(plan) and plan[n + 1]['kind'] == 'point' else t0 + 1.0)
            else:
                t1 = x['end'] if x['end'] else t0 + 3.0
            lo, hi = max(0, int((t0 - 0.05) * 100)), min(len(sfx), max(int(t1 * 100), int(t0 * 100) + 2))
            seg = sfx[lo:hi]
            events.append({'start': round(t0, 2), 'end': round(t1, 2), 'kind': x['kind'], 'name': x['name'],
                           'peak_db': round(max(seg), 1) if seg else -120.0,
                           'rms_db': round(power_mean_db([v for v in seg if v > a.sfx_floor_db]), 1)})
        split = 'plan'
    else:
        for lo, hi in merged:
            seg = sfx[lo:hi]; dur = (hi - lo) / 100
            if dur < a.bed_min_s:
                events.append({'start': round(lo / 100, 2), 'end': round(hi / 100, 2), 'kind': 'point', 'name': '',
                               'peak_db': round(max(seg), 1), 'rms_db': round(power_mean_db(seg), 1)})
                continue
            events.append({'start': round(lo / 100, 2), 'end': round(hi / 100, 2), 'kind': 'bed', 'name': '',
                           'peak_db': round(max(seg), 1), 'rms_db': round(power_mean_db(seg), 1)})
            # point sounds riding on the bed: a jump of --onset-db over the last second's median
            k = lo + 100
            while k < hi - 5:
                base = statistics.median(sfx[k - 100:k])
                if power_mean_db(sfx[k:k + 5]) - base >= a.onset_db:   # 50 ms, so gusts in a bed do not count
                    end = min(hi, k + 50)
                    events.append({'start': round(k / 100, 2), 'end': round(end / 100, 2), 'kind': 'point',
                                   'name': 'on_bed', 'peak_db': round(max(sfx[k:end]), 1),
                                   'rms_db': round(power_mean_db(sfx[k:end]), 1)})
                    k += 30
                else:
                    k += 1
        events.sort(key=lambda e: e['start'])
        split = 'by_duration'

    for e in events:
        ref, how = local_ref(e['start'], e['end'] if e['kind'] == 'bed' else e['start'] + 0.5)
        e['at'] = clock(e['start']); e['duration_ms'] = int(round((e['end'] - e['start']) * 1000))
        e['ref_db'] = round(ref, 1); e['ref'] = how
        e['rel_to_narration_db'] = round((e['peak_db'] if e['kind'] == 'point' else e['rms_db']) - ref, 1)
        e['measure'] = 'peak_10ms' if e['kind'] == 'point' else 'rms'

    points = [e for e in events if e['kind'] == 'point']
    beds = [e for e in events if e['kind'] == 'bed']
    quiet = [e for e in points if e['rel_to_narration_db'] < a.sfx_min_rel_db]
    loud_beds = [e for e in beds if e['rel_to_narration_db'] > a.bed_max_rel_db]
    times = [0.0] + [e['start'] for e in points] + [len(nar) * WIN_MS / 1000]
    gaps = sorted(((b - a_, a_) for a_, b in zip(times, times[1:])), reverse=True)
    long_gaps = [{'from': clock(s_), 'length_s': round(g, 1),
                  'beds_running': [clock(b['start']) for b in beds if b['start'] < s_ + g and b['end'] > s_]}
                 for g, s_ in gaps if g > a.sfx_max_gap_s]
    stacked = []   # only planned (designed) sounds can be judged as stacked; detected pieces of one sound are not
    for k in (range(len(points)) if split == 'plan' else ()):
        group = [p for p in points[k:] if p['start'] - points[k]['start'] <= a.stack_window_s]
        if len(group) >= 2 and not (stacked and stacked[-1]['start'] >= points[k]['start'] - a.stack_window_s):
            stacked.append({'start': points[k]['start'], 'at': points[k]['at'], 'count': len(group)})
    over = []
    for p in points:
        sp = speaking_peak(p['start'], p['start'] + 0.5)
        if sp is not None and p['peak_db'] > sp:
            over.append({'start': p['start'], 'at': p['at'], 'above_db': round(p['peak_db'] - sp, 1)})

    out = {'measure_version': MEASURE_VERSION, 'split': split,
           'params': {'floor_db': a.sfx_floor_db, 'merge_gap_ms': a.merge_gap_ms, 'ref_window_s': a.ref_window_s,
                      'bed_min_s': a.bed_min_s, 'onset_db': a.onset_db, 'min_rel_db_point': a.sfx_min_rel_db, 'bed_max_rel_db': a.bed_max_rel_db,
                      'max_gap_s': a.sfx_max_gap_s, 'stack_window_s': a.stack_window_s},
           'raw_runs': len(runs), 'fragments_merged': len(runs) - len(merged) if split == 'by_duration' else None,
           'events': len(events), 'point_events': len(points), 'bed_events': len(beds),
           'quiet_events': len(quiet), 'loud_beds': len(loud_beds),
           'median_rel_to_narration_db': round(statistics.median(e['rel_to_narration_db'] for e in points), 1) if points else None,
           'long_gaps_without_sfx': long_gaps, 'stacked': stacked if split == 'plan' else 'needs --sfx-plan', 'over_speech': over, 'event_list': events}
    if quiet:
        find(f'{len(quiet)}/{len(points)} point SFX are more than {-a.sfx_min_rel_db:.0f} dB below nearby narration (peak): check by ear')
    if loud_beds:
        find(f'{len(loud_beds)} SFX beds within {-a.bed_max_rel_db:.0f} dB of nearby narration (RMS): may mask speech')
    if long_gaps:
        find(f'{len(long_gaps)} stretches longer than {a.sfx_max_gap_s:.0f}s without point SFX: check visible actions there')
    if stacked and split == 'plan':
        find(f'{len(stacked)} places with 2+ point SFX within {a.stack_window_s}s: stacked sounds')
    if over:
        find(f'{len(over)} point SFX peak above the narration while it speaks')
    return out

def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--narration', type=Path, required=True)
    p.add_argument('--music', type=Path)
    p.add_argument('--sfx', type=Path)
    p.add_argument('--mix', type=Path)
    p.add_argument('--speech-db', type=float, default=-40, help='narration window louder than this = speech')
    p.add_argument('--sfx-floor-db', type=float, default=-60, help='sfx window louder than this = event')
    p.add_argument('--sfx-min-rel-db', type=float, default=-18,
                   help='flag SFX events quieter than narration speech by more than this')
    p.add_argument('--sfx-max-gap-s', type=float, default=20, help='flag stretches longer than this without point SFX')
    p.add_argument('--merge-gap-ms', type=float, default=150, help='SFX fragments closer than this are one event')
    p.add_argument('--ref-window-s', type=float, default=3, help='compare each SFX with speech within this many seconds')
    p.add_argument('--bed-min-s', type=float, default=4, help='without a plan, events longer than this count as beds')
    p.add_argument('--bed-max-rel-db', type=float, default=-12, help='flag beds whose RMS is closer to speech than this')
    p.add_argument('--stack-window-s', type=float, default=0.5)
    p.add_argument('--onset-db', type=float, default=12, help='without a plan, a 50 ms jump this far above the last second marks a point SFX on a bed')
    p.add_argument('--sfx-plan', type=Path, help='JSON list of planned sounds: {"t", "kind": point|bed, optional "end", "name"}')
    p.add_argument('--target-lufs', type=float, default=None, help='target integrated loudness from this episode\'s decision file (channel.lufs); without it the loudness is reported but not judged')
    p.add_argument('--max-true-peak', type=float, default=-1.5)
    p.add_argument('--min-music-range-db', type=float, default=8.0,
                   help='flag flat music mix when music p10-p90 range is below this (dB, default 8.0)')
    p.add_argument('--min-lra-lu', type=float, default=2.5,
                   help='flag overly compressed/flat mix when loudness range LRA is below this (LU, default 2.5)')
    p.add_argument('--json', type=Path)
    a = p.parse_args(argv)
    nar = window_db(decode_audio(a.narration)[0], 48000, WIN_MS)
    speech = [i for i, v in enumerate(nar) if v > a.speech_db]
    pause = [i for i, v in enumerate(nar) if v < -70]
    if not speech:
        raise SystemExit('no speech found in narration stem')
    nar_med = statistics.median(nar[i] for i in speech)
    report = {'tool': 'qa/mix_levels', 'measure_version': MEASURE_VERSION, 'narration_speech_median_db': round(nar_med, 1), 'findings': []}
    find = report['findings'].append
    music_range_db = None
    lra_lu = None
    flat_music_windows = []
    flat_reasons = []
    if a.music:
        mus = window_db(decode_audio(a.music)[0], 48000, WIN_MS)
        under = statistics.median(mus[i] - nar[i] for i in speech if i < len(mus))
        in_pause = statistics.median(mus[i] for i in pause if i < len(mus)) if pause else None
        five_s = blocks(mus, 50)
        audible = sorted(v for v in five_s if v > -70)
        span = (audible[int(.9 * (len(audible) - 1))] - audible[int(.1 * (len(audible) - 1))]) if audible else 0.0
        music_range_db = round(span, 1)
        drops = [round(i * 5, 1) for i, v in enumerate(five_s) if v < -50 and i * 50 < len(nar)]
        # 扫描连续 >= 30s（6 个 5s 块）波动 < 3.5 dB 的平坦配乐区间，供声音岗定点拉动态
        win_blk = 6
        if len(five_s) >= win_blk:
            cur_s = None
            for bi in range(len(five_s) - win_blk + 1):
                seg = [v for v in five_s[bi:bi + win_blk] if v > -70]
                is_flat = (len(seg) == win_blk) and ((max(seg) - min(seg)) < 3.5)
                if is_flat and cur_s is None:
                    cur_s = bi
                elif not is_flat and cur_s is not None:
                    flat_music_windows.append({'from': clock(cur_s * 5), 'to': clock((bi + win_blk - 1) * 5),
                                               'length_s': (bi + win_blk - 1 - cur_s) * 5})
                    cur_s = None
            if cur_s is not None:
                flat_music_windows.append({'from': clock(cur_s * 5), 'to': clock(len(five_s) * 5),
                                           'length_s': (len(five_s) - cur_s) * 5})
        report['music'] = {'under_speech_rel_db': round(under, 1),
                           'in_pauses_db': round(in_pause, 1) if in_pause is not None else None,
                           'pause_minus_speech_db': round(in_pause - statistics.median(mus[i] for i in speech if i < len(mus)), 1) if in_pause is not None else None,
                           'level_span_p10_p90_db': music_range_db,
                           'music_range_db': music_range_db,
                           'flat_windows_30s_lt_3p5db': flat_music_windows,
                           'near_silent_5s_blocks_at_s': drops}
        report['music_range_db'] = music_range_db
        if under > -10:
            find(f'music only {-under:.0f} dB under narration: speech may be masked (compare with the style version and listen)')
        if under < -26:
            find(f'music {-under:.0f} dB under narration: likely inaudible on phones')
        if span < a.min_music_range_db:
            msg = f'music level moves only {music_range_db:.1f} dB across the film (music_range_db < {a.min_music_range_db:.1f} dB): emotional sections not differentiated'
            flat_reasons.append(msg)
            find(msg)
        if drops:
            find('music almost silent at ' + ', '.join(clock(t) for t in drops) + ': intended breaks?')
    if a.sfx:
        report['sfx'] = sfx_report(a, decode_audio(a.sfx)[0], nar, nar_med, find)
    if a.mix:
        loud = loudness(a.mix)
        report['mix'] = loud
        lra_lu = loud.get('lra_lu')
        report['lra_lu'] = lra_lu
        if a.target_lufs is None:
            find(f"mix {loud['integrated_lufs']} LUFS: no --target-lufs given, loudness not judged (pass channel.lufs from the episode decision file)")
        elif loud['integrated_lufs'] is not None and abs(loud['integrated_lufs'] - a.target_lufs) > 1:
            find(f"mix {loud['integrated_lufs']} LUFS, target {a.target_lufs}")
        if loud['true_peak_dbtp'] is not None and loud['true_peak_dbtp'] > a.max_true_peak:
            find(f"true peak {loud['true_peak_dbtp']} dBTP above {a.max_true_peak}")
        if lra_lu is not None and lra_lu < a.min_lra_lu:
            msg = f"flat loudness range: lra_lu={lra_lu:.1f} LU < {a.min_lra_lu:.1f} LU (over-compressed / flat dynamics)"
            flat_reasons.append(msg)
            find(msg)
    report['flat_mix_alert'] = {
        'triggered': bool(flat_reasons),
        'reasons': flat_reasons,
        'music_range_db': music_range_db,
        'lra_lu': lra_lu,
        'thresholds': {'min_music_range_db': a.min_music_range_db, 'min_lra_lu': a.min_lra_lu},
        'flat_music_windows': flat_music_windows,
    }
    report['scope'] = 'measurement only; whether a sound fits is a listening/taste decision'
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    print('[mix_levels] ' + ('; '.join(report['findings']) or 'no level findings'), file=sys.stderr)
    return 1 if report['findings'] else 0


if __name__ == '__main__':
    raise SystemExit(main())
