"""切点视觉焦点重心接力审计工具（qi-qa / shu-cut-continuity）。

对 EDL（或时间点清单）中每一刀硬切，取切点前 3 帧平均与后 3 帧平均，结合
「高对比边缘梯度 + 局部高亮度凸显 + 帧间运动差分」计算主视觉焦点重心 (cx, cy)（归一化 0..1，
自动屏蔽底部字幕安全带避免固定字幕拉偏焦点），输出两镜焦点欧氏位移 dist 与水平位移 dx。

凡 dist > --dist-thr（默认 0.35）或相邻镜头时长 < --short-s（默认 1.5s）自动标红告警，
并生成带红/绿十字焦点连线的切点对照拼图（左半=上一镜末帧标绿点，右半=下一镜首帧标红点与位移连线）。

用法：
    python focus_trace.py --video film.mp4 --edl edl.json \
        --out-json focus_trace.json --out-sheet focus_trace.jpg
"""
import argparse
import json
import math
import statistics
import sys
from pathlib import Path

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock  # noqa: E402

ANALYSIS_W = 320
ANALYSIS_H = 180


def parse_clock(s):
    """解析 'M:SS.s' 或纯秒数字符串为浮点秒。"""
    s = str(s).strip()
    if ':' in s:
        parts = s.split(':')
        if len(parts) == 2:
            return float(parts[0]) * 60.0 + float(parts[1])
        if len(parts) == 3:
            return float(parts[0]) * 3600.0 + float(parts[1]) * 60.0 + float(parts[2])
    return float(s)


def parse_range(spec):
    if not spec:
        return None
    a, b = spec.split('-', 1)
    return parse_clock(a), parse_clock(b)


def load_edl_cuts(edl_path, fps, total_frames):
    """从 edl.json（segs 列表）或纯时间点列表解析全部切点及前后镜元信息。"""
    data = json.loads(Path(edl_path).read_text(encoding='utf-8-sig'))
    segs = None
    if isinstance(data, dict):
        if isinstance(data.get('segs'), list):
            segs = data['segs']
        elif isinstance(data.get('cuts'), list):
            # 支持 {"cuts": [t1, t2, ...]} 或 {"cuts": [{"t": ...}, ...]}
            times = sorted(set(
                float(x['t'] if isinstance(x, dict) else x)
                for x in data['cuts']
            ))
            dur = total_frames / fps
            bounds = [0.0] + [t for t in times if 0.0 < t < dur] + [dur]
            segs = [
                {'t0': bounds[i], 't1': bounds[i + 1], 'f0': int(round(bounds[i] * fps)),
                 'f1': int(round(bounds[i + 1] * fps)), 'kind': 'shot', 'id': f'S{i:02d}'}
                for i in range(len(bounds) - 1)
            ]
    elif isinstance(data, list):
        if data and isinstance(data[0], (int, float)):
            dur = total_frames / fps
            bounds = [0.0] + [float(t) for t in sorted(set(data)) if 0.0 < float(t) < dur] + [dur]
            segs = [
                {'t0': bounds[i], 't1': bounds[i + 1], 'f0': int(round(bounds[i] * fps)),
                 'f1': int(round(bounds[i + 1] * fps)), 'kind': 'shot', 'id': f'S{i:02d}'}
                for i in range(len(bounds) - 1)
            ]
        else:
            segs = data

    if not segs:
        raise SystemExit(f'focus_trace: 无法从 {edl_path} 解析 segs/cuts')

    def seg_label(idx, s):
        if s.get('gfx'):
            return f"#{idx:02d} gfx:{s['gfx']}"
        if s.get('file'):
            return f"#{idx:02d} {s.get('kind', '')}:{Path(s['file']).stem}"
        return f"#{idx:02d} {s.get('kind', 'shot')}:{s.get('id', idx)}"

    cuts = []
    for i in range(len(segs) - 1):
        sa, sb = segs[i], segs[i + 1]
        if sb.get('f0') is not None:
            cut_f = int(sb['f0'])
        elif sa.get('f1') is not None:
            cut_f = int(sa['f1'])
        else:
            cut_f = int(round(float(sb.get('t0', sa.get('t1', 0.0))) * fps))
        if cut_f <= 0 or cut_f >= total_frames - 1:
            continue

        fa0 = int(sa['f0']) if sa.get('f0') is not None else int(round(float(sa.get('t0', 0.0)) * fps))
        fa1 = int(sa['f1']) if sa.get('f1') is not None else cut_f
        fb0 = cut_f
        fb1 = int(sb['f1']) if sb.get('f1') is not None else int(round(float(sb.get('t1', (cut_f + fps) / fps)) * fps))

        prev_dur = max(0.0, (fa1 - fa0) / fps)
        next_dur = max(0.0, (fb1 - fb0) / fps)
        t = cut_f / fps
        cuts.append({
            'cut_index': len(cuts) + 1,
            'frame': cut_f,
            't': round(t, 3),
            'at': clock(t),
            'prev_seg_idx': i,
            'next_seg_idx': i + 1,
            'prev_label': seg_label(i, sa),
            'next_label': seg_label(i + 1, sb),
            'prev_dur_s': round(prev_dur, 2),
            'next_dur_s': round(next_dur, 2),
        })
    return cuts


def compute_focus_centroid(frames_bgr, sub_band_ratio=0.16):
    """对连续帧序列（通常 3 帧）计算视觉焦点重心 (cx, cy)（归一化 0..1）。

    融合三类显著性特征：
      1) 高对比边缘梯度（Sobel 幅值，0.45）
      2) 局部亮度凸显与高亮度对比（相对中位亮度偏差 + 高亮突出，0.25）
      3) 帧间运动差分（捕捉奔马、人物动作等动态主体，0.30）
    自动压低底部 sub_band_ratio 字幕区权重（×0.05），避免居中字幕把焦点死拉到底部。
    """
    if not frames_bgr:
        return 0.5, 0.5

    small_grays = []
    small_hsv_s = []
    for f in frames_bgr:
        sm = cv2.resize(f, (ANALYSIS_W, ANALYSIS_H), interpolation=cv2.INTER_AREA)
        gray = cv2.cvtColor(sm, cv2.COLOR_BGR2GRAY).astype(np.float32) / 255.0
        hsv = cv2.cvtColor(sm, cv2.COLOR_BGR2HSV)
        small_grays.append(gray)
        small_hsv_s.append(hsv[:, :, 1].astype(np.float32) / 255.0)

    mean_gray = np.mean(small_grays, axis=0)
    mean_sat = np.mean(small_hsv_s, axis=0)

    # 1. 高对比边缘梯度
    gx = cv2.Sobel(mean_gray, cv2.CV_32F, 1, 0, ksize=3)
    gy = cv2.Sobel(mean_gray, cv2.CV_32F, 0, 1, ksize=3)
    grad = cv2.GaussianBlur(np.hypot(gx, gy), (0, 0), 3.0)
    grad_max = float(grad.max())
    grad_n = grad / (grad_max + 1e-6)

    # 2. 局部高亮度与全局反差凸显（兼顾亮主体与宣纸上的深墨主体）
    med = float(np.median(mean_gray))
    contrast = np.abs(mean_gray - med)
    hi_luma = np.maximum(0.0, mean_gray - med)
    luma_map = cv2.GaussianBlur(0.55 * contrast + 0.30 * hi_luma + 0.15 * mean_sat, (0, 0), 4.0)
    luma_n = luma_map / (float(luma_map.max()) + 1e-6)

    # 3. 帧间运动差分
    if len(small_grays) >= 2:
        diffs = [np.abs(small_grays[i + 1] - small_grays[i]) for i in range(len(small_grays) - 1)]
        mot = cv2.GaussianBlur(np.mean(diffs, axis=0), (0, 0), 3.5)
        mot_p99 = float(np.percentile(mot, 99))
        # 仅当存在明显运动（> 0.015）时赋予运动权重，静帧图不被微小编码噪点干扰
        mot_strength = min(1.0, max(0.0, (mot_p99 - 0.012) / 0.04))
        mot_n = (mot / (float(mot.max()) + 1e-6)) * mot_strength
    else:
        mot_n = np.zeros_like(mean_gray)
        mot_strength = 0.0

    w_mot = 0.30 * mot_strength
    w_grad = 0.45 + 0.18 * (1.0 - mot_strength)
    w_luma = 0.25 + 0.12 * (1.0 - mot_strength)
    sal = w_grad * grad_n + w_luma * luma_n + w_mot * mot_n

    # 屏蔽极边暗角（4%）与底部字幕带
    sal[:int(ANALYSIS_H * 0.04), :] *= 0.2
    sal[:, :int(ANALYSIS_W * 0.03)] *= 0.2
    sal[:, int(ANALYSIS_W * 0.97):] *= 0.2
    if sub_band_ratio > 0:
        sub_y = int(round(ANALYSIS_H * (1.0 - sub_band_ratio)))
        sal[sub_y:, :] *= 0.05

    peak = float(sal.max())
    if peak < 1e-4:
        return 0.5, 0.5

    # 取前 12% 显著区域算加权质心，防止四周均匀背景把重心拖向中心 (0.5, 0.5)
    thr = float(np.percentile(sal, 88))
    mask = sal >= max(thr, peak * 0.35)
    weights = np.where(mask, sal ** 2, 0.0)
    total_w = float(weights.sum())
    if total_w < 1e-6:
        return 0.5, 0.5

    yy, xx = np.mgrid[0:ANALYSIS_H, 0:ANALYSIS_W]
    cx = float((weights * xx).sum() / total_w) / ANALYSIS_W
    cy = float((weights * yy).sum() / total_w) / ANALYSIS_H
    return round(cx, 4), round(cy, 4)


def grab_window(cap, center_frames, total_frames):
    """按帧号列表读取对应 BGR 帧。"""
    valid = [max(0, min(total_frames - 1, f)) for f in center_frames]
    start = min(valid)
    end = max(valid)
    cap.set(cv2.CAP_PROP_POS_FRAMES, start)
    buf = {}
    for fi in range(start, end + 1):
        ok, frame = cap.read()
        if not ok:
            break
        if fi in valid:
            buf[fi] = frame
    return [buf[fi] for fi in valid if fi in buf]


def draw_cross(draw, x, y, color, radius=11, width=3):
    draw.ellipse((x - radius, y - radius, x + radius, y + radius), outline=color, width=width)
    draw.line((x - radius - 6, y, x + radius + 6, y), fill=color, width=width)
    draw.line((x, y - radius - 6, x, y + radius + 6), fill=color, width=width)


def render_sheet(rows, thumbs, out_path, cell_w=420, cols=2):
    """生成带红/绿十字焦点与连线的切点对照拼图。"""
    from PIL import Image, ImageDraw, ImageFont

    if not rows:
        return []
    font = None
    for fp in (
        str(Path.home() / 'Library/Fonts/Noto Sans SC Bold (TrueType).otf'),
        str(Path.home() / 'Library/Fonts/STZHONGS.TTF'),
        '/System/Library/Fonts/PingFang.ttc',
        '/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc',
    ):
        if Path(fp).exists():
            try:
                font = ImageFont.truetype(fp, 15)
                break
            except Exception:
                pass
    if font is None:
        font = ImageFont.load_default()

    cells = []
    for r in rows:
        pair = thumbs.get(r['cut_index'])
        if not pair:
            continue
        fa_bgr, fb_bgr = pair
        h0, w0 = fa_bgr.shape[:2]
        cell_h = int(round(cell_w * h0 / w0))
        ia = Image.fromarray(cv2.cvtColor(cv2.resize(fa_bgr, (cell_w, cell_h), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2RGB))
        ib = Image.fromarray(cv2.cvtColor(cv2.resize(fb_bgr, (cell_w, cell_h), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2RGB))

        hdr_h = 28
        gap = 8
        cw = cell_w * 2 + gap
        ch = cell_h + hdr_h
        is_flag = r['flagged']
        bg_col = (135, 24, 24) if is_flag else (34, 34, 38)
        cell = Image.new('RGB', (cw, ch), bg_col)
        cell.paste(ia, (0, hdr_h))
        cell.paste(ib, (cell_w + gap, hdr_h))

        d = ImageDraw.Draw(cell)
        # 左半：上一镜末帧标绿十字
        ax = r['focus_before'][0] * cell_w
        ay = hdr_h + r['focus_before'][1] * cell_h
        draw_cross(d, ax, ay, (60, 235, 95), radius=10, width=3)

        # 右半：下一镜首帧标红十字 + 上一镜焦点绿虚标 + 橙红位移连线
        bx = cell_w + gap + r['focus_after'][0] * cell_w
        by = hdr_h + r['focus_after'][1] * cell_h
        prev_on_b_x = cell_w + gap + r['focus_before'][0] * cell_w
        prev_on_b_y = hdr_h + r['focus_before'][1] * cell_h
        d.line((prev_on_b_x, prev_on_b_y, bx, by), fill=(255, 195, 40) if not r['focus_jump'] else (255, 65, 55), width=3)
        d.ellipse((prev_on_b_x - 6, prev_on_b_y - 6, prev_on_b_x + 6, prev_on_b_y + 6), outline=(60, 235, 95), width=2)
        draw_cross(d, bx, by, (255, 55, 55), radius=10, width=3)

        tags = []
        if r['focus_jump']:
            tags.append('FOCUS_JUMP')
        if r['short_shot']:
            tags.append('SHORT')
        tag_str = (' [' + '+'.join(tags) + ']') if tags else ''
        title = (
            f"C{r['cut_index']:02d} {r['at']}  {r['prev_label']} -> {r['next_label']}  "
            f"dist={r['dist']:.2f} dx={r['dx']:+.2f} ({r['prev_dur_s']}s/{r['next_dur_s']}s){tag_str}"
        )
        d.text((8, 5), title, fill=(255, 245, 210) if is_flag else (225, 225, 225), font=font)
        if is_flag:
            d.rectangle((0, 0, cw - 1, ch - 1), outline=(255, 70, 60), width=3)
        cells.append(cell)

    if not cells:
        return []

    out_path = Path(out_path)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # 若总数 <= 24 单张完整输出；否则主文件输出告警浓缩页（如无告警则前 24 刀），并按页保存全量分页
    per_page = 20
    saved = []

    def compose(chunk, dst):
        cw = chunk[0].width
        ch = max(c.height for c in chunk)
        nrow = (len(chunk) + cols - 1) // cols
        pad = 10
        page = Image.new('RGB', (cols * cw + (cols + 1) * pad, nrow * ch + (nrow + 1) * pad), (12, 12, 14))
        for j, c in enumerate(chunk):
            page.paste(c, (pad + (j % cols) * (cw + pad), pad + (j // cols) * (ch + pad)))
        page.save(dst, quality=88)
        saved.append(str(dst))

    if len(cells) <= per_page:
        compose(cells, out_path)
    else:
        # 主图放全部告警刀（最多 24 刀），便于一眼审完所有问题点；同时输出全量分页 _p01, _p02...
        flagged_cells = [cells[i] for i, r in enumerate(rows) if r['flagged'] and i < len(cells)]
        compose((flagged_cells or cells)[:24], out_path)
        for k in range(0, len(cells), per_page):
            p_dst = out_path.with_name(f"{out_path.stem}_p{k // per_page + 1:02d}{out_path.suffix}")
            compose(cells[k:k + per_page], p_dst)
    return saved


def analyze_video(video_path, edl_path, dist_thr=0.35, short_s=1.5, time_range=None,
                  sub_band_ratio=0.16, keep_thumbs=False):
    cap = cv2.VideoCapture(str(video_path))
    if not cap.isOpened():
        raise SystemExit(f'focus_trace: 无法打开视频 {video_path}')
    fps = float(cap.get(cv2.CAP_PROP_FPS)) or 30.0
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    cuts = load_edl_cuts(edl_path, fps, total_frames)
    if time_range:
        t_lo, t_hi = time_range
        cuts = [c for c in cuts if t_lo <= c['t'] <= t_hi]

    rows = []
    thumbs = {}
    for c in cuts:
        cf = c['frame']
        before_frames = grab_window(cap, [cf - 3, cf - 2, cf - 1], total_frames)
        after_frames = grab_window(cap, [cf, cf + 1, cf + 2], total_frames)
        if not before_frames or not after_frames:
            continue
        fb = compute_focus_centroid(before_frames, sub_band_ratio=sub_band_ratio)
        fa = compute_focus_centroid(after_frames, sub_band_ratio=sub_band_ratio)
        dx = round(fa[0] - fb[0], 4)
        dy = round(fa[1] - fb[1], 4)
        dist = round(math.hypot(dx, dy), 4)
        focus_jump = dist > dist_thr
        short_shot = (c['prev_dur_s'] < short_s) or (c['next_dur_s'] < short_s)
        short_side = []
        if c['prev_dur_s'] < short_s:
            short_side.append('prev')
        if c['next_dur_s'] < short_s:
            short_side.append('next')
        flagged = focus_jump or short_shot
        row = {
            **c,
            'focus_before': [fb[0], fb[1]],
            'focus_after': [fa[0], fa[1]],
            'dx': dx,
            'dy': dy,
            'dist': dist,
            'focus_jump': focus_jump,
            'short_shot': short_shot,
            'short_side': short_side,
            'flagged': flagged,
        }
        rows.append(row)
        if keep_thumbs:
            thumbs[c['cut_index']] = (before_frames[-1], after_frames[0])
    cap.release()

    dists = [r['dist'] for r in rows]
    jump_rows = [r for r in rows if r['focus_jump']]
    short_rows = [r for r in rows if r['short_shot']]
    flagged_rows = [r for r in rows if r['flagged']]
    summary = {
        'video': str(video_path),
        'edl': str(edl_path),
        'fps': round(fps, 3),
        'total_frames': total_frames,
        'cuts_analyzed': len(rows),
        'focus_jump_count': len(jump_rows),
        'focus_jump_share': round(len(jump_rows) / len(rows), 3) if rows else 0.0,
        'short_shot_cut_count': len(short_rows),
        'flagged_count': len(flagged_rows),
        'dist_median': round(statistics.median(dists), 4) if dists else 0.0,
        'dist_p90': round(sorted(dists)[int(0.9 * (len(dists) - 1))], 4) if dists else 0.0,
        'dist_max': round(max(dists), 4) if dists else 0.0,
        'thresholds': {'dist_thr': dist_thr, 'short_s': short_s, 'sub_band_ratio': sub_band_ratio},
    }
    report = {
        'tool': 'qa/focus_trace',
        'version': 1,
        'summary': summary,
        'flagged_cuts': flagged_rows,
        'cuts': rows,
    }
    return report, thumbs


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--video', type=Path, required=True, help='成片视频路径')
    p.add_argument('--edl', type=Path, required=True, help='edl.json 或时间点清单路径')
    p.add_argument('--out-json', '--json', dest='out_json', type=Path, help='输出 JSON 报告路径')
    p.add_argument('--out-sheet', type=Path, help='输出切点焦点连线对照拼图路径 (.jpg)')
    p.add_argument('--dist-thr', type=float, default=0.35, help='焦点欧氏位移告警阈值（默认 0.35）')
    p.add_argument('--short-s', type=float, default=1.5, help='短镜头告警阈值秒（默认 1.5s）')
    p.add_argument('--sub-band-ratio', type=float, default=0.16, help='底部字幕带屏蔽高度比例（默认 0.16）')
    p.add_argument('--range', dest='time_range', default=None, help='只测指定时间段，如 0:20-1:15')
    p.add_argument('--only-flagged', action='store_true', help='拼图只输出告警切点')
    a = p.parse_args(argv)

    tr = parse_range(a.time_range)
    report, thumbs = analyze_video(
        a.video, a.edl,
        dist_thr=a.dist_thr, short_s=a.short_s,
        time_range=tr, sub_band_ratio=a.sub_band_ratio,
        keep_thumbs=bool(a.out_sheet),
    )

    if a.out_sheet:
        sheet_rows = [r for r in report['cuts'] if (r['flagged'] or not a.only_flagged)]
        pages = render_sheet(sheet_rows, thumbs, a.out_sheet)
        report['sheets'] = pages

    txt = json.dumps(report, ensure_ascii=False, indent=2)
    if a.out_json:
        a.out_json.parent.mkdir(parents=True, exist_ok=True)
        a.out_json.write_text(txt, encoding='utf-8')
    else:
        print(txt)

    s = report['summary']
    print(
        f"[focus_trace] cuts={s['cuts_analyzed']} focus_jumps={s['focus_jump_count']} "
        f"({s['focus_jump_share']:.1%}) short={s['short_shot_cut_count']} "
        f"median_dist={s['dist_median']:.3f} max_dist={s['dist_max']:.3f}",
        file=sys.stderr,
    )
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
