"""Measure how smoothly cuts join and whether the sound bed holds the pauses.

Picture: for every hard cut, compare the last frame before and the first frame after it -
brightness change (L*, 0-100), colour change (a*b* distance) and how far the bright area moves
(fraction of the frame diagonal). Short shots are listed too (segments under 0.4 s are treated as part of a flash/whip transition). Sound (optional mix): level of the
quiet tenth of the mix and of its 60-400 Hz band relative to speech (the 70th percentile), plus
holes where the whole mix falls 25 dB below speech for 150 ms or more.

These are measurements, not taste: a hard luma jump can be an intended shock and a silence can be
an intended stop. Declare those in the director script and give each candidate a conclusion.

    python continuity.py --video film.mp4 [--mix film.mp4|mix.wav] [--json out.json] [--fail-on any]
                         [--pairs-sheet cuts.jpg]

--pairs-sheet (needs Pillow) writes cut-pair contact sheets: for every cut the last frame before and
the first frame after, side by side, with the bright-area centre marked (red = before, green = after)
and the measured jumps printed. It is for checking focus hand-off by eye; the number is only a hint.

Reference points (start values, adjust per style and record why): luma jumps (>25) on at most ~15%
of cuts and a median below ~12 (documentary/tech reviews measured ~9-10, 11-13%); quiet tenth of
the mix no lower than ~-18 dB and the 60-400 Hz bed no lower than ~-22 dB under speech.
"""
import argparse
import json
import math
import statistics
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock, decode_audio, np, require_tool, window_db  # noqa: E402

W, H = 64, 36


def frames_rgb(path, fps):
    proc = subprocess.Popen([require_tool('ffmpeg'), '-v', 'error', '-i', str(path), '-an', '-vf',
                             f'fps={fps},scale={W}:{H}:flags=area,format=rgb24', '-f', 'rawvideo', '-'],
                            stdout=subprocess.PIPE)
    size = W * H * 3
    try:
        while True:
            buf = proc.stdout.read(size)
            if len(buf) < size:
                break
            yield buf
    finally:
        proc.stdout.close(); proc.wait()


def _lin(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def lab_of(r, g, b):
    r, g, b = _lin(r), _lin(g), _lin(b)
    x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047
    y = 0.2126 * r + 0.7152 * g + 0.0722 * b
    z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883
    f = lambda t: t ** (1 / 3) if t > 0.008856 else 7.787 * t + 16 / 116
    fx, fy, fz = f(x), f(y), f(z)
    return 116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)


def describe(buf):
    n = W * H
    rs, gs, bs = buf[0::3], buf[1::3], buf[2::3]
    lum = [0.299 * rs[i] + 0.587 * gs[i] + 0.114 * bs[i] for i in range(n)]
    lab = lab_of(sum(rs) / n, sum(gs) / n, sum(bs) / n)
    thr = sorted(lum)[int(0.92 * (n - 1))]
    pts = [(i % W, i // W) for i in range(n) if lum[i] >= thr]
    cx = sum(p[0] for p in pts) / len(pts) / W
    cy = sum(p[1] for p in pts) / len(pts) / H
    return lum, lab, (cx, cy)


def picture(path, fps, cut_diff, short_s, luma_jump, min_s=0.4):
    descs, diffs = [], []
    for buf in frames_rgb(path, fps):
        d = describe(buf)
        if descs:
            a = descs[-1][0]
            diffs.append(sum(abs(x - y) for x, y in zip(a, d[0])) / len(a))
        descs.append(d)
    if len(descs) < 2:
        raise SystemExit('no frames decoded')
    cuts = []
    for i, d in enumerate(diffs):
        around = diffs[max(0, i - 6):i] + diffs[i + 1:i + 7]
        base = statistics.median(around) if around else 0
        if d >= cut_diff and d >= 3 * base + 4 and (not cuts or i - cuts[-1] >= 3):
            cuts.append(i)
    rows, cands = [], []
    for i in cuts:
        (_, la, fa), (_, lb, fb) = descs[i], descs[i + 1]
        t = round((i + 1) / fps, 2)
        dl = abs(la[0] - lb[0]); dc = math.hypot(la[1] - lb[1], la[2] - lb[2])
        shift = math.hypot(fa[0] - fb[0], fa[1] - fb[1]) / math.sqrt(2)
        rows.append({'t': t, 'at': clock(t), 'dL': round(dl, 1), 'dC': round(dc, 1), 'bright_shift': round(shift, 3)})
        if dl > luma_jump:
            cands.append({'kind': 'luma_jump', 'start': t, 'at': clock(t), 'dL': round(dl, 1),
                          'hint': 'bright/dark jump across the cut: bridge (flash, shared tone, graphic on picture) or declare it'})
    dur = len(descs) / fps
    bounds = [0.0] + [(i + 1) / fps for i in cuts] + [dur]
    shots = [b - a for a, b in zip(bounds, bounds[1:])]
    for k, s in enumerate(shots):
        if min_s <= s < short_s and 0 < k < len(shots) - 1:
            cands.append({'kind': 'short_shot', 'start': round(bounds[k], 2), 'at': clock(bounds[k]),
                          'duration_s': round(s, 2), 'hint': 'shot shorter than the eye can read; merge, hold or declare'})
    dls = [r['dL'] for r in rows]
    summary = {'duration_s': round(dur, 1), 'cuts': len(cuts),
               'shot_mean_s': round(statistics.mean(shots), 2), 'shot_median_s': round(statistics.median(shots), 2),
               'short_shots': sum(1 for c in cands if c['kind'] == 'short_shot'),
               'luma_jump_median': round(statistics.median(dls), 1) if dls else 0,
               'luma_jump_share': round(sum(d > luma_jump for d in dls) / len(dls), 2) if dls else 0,
               'colour_jump_median': round(statistics.median([r['dC'] for r in rows]), 1) if rows else 0}
    focus = {round((i + 1) / fps, 2): (descs[i][2], descs[i + 1][2]) for i in cuts}
    return summary, rows, cands, focus


def bed(path):
    full, rate = decode_audio(path, 16000)
    low = band(path)
    ef, el = window_db(full, rate, 50), window_db(low, rate, 50)
    srt = sorted(ef); p = lambda xs, q: sorted(xs)[int(q * (len(xs) - 1))]
    speech = p(ef, 0.70)
    holes, start = [], None
    for i, v in enumerate(ef + [0.0]):
        if v < speech - 25:
            start = i if start is None else start
        elif start is not None:
            if (i - start) >= 3:
                holes.append({'kind': 'sound_hole', 'start': round(start * 0.05, 2), 'at': clock(start * 0.05),
                              'duration_s': round((i - start) * 0.05, 2),
                              'hint': 'whole mix drops >25 dB under speech: intended stop, or a gap in the bed?'})
            start = None
    return {'speech_ref_db': round(speech, 1), 'quiet_tenth_rel_db': round(p(ef, 0.10) - speech, 1),
            'low_bed_rel_db': round(p(el, 0.10) - speech, 1), 'holes': len(holes)}, holes


def band(path):
    raw = subprocess.run([require_tool('ffmpeg'), '-v', 'error', '-i', str(path), '-vn', '-ac', '1', '-ar', '16000',
                          '-af', 'highpass=f=60,lowpass=f=400', '-f', 'f32le', '-'], capture_output=True, check=True).stdout
    if np is not None:
        return np.frombuffer(raw, dtype='<f4').astype('float64')
    from array import array
    a = array('f'); a.frombytes(raw); return a


def _grab(path, t, width):
    out = subprocess.run([require_tool('ffmpeg'), '-v', 'error', '-ss', f'{max(t, 0):.3f}', '-i', str(path),
                          '-frames:v', '1', '-vf', f'scale={width}:-2', '-f', 'image2pipe', '-vcodec', 'png', '-'],
                         capture_output=True)
    return out.stdout


def pairs_sheet(path, fps, rows, descs_at, out, per_page=12, width=400):
    """Cut-pair contact sheets for checking focus hand-off by eye."""
    try:
        from io import BytesIO
        from PIL import Image, ImageDraw
    except ImportError:
        print('[continuity] --pairs-sheet needs Pillow; skipped', file=sys.stderr)
        return []
    pages, cells = [], []
    for r in rows:
        t = r['t']
        a = _grab(path, t - 1.5 / fps, width); b = _grab(path, t + 0.5 / fps, width)
        if not a or not b:
            continue
        ia, ib = Image.open(BytesIO(a)).convert('RGB'), Image.open(BytesIO(b)).convert('RGB')
        fa, fb = descs_at(t)
        h = ia.height
        cell = Image.new('RGB', (width * 2 + 12, h + 26), (24, 24, 24))
        cell.paste(ia, (0, 26)); cell.paste(ib, (width + 12, 26))
        d = ImageDraw.Draw(cell)
        for (cx, cy), x0, col in ((fa, 0, (255, 60, 60)), (fb, width + 12, (60, 220, 90))):
            x, y = x0 + cx * width, 26 + cy * h
            d.ellipse((x - 9, y - 9, x + 9, y + 9), outline=col, width=3)
        # mark where the previous focus was, on the next frame, to see the hand-off distance
        x, y = width + 12 + fa[0] * width, 26 + fa[1] * h
        d.ellipse((x - 5, y - 5, x + 5, y + 5), outline=(255, 60, 60), width=2)
        d.text((6, 6), f"{r['at']}  dL {r['dL']}  dC {r['dC']}  focus shift {r['bright_shift']:.0%}", fill=(230, 230, 230))
        cells.append(cell)
    for k in range(0, len(cells), per_page):
        chunk = cells[k:k + per_page]
        cw, ch = chunk[0].width, max(c.height for c in chunk)
        cols = 2
        nrow = (len(chunk) + cols - 1) // cols
        page = Image.new('RGB', (cols * cw + (cols + 1) * 10, nrow * ch + (nrow + 1) * 10), (10, 10, 10))
        for j, c in enumerate(chunk):
            page.paste(c, (10 + (j % cols) * (cw + 10), 10 + (j // cols) * (ch + 10)))
        name = out if len(cells) <= per_page else out.with_name(f'{out.stem}_{k // per_page + 1:02d}{out.suffix}')
        page.save(name, quality=88); pages.append(str(name))
    return pages


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--video', type=Path, required=True)
    p.add_argument('--mix', type=Path, help='mixed audio (or the film itself) for the sound-bed check')
    p.add_argument('--fps', type=float, default=15)
    p.add_argument('--cut-diff', type=float, default=20, help='mean luma change (0-255, 64x36) that counts as a cut')
    p.add_argument('--short', type=float, default=1.5, help='report shots shorter than this (s)')
    p.add_argument('--luma-jump', type=float, default=25, help='L* change across a cut reported as a jump')
    p.add_argument('--min-quiet', type=float, default=-18, help='quiet tenth of the mix vs speech, dB')
    p.add_argument('--min-low-bed', type=float, default=-22, help='60-400 Hz bed vs speech, dB')
    p.add_argument('--max-jump-share', type=float, default=0.15)
    p.add_argument('--json', type=Path)
    p.add_argument('--pairs-sheet', type=Path, help='write cut-pair contact sheets (jpg) for checking focus hand-off by eye')
    p.add_argument('--fail-on', choices=['none', 'any'], default='none')
    a = p.parse_args(argv)
    summary, rows, cands, focus = picture(a.video, a.fps, a.cut_diff, a.short, a.luma_jump)
    sheets = pairs_sheet(a.video, a.fps, rows, lambda t: focus[t], a.pairs_sheet) if a.pairs_sheet else []
    findings = []
    if summary['luma_jump_share'] > a.max_jump_share:
        findings.append(f"{summary['luma_jump_share']:.0%} of cuts jump more than {a.luma_jump:g} in brightness")
    if summary['short_shots']:
        findings.append(f"{summary['short_shots']} shots shorter than {a.short:g}s")
    sound = None
    if a.mix:
        sound, holes = bed(a.mix)
        cands += holes
        if sound['quiet_tenth_rel_db'] < a.min_quiet:
            findings.append(f"pauses fall to {sound['quiet_tenth_rel_db']} dB under speech: the bed is thin")
        if sound['low_bed_rel_db'] < a.min_low_bed:
            findings.append(f"60-400 Hz bed at {sound['low_bed_rel_db']} dB under speech")
    report = {'tool': 'qa/continuity', 'input': str(a.video), 'mix': str(a.mix) if a.mix else None,
              'thresholds': {'sample_fps': a.fps, 'cut_diff': a.cut_diff, 'short_s': a.short, 'luma_jump': a.luma_jump,
                             'max_jump_share': a.max_jump_share, 'min_quiet_db': a.min_quiet, 'min_low_bed_db': a.min_low_bed},
              'summary': summary, 'sound': sound, 'findings': findings,
              'candidates': sorted(cands, key=lambda c: c['start']), 'cuts': rows, 'pairs_sheets': sheets,
              'scope': 'measurement only; whether a jump or a silence works is a viewing/listening decision'}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    if a.json:
        a.json.write_text(text, encoding='utf-8')
    else:
        print(text)
    s = summary
    line = (f"[continuity] {s['cuts']} cuts, shots {s['shot_mean_s']}s mean, luma jump median {s['luma_jump_median']} "
            f"({s['luma_jump_share']:.0%} >{a.luma_jump:g}), {s['short_shots']} short")
    if sound:
        line += f"; bed quiet {sound['quiet_tenth_rel_db']} dB, low {sound['low_bed_rel_db']} dB, {sound['holes']} holes"
    print(line + ('; ' + '; '.join(findings) if findings else ''), file=sys.stderr)
    return 1 if (a.fail_on == 'any' and (findings or cands)) else 0


if __name__ == '__main__':
    raise SystemExit(main())
