"""Frame-by-frame sheets: look at every frame of self-made animation, and at the frames around every cut.

Three modes (all read the exported film; nothing is written next to it):

  grid  - every frame of a time range as one cell (no similar-frame skipping), R x C cells per page.
          For self-made animation (illustration moves, AE graphics, generated figures): look for
          clipping, popping limbs, a layer that jumps for one frame. Each cell carries frame number,
          time and the change from the previous frame; single-frame pops and jumps that are not an
          edit-list cut are framed red (hint only).
  crop  - given frame numbers at original size (whole frame, or a box x,y,w,h; optional zoom), plus
          a labelled strip when several frames share one box. For the suspicious spots found in grid.
  cuts  - from the edit list (edl_<ver>.json, segs with f0/f1), one row per cut: last N frames of the
          shot before + first N frames of the shot after, with time and shot names. For the editor's
          self-review and QA: soft-focus starts, dark/empty starts, cutting before a move settles.
          Hints per cut (dark / soft / still moving / biggest change not on the cut) are measurements,
          not verdicts - every hint needs a look and a conclusion.

    python frame_sheets.py grid  --video film.mp4 --out DIR (--range 12.0-15.3 | --frames 362-457
                                 | --edl edl.json --shot 7 | --edl edl.json --kind gfx)
                                 [--rows 4 --cols 6 --cell 480] [--full-flagged]
    python frame_sheets.py crop  --video film.mp4 --out DIR --frames 4257,4260-4262 [--box x,y,w,h] [--zoom 2]
    python frame_sheets.py cuts  --video film.mp4 --edl edl.json --out DIR [--before 3 --after 3]
                                 [--cell 320 --per-page 8] [--only 12,15-18] [--range 60-120]

Times accept seconds (75.4) or m:ss.s (1:15.4). Frame numbers are 0-based decoded frames, the same
numbering as f0/f1 in the edit list. Needs ffmpeg/ffprobe and Pillow; numpy for the per-frame numbers.
"""
import argparse
import json
import re
import statistics
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import np, probe, require_tool  # noqa: E402

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:  # pragma: no cover
    raise SystemExit('frame_sheets.py needs Pillow (pip install pillow)')

BG, FG, DIM, RED, YEL, GRN = (18, 18, 18), (235, 235, 235), (150, 150, 150), (235, 60, 50), (250, 205, 60), (90, 210, 110)


# ---------------------------------------------------------------- media
def video_info(path):
    info = probe(path)
    v = next(s for s in info['streams'] if s.get('codec_type') == 'video')
    num, den = (v.get('r_frame_rate') or v.get('avg_frame_rate') or '30/1').split('/')
    fps = float(num) / float(den or 1)
    dur = float(info.get('format', {}).get('duration') or v.get('duration') or 0)
    nb = int(v.get('nb_frames') or 0) or int(round(dur * fps))
    return {'fps': fps, 'w': int(v['width']), 'h': int(v['height']), 'frames': nb,
            'start': float(v.get('start_time') or 0), 'duration': dur}


_SYNC = None


def _passthrough():
    """Output only the selected frames, never duplicated: -fps_mode (ffmpeg 5+) or -vsync 0 (older)."""
    global _SYNC
    if _SYNC is None:
        out = subprocess.run([require_tool('ffmpeg'), '-version'], capture_output=True).stdout.decode('utf-8', 'replace')
        m = re.search(r'ffmpeg version n?(\d+)\.', out)
        _SYNC = ['-vsync', '0'] if (m and int(m.group(1)) < 5) else ['-fps_mode', 'passthrough']
    return _SYNC


def _ranges(frames):
    out = []
    for f in sorted(set(frames)):
        if out and f == out[-1][1] + 1:
            out[-1][1] = f
        else:
            out.append([f, f])
    return out


def _read(cmd, n, w, h):
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    size, imgs = w * h * 3, []
    try:
        while len(imgs) < n:
            buf = proc.stdout.read(size)
            if len(buf) < size:
                break
            imgs.append(Image.frombytes('RGB', (w, h), buf))
    finally:
        proc.stdout.close(); err = proc.stderr.read(); proc.stderr.close(); proc.wait()
    if len(imgs) < n and err:
        print('[frame_sheets] ffmpeg: ' + err.decode('utf-8', 'replace').strip()[-300:], file=sys.stderr)
    return imgs


def grab(path, info, frames, width=None):
    """{frame: PIL.Image} for the given frame numbers, scaled to `width` (None = original size).

    Few clusters: seek to each (start at (f - 0.5)/fps so the first frame out is exactly f).
    Many clusters (cuts mode): one decode pass, frames kept by decoded index."""
    W, H = info['w'], info['h']
    w = width or W
    h = int(round(w * H / W / 2)) * 2
    frames = [f for f in frames if 0 <= f < info['frames']]
    rs = _ranges(frames)
    got = {}
    ff = require_tool('ffmpeg')
    scale = [] if w == W else [f'scale={w}:{h}:flags=area']
    if len(rs) <= 6:
        for a, b in rs:
            ss = max(0.0, info['start'] + (a - 0.5) / info['fps'])
            vf = ','.join(scale + ['format=rgb24'])
            imgs = _read([ff, '-v', 'error', '-ss', f'{ss:.6f}', '-i', str(path), '-an', '-frames:v', str(b - a + 1),
                          '-vf', vf, *_passthrough(), '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], b - a + 1, w, h)
            got.update({a + i: im for i, im in enumerate(imgs)})
    else:
        # One decode pass, keeping only the wanted frames by their decoded index (no long select expression:
        # ffmpeg 9 refuses a 100+-term select with "Cannot allocate memory"); stops after the last wanted frame.
        want, last = set(frames), max(frames)
        vf = ','.join(scale + ['format=rgb24'])
        proc = subprocess.Popen([ff, '-v', 'error', '-i', str(path), '-an', '-vf', vf, *_passthrough(),
                                 '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        size, n = w * h * 3, 0
        try:
            while n <= last:
                buf = proc.stdout.read(size)
                if len(buf) < size:
                    break
                if n in want:
                    got[n] = Image.frombytes('RGB', (w, h), buf)
                n += 1
        finally:
            proc.stdout.close()
            if proc.poll() is None:
                proc.kill()
            proc.wait()
    missing = [f for f in frames if f not in got]
    if missing:
        print(f'[frame_sheets] {len(missing)} frames not decoded (first {missing[:5]})', file=sys.stderr)
    return got


# ---------------------------------------------------------------- numbers per frame
def _gray(im, w=160):
    g = im.convert('L').resize((w, max(2, int(round(w * im.height / im.width)))), Image.BILINEAR)
    return np.asarray(g, dtype='float64') if np is not None else None


def _lstar(rgb_mean):
    """CIE L* (0-100) of the mean colour, same scale as continuity.py's dL."""
    lin = [(c / 255) / 12.92 if c / 255 <= 0.04045 else ((c / 255 + 0.055) / 1.055) ** 2.4 for c in rgb_mean]
    y = 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]
    return 116 * (y ** (1 / 3) if y > 0.008856 else 7.787 * y + 16 / 116) - 16


SHARP_BAND = 0.2  # bottom share left out of sharpness/detail: burnt-in subtitles (up to 2 lines, from ~80% down) would mask a soft or empty picture
SUB_BAND = 0.13   # bottom share left out of the grid pop/jump test by default: the subtitle line itself; keeps the lower frame (a mouse at 70-80%) in


def _blockmax(d, by=6, bx=8):
    """Largest mean |diff| over an 8 x 6 grid of blocks: a small thing popping in (a mouse, a subtitle
    line, a limb) moves this while the whole-frame mean stays near zero."""
    h, w = d.shape
    bh, bw = h // by, w // bx
    return float(d[:bh * by, :bw * bx].reshape(by, bh, bx, bw).mean(axis=(1, 3)).max())


def measure(img_by_frame, keep=None, blk_band=SUB_BAND):
    """Per frame: mean luma (0-255), L* of the mean colour, sharpness (Laplacian variance at 320 px) and
    detail (grey std) above the subtitle band; change from the previous frame as whole-frame mean |diff|
    ('delta') and largest-block mean |diff| ('blk'), both on 96 px grey (0-255). keep: dict that receives
    the 96 px greys (for the single-frame pop test)."""
    out, prev = {}, None
    for f in sorted(img_by_frame):
        im = img_by_frame[f]
        if np is None:
            out[f] = {}
            continue
        g = _gray(im, 320)
        top = g[:int(g.shape[0] * (1 - SHARP_BAND))]
        lap = top[1:-1, 1:-1] * 4 - top[:-2, 1:-1] - top[2:, 1:-1] - top[1:-1, :-2] - top[1:-1, 2:]
        small = _gray(im, 96)
        d = blk = None
        if prev is not None and prev[0] == f - 1:
            diff = np.abs(small - prev[1])
            d = float(diff.mean())
            blk = _blockmax(diff[:max(6, int(diff.shape[0] * (1 - blk_band)))] if blk_band else diff)
        if keep is not None:
            keep[f] = small[:max(6, int(small.shape[0] * (1 - blk_band)))] if blk_band else small
        rgb = np.asarray(im.resize((64, 36), Image.BILINEAR), dtype='float64').reshape(-1, 3).mean(axis=0)
        out[f] = {'luma': round(float(g.mean()), 1), 'L': round(_lstar(rgb), 1), 'sharp': round(float(lap.var()), 1),
                  'detail': round(float(top.std()), 1), 'delta': None if d is None else round(d, 2),
                  'blk': None if blk is None else round(blk, 1)}
        prev = (f, small)
    return out


# ---------------------------------------------------------------- drawing
def _font(size, path=None):
    cands = [path] if path else []
    try:  # optional: the machine config's fonts_dir (qi/public/tools/paths.py), never required
        tools = str(Path(__file__).resolve().parents[3] / 'tools')  # qi/public/tools
        if tools not in sys.path:
            sys.path.append(tools)
        from paths import P as _P  # noqa
        cands.append(str(Path(_P('fonts_dir')) / 'msyh.ttc'))
    except BaseException:  # paths.py exits when this machine has no config: just fall back
        pass
    windir = os.environ.get('WINDIR')
    if windir:
        cands += [str(Path(windir) / 'Fonts' / 'msyh.ttc'), str(Path(windir) / 'Fonts' / 'simhei.ttf')]
    cands += ['/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc',
              '/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc',
              '/usr/share/fonts/truetype/wqy/wqy-microhei.ttc', '/System/Library/Fonts/PingFang.ttc']
    for c in cands:
        try:
            if c and Path(c).exists():
                return ImageFont.truetype(c, size)
        except Exception:
            continue
    return ImageFont.load_default()


def clock(sec, prec=2):
    m, s = divmod(max(0.0, sec), 60)
    return f'{int(m)}:{s:0{3 + prec}.{prec}f}'


def parse_time(s):
    s = s.strip()
    if ':' in s:
        m, x = s.split(':', 1)
        return int(m) * 60 + float(x)
    return float(s)


def parse_frames(spec):
    out = []
    for part in str(spec).replace('，', ',').split(','):
        part = part.strip()
        if not part:
            continue
        if '-' in part:
            a, b = part.split('-', 1)
            out += list(range(int(a), int(b) + 1))
        else:
            out.append(int(part))
    return out


def _span(spec):
    a, b = re.split(r'\s*(?:-|~|–|到)\s*(?=\d)', spec.strip(), maxsplit=1)
    return parse_time(a), parse_time(b)


# ---------------------------------------------------------------- edit list
def load_edl(path, fps):
    d = json.loads(Path(path).read_text(encoding='utf-8'))
    segs = d['segs'] if isinstance(d, dict) else d
    out = []
    for i, s in enumerate(segs):
        f0 = s.get('f0'); f1 = s.get('f1')
        if f0 is None:
            f0 = int(round(float(s['t0']) * fps)); f1 = int(round(float(s['t1']) * fps))
        out.append({**s, 'i': i + 1, 'f0': int(f0), 'f1': int(f1), 'name': shot_name(s)})
    return out


def shot_name(s):
    k = s.get('kind', '')
    p = (s.get('p') + ' ') if s.get('p') else ''
    if k == 'host':
        return f"{p}主持人 {s.get('ar', '')}_{s.get('framing', '')}".strip()
    if k == 'broll':
        md5 = (s.get('md5') or '')[:6]
        return f"{p}补充 {md5} {s.get('note') or s.get('title') or ''}".strip()
    if k == 'gfx':
        return f"{p}图形 G_{s.get('gfx', '')}"
    return f"{p}{k} {Path(str(s.get('file', ''))).stem}".strip()


def shot_at(segs, f):
    for s in segs:
        if s['f0'] <= f < s['f1']:
            return s
    return None


# ---------------------------------------------------------------- grid
def flag_frames(nums, greys, cut_frames, jump=8.0, pop=8.0):
    """Hints on the largest-block change ('blk', 0-255):
    单帧突变 - frame f differs from both neighbours (into f and out of f both >= pop) while f-1 and f+1
              agree (their own change < half of that): a layer, limb or subtitle wrong for one frame.
    跳      - change into f >= jump and well above the previous 6 frames (>= 3 x their median + 4), not an
              edit-list cut: something appears/moves all at once (also designed flashes and stamps: look, then
              write 'designed' as the conclusion)."""
    flags = {}
    fs = sorted(nums)
    for i, f in enumerate(fs):
        b = nums[f].get('blk')
        if b is None or f in cut_frames or flags.get(f - 1) == '单帧突变':  # the frame after a pop is the way back
            continue
        nb = nums.get(f + 1, {}).get('blk')
        if nb is not None and b >= pop and nb >= pop and (f + 1) not in cut_frames and f - 1 in greys and f + 1 in greys:
            if _blockmax(np.abs(greys[f + 1] - greys[f - 1])) < 0.5 * min(b, nb):
                flags[f] = '单帧突变'
                continue
        prev = [nums[g]['blk'] for g in fs[max(0, i - 6):i] if nums[g].get('blk') is not None]
        base = statistics.median(prev) if prev else 0
        if b >= jump and b >= 3 * base + 4:
            flags[f] = '跳'
    return flags


def grid(a):
    info = video_info(a.video)
    fps = info['fps']
    segs = load_edl(a.edl, fps) if a.edl else []
    jobs = []
    if a.frames:
        fr = parse_frames(a.frames); jobs.append((min(fr), max(fr), a.name or f'逐帧_f{min(fr)}-{max(fr)}'))
    elif a.range:
        t0, t1 = _span(a.range)
        f0, f1 = int(round(t0 * fps)), int(round(t1 * fps)) - 1
        jobs.append((f0, f1, a.name or f'逐帧_{clock(t0, 1).replace(":", "-")}_{clock(t1, 1).replace(":", "-")}'))
    elif segs and (a.shot or a.kind):
        pick = [s for s in segs if (a.shot and s['i'] in parse_frames(a.shot)) or (a.kind and s.get('kind') == a.kind)]
        for s in pick:
            tag = re.sub(r'[\\/:*?"<>|\s]+', '_', s['name'])[:40]
            jobs.append((max(0, s['f0'] - a.pad), min(info['frames'] - 1, s['f1'] - 1 + a.pad), f'逐帧_{s["i"]:03d}_{tag}'))
    else:
        raise SystemExit('grid: give --frames, --range, or --edl with --shot / --kind')
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    cut_frames = {s['f0'] for s in segs[1:]}
    font = _font(max(13, a.cell // 26), a.font); hfont = _font(max(16, a.cell // 20), a.font)
    report = []
    for f0, f1, name in jobs:
        frames = list(range(f0, f1 + 1))
        imgs = grab(a.video, info, frames, a.cell)
        greys = {}
        nums = measure(imgs, greys, a.sub_band)
        flags = flag_frames(nums, greys, cut_frames, a.jump, a.pop) if np is not None else {}
        pages = _grid_pages(imgs, nums, flags, cut_frames, segs, fps, a, out, name, font, hfont)
        full = []
        if a.full_flagged and flags:
            big = grab(a.video, info, sorted(flags), None)
            for f, im in big.items():
                p = out / f'{name}_f{f}_原尺寸.png'; im.save(p); full.append(str(p))
        report.append({'name': name, 'frames': [f0, f1], 'time': [round(f0 / fps, 3), round((f1 + 1) / fps, 3)],
                       'pages': pages, 'flagged': [{'f': f, 'at': clock(f / fps), 'kind': k, **nums.get(f, {})}
                                                    for f, k in sorted(flags.items())],
                       'full_size': full,
                       'frames_detail': [{'f': f, **nums.get(f, {})} for f in frames if f in imgs]})
        print(f'[grid] {name}: {len(imgs)} frames -> {len(pages)} pages, {len(flags)} flagged', file=sys.stderr)
    rep = {'tool': 'qa/frame_sheets grid', 'input': str(a.video), 'fps': fps,
           'thresholds': {'jump': a.jump, 'pop': a.pop, 'scale': 'largest 8x6-block mean |diff| of 96 px grey, 0-255',
                          'sub_band_left_out': a.sub_band},
           'scope': 'every frame shown, no similar-frame skipping; red frames are hints to look at, not verdicts',
           'jobs': report}
    (out / f'{jobs[0][2] if len(jobs) == 1 else "逐帧_汇总"}.json').write_text(json.dumps(rep, ensure_ascii=False, indent=1), encoding='utf-8')
    return 0


def _grid_pages(imgs, nums, flags, cut_frames, segs, fps, a, out, name, font, hfont):
    fs = sorted(imgs)
    if not fs:
        return []
    cw, ch = imgs[fs[0]].size
    lab = max(18, a.cell // 22)
    per = a.rows * a.cols
    npg = (len(fs) + per - 1) // per
    pages = []
    for k in range(npg):
        chunk = fs[k * per:(k + 1) * per]
        head = lab + 14
        page = Image.new('RGB', (a.cols * (cw + 6) + 6, head + a.rows * (ch + lab + 6) + 6), BG)
        d = ImageDraw.Draw(page)
        s0 = shot_at(segs, chunk[0]) if segs else None
        title = (f'{name}   f{chunk[0]}–f{chunk[-1]}   {clock(chunk[0] / fps)}–{clock((chunk[-1] + 1) / fps)}'
                 f'   {s0["name"] if s0 else ""}   第 {k + 1}/{npg} 页   红框=单帧突变/跳（提示，要看图定）')
        d.text((8, 5), title, font=hfont, fill=YEL)
        for j, f in enumerate(chunk):
            x = 6 + (j % a.cols) * (cw + 6); y = head + (j // a.cols) * (ch + lab + 6)
            page.paste(imgs[f], (x, y + lab))
            n = nums.get(f, {})
            txt = f'f{f}  {clock(f / fps)}' + (f'  Δ{n["blk"]:.0f}' if n.get('blk') is not None else '')
            col = FG
            if f in cut_frames:
                txt += '  ▶切'; col = YEL
                d.rectangle((x - 3, y, x - 1, y + lab + ch), fill=YEL)
            if f in flags:
                txt += f'  {flags[f]}'; col = RED
                d.rectangle((x - 1, y + lab - 1, x + cw, y + lab + ch), outline=RED, width=3)
            d.text((x + 2, y + 1), txt, font=font, fill=col)
        p = out / f'{name}_{k + 1:02d}.jpg'
        page.save(p, quality=90); pages.append(str(p))
    return pages


# ---------------------------------------------------------------- crop
def crop(a):
    info = video_info(a.video)
    fps = info['fps']
    frames = parse_frames(a.frames)
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    imgs = grab(a.video, info, frames, None)
    box = [int(v) for v in a.box.split(',')] if a.box else None
    saved, tiles = [], []
    font = _font(22, a.font)
    for f in frames:
        im = imgs.get(f)
        if im is None:
            continue
        if box:
            x, y, w, h = box
            im = im.crop((x, y, x + w, y + h))
        if a.zoom and a.zoom != 1:
            im = im.resize((im.width * a.zoom, im.height * a.zoom), Image.NEAREST)
        tag = f'_crop_{"_".join(map(str, box))}' if box else ''
        p = out / f'{a.name or "原尺寸"}_f{f}{tag}.png'
        im.save(p); saved.append(str(p)); tiles.append((f, im))
    strip = None
    if box and len(tiles) > 1:
        tw, th = tiles[0][1].size
        cols = min(a.cols, len(tiles)); rows = (len(tiles) + cols - 1) // cols
        page = Image.new('RGB', (cols * (tw + 6) + 6, rows * (th + 34) + 6), BG)
        d = ImageDraw.Draw(page)
        for j, (f, im) in enumerate(tiles):
            x = 6 + (j % cols) * (tw + 6); y = 6 + (j // cols) * (th + 34)
            d.text((x + 2, y + 2), f'f{f}  {clock(f / fps)}', font=font, fill=FG)
            page.paste(im, (x, y + 30))
        strip = out / f'{a.name or "原尺寸"}_f{tiles[0][0]}-f{tiles[-1][0]}_crop_{"_".join(map(str, box))}.jpg'
        page.save(strip, quality=95)
    print(f'[crop] {len(saved)} frames at original size' + (f' (x{a.zoom})' if a.zoom != 1 else '') +
          (f'; strip {strip}' if strip else ''), file=sys.stderr)
    (out / f'{a.name or "原尺寸"}_crop.json').write_text(json.dumps(
        {'tool': 'qa/frame_sheets crop', 'input': str(a.video), 'frames': frames, 'box': box, 'zoom': a.zoom,
         'files': saved, 'strip': str(strip) if strip else None}, ensure_ascii=False, indent=1), encoding='utf-8')
    return 0


# ---------------------------------------------------------------- cuts
def cut_hints(c, nums, nb, na, a):
    """Hints for one cut from the numbers of its frames (frame c is the first frame of the next shot)."""
    h = []
    pre = [nums.get(c - k, {}) for k in range(nb, 0, -1)]
    post = [nums.get(c + k, {}) for k in range(na)]
    if np is None or not pre or not post or not pre[-1] or not post[0]:
        return h, None

    def ends(fr, side, label):
        if fr['luma'] < a.dark:
            h.append(f'{label}暗（L{fr["luma"]:.0f}）')
        if fr['sharp'] < a.soft_abs and (fr['sharp'] < a.empty and fr['detail'] < 20 or fr['detail'] < 12):
            h.append(f'{label}空（几乎没内容）')
        elif fr['sharp'] < a.soft_abs:
            h.append(f'{label}虚')
        elif len(side) > 1 and fr['sharp'] < a.soft * max(p['sharp'] for p in side if p):
            h.append(f'{label}由虚到实' if label.startswith('后') else f'{label}变虚')

    ends(post[0], post, '后镜开头')
    ends(pre[-1], pre, '前镜结尾')
    a0, b0 = pre[-1], post[0]
    if b0['sharp'] >= a.empty and b0['detail'] >= 25 and b0['sharp'] < a.softer * a0['sharp'] and \
            not any(x.startswith('后镜开头虚') or x.startswith('后镜开头由虚') for x in h):
        h.append(f'后镜开头比前镜虚得多（S{b0["sharp"]:.0f} 对 S{a0["sharp"]:.0f}：焦点落得住吗）')
    dl = abs(b0['L'] - a0['L'])
    if dl >= a.luma_jump:
        h.append(f'亮度跳 ΔL{dl:.0f}')
    if len(pre) > 1 and (pre[-1].get('delta') or 0) >= a.moving:
        h.append(f'前镜没停稳就切（末帧Δ{pre[-1]["delta"]:.1f}）')
    ds = {f: nums.get(f, {}).get('delta') for f in range(c - nb + 1, c + na)}
    ds = {f: v for f, v in ds.items() if v is not None}
    off = None
    if ds:
        fmax = max(ds, key=ds.get)
        off = fmax - c
        if off != 0 and ds[fmax] > 1.5 * (ds.get(c) or 0) + 2:
            h.append(f'最大变化不在切点（差{off:+d}帧：闪白/溶解，或剪辑表和成片对不上）')
    return h, off


def _short(s, n=30):
    return s if len(s) <= n else s[:n - 1] + '…'


def cuts(a):
    info = video_info(a.video)
    fps = info['fps']
    segs = load_edl(a.edl, fps)
    rows = []
    for k, (s, t) in enumerate(zip(segs, segs[1:]), 1):
        c = t['f0']
        rows.append({'n': k, 'f': c, 't': round(c / fps, 3), 'at': clock(c / fps), 'before': s['name'], 'after': t['name'],
                     'before_kind': s.get('kind'), 'after_kind': t.get('kind'),
                     'edl_gap': None if s['f1'] == t['f0'] else t['f0'] - s['f1']})
    if a.only:
        keep = set(parse_frames(a.only)); rows = [r for r in rows if r['n'] in keep]
    if a.range:
        t0, t1 = _span(a.range); rows = [r for r in rows if t0 <= r['t'] <= t1]
    need = sorted({r['f'] + k for r in rows for k in range(-a.before - 1, a.after)})
    imgs = grab(a.video, info, need, a.cell)
    nums = measure(imgs)
    for r in rows:
        r['hints'], r['max_change_offset'] = cut_hints(r['f'], nums, a.before, a.after, a)
        r['frames'] = [{'f': f, **nums.get(f, {})} for f in range(r['f'] - a.before, r['f'] + a.after)]
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    pages = _cut_pages(rows, imgs, fps, a, out)
    flagged = [r for r in rows if r['hints']]
    rep = {'tool': 'qa/frame_sheets cuts', 'input': str(a.video), 'edl': str(a.edl), 'fps': fps,
           'frames_before': a.before, 'frames_after': a.after,
           'thresholds': {'dark_luma': a.dark, 'empty_sharp': a.empty, 'soft_sharp': a.soft_abs, 'soft_ratio': a.soft,
                          'softer_ratio': a.softer, 'luma_jump_L': a.luma_jump, 'moving_delta': a.moving,
                          'sharp_scale': f'Laplacian variance, 320 px grey, bottom {SHARP_BAND:.0%} (subtitles) left out'},
           'summary': {'cuts': len(rows), 'with_hints': len(flagged),
                       'offset_not_zero': sum(1 for r in rows if r['max_change_offset'] not in (0, None))},
           'scope': 'hints are where to look; whether a join works is decided by eye and written as a conclusion',
           'pages': pages, 'cuts': rows}
    (out / f'{a.name}.json').write_text(json.dumps(rep, ensure_ascii=False, indent=1), encoding='utf-8')
    print(f'[cuts] {len(rows)} cuts -> {len(pages)} pages; {len(flagged)} with hints', file=sys.stderr)
    for r in flagged:
        print(f"  #{r['n']:03d} {r['at']} f{r['f']}  {_short(r['before'])} → {_short(r['after'])}: {'；'.join(r['hints'])}", file=sys.stderr)
    return 0


def _cut_pages(rows, imgs, fps, a, out):
    if not rows or not imgs:
        return []
    cw, ch = next(iter(imgs.values())).size
    n = a.before + a.after
    gap, lab, head = 14, max(16, a.cell // 20), max(24, a.cell // 13)
    font = _font(max(12, a.cell // 24), a.font); hfont = _font(max(15, a.cell // 19), a.font)
    rw = n * (cw + 4) + gap + 8
    rh = head + lab + ch + 10
    pages = []
    for k in range(0, len(rows), a.per_page):
        chunk = rows[k:k + a.per_page]
        page = Image.new('RGB', (rw, len(chunk) * rh + 6), BG)
        d = ImageDraw.Draw(page)
        for j, r in enumerate(chunk):
            y = 6 + j * rh
            hdr = f"#{r['n']:03d}  f{r['f']}  {r['at']}   {_short(r['before'])}  →  {_short(r['after'])}"
            d.text((6, y + 2), hdr, font=hfont, fill=YEL)
            if r['hints']:
                tw = d.textlength(hdr, font=hfont) if hasattr(d, 'textlength') else len(hdr) * 9
                d.text((14 + tw, y + 2), '  ' + '；'.join(r['hints']), font=hfont, fill=RED)
            for i in range(n):
                f = r['f'] - a.before + i
                x = 4 + i * (cw + 4) + (gap if i >= a.before else 0)
                im = imgs.get(f)
                if im is not None:
                    page.paste(im, (x, y + head + lab))
                nm = (a.before - i) if i < a.before else (i - a.before + 1)
                sign = '-' if i < a.before else '+'
                fi = r['frames'][i]
                nn = '' if np is None or not fi.get('luma') else f"  L{fi['luma']:.0f} S{fi['sharp']:.0f}"
                d.text((x + 2, y + head), f'{sign}{nm} f{f}  {clock(f / fps)}{nn}', font=font,
                       fill=(RED if i < a.before else GRN))
            sx = 4 + a.before * (cw + 4) + gap // 2 - 2
            d.rectangle((sx - 1, y + head, sx + 1, y + head + lab + ch), fill=YEL)
        p = out / f'{a.name}_{k // a.per_page + 1:02d}.jpg'
        page.save(p, quality=90); pages.append(str(p))
    return pages


# ---------------------------------------------------------------- cli
def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='mode', required=True)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--video', type=Path, required=True)
    common.add_argument('--out', type=Path, required=True, help='output folder (created); never the episode folder unless you mean it')
    common.add_argument('--name', help='file name prefix')
    common.add_argument('--font', help='CJK font file (default: machine config fonts_dir, then system fonts)')
    g = sub.add_parser('grid', parents=[common], help='every frame of a range, one cell each')
    g.add_argument('--range', help='time span, e.g. 12.0-15.3 or 1:02.5-1:04')
    g.add_argument('--frames', help='frame span, e.g. 362-457')
    g.add_argument('--edl', type=Path, help='edit list: for --shot/--kind and for cut marks and shot names')
    g.add_argument('--shot', help='edit-list shot numbers (1-based), e.g. 7 or 7,9-11')
    g.add_argument('--kind', help='every shot of this kind in the edit list, e.g. gfx')
    g.add_argument('--pad', type=int, default=0, help='extra frames before/after each shot')
    g.add_argument('--rows', type=int, default=4)
    g.add_argument('--cols', type=int, default=6)
    g.add_argument('--cell', type=int, default=480, help='cell width in px (height follows the film)')
    g.add_argument('--jump', type=float, default=8.0, help='non-cut change marked as a jump (largest-block mean |diff|, 0-255)')
    g.add_argument('--pop', type=float, default=8.0, help='single-frame pop: change into and out of a frame both above this (same scale)')
    g.add_argument('--full-flagged', action='store_true', help='also save red frames at original size')
    g.add_argument('--sub-band', type=float, default=SUB_BAND,
                   help='bottom share of the frame left out of the pop/jump test (subtitle changes); 0 = whole frame, e.g. to catch 1-frame subtitle gaps')
    c = sub.add_parser('crop', parents=[common], help='given frames at original size')
    c.add_argument('--frames', required=True, help='e.g. 4257,4260-4262')
    c.add_argument('--box', help='x,y,w,h in film pixels')
    c.add_argument('--zoom', type=int, default=1, help='integer nearest-neighbour zoom of the crop')
    c.add_argument('--cols', type=int, default=4, help='strip columns when several frames share a box')
    k = sub.add_parser('cuts', parents=[common], help='last/first frames around every cut of the edit list')
    k.add_argument('--edl', type=Path, required=True)
    k.add_argument('--before', type=int, default=3)
    k.add_argument('--after', type=int, default=3)
    k.add_argument('--cell', type=int, default=320)
    k.add_argument('--per-page', type=int, default=8)
    k.add_argument('--only', help='cut numbers, e.g. 12,15-18')
    k.add_argument('--range', help='only cuts in this time span')
    k.add_argument('--dark', type=float, default=28.0, help='mean luma (0-255) below which a start/end is called dark')
    k.add_argument('--empty', type=float, default=10.0, help='sharpness below this with little tonal spread (grey std < 20) = almost nothing in the picture (plain paper, empty dark); a sharpness this low with a wide spread is soft focus')
    k.add_argument('--soft-abs', type=float, default=30.0, help='sharpness below this = soft focus')
    k.add_argument('--soft', type=float, default=0.45, help='edge frame below this share of the sharpest frame of its side = soft-to-sharp')
    k.add_argument('--softer', type=float, default=0.25, help='next shot start below this share of the previous end sharpness (and not plain) = much softer')
    k.add_argument('--moving', type=float, default=4.5, help='change into the last frame before the cut that counts as still moving')
    k.add_argument('--luma-jump', type=float, default=45.0, help='L* (0-100) jump across the cut worth a look (column flash line 45)')
    a = p.parse_args(argv)
    if a.mode == 'cuts' and not a.name:
        a.name = '切点首尾帧'
    return {'grid': grid, 'crop': crop, 'cuts': cuts}[a.mode](a)


if __name__ == '__main__':
    raise SystemExit(main())
