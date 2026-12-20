"""Layer 2/3 零上下文盲审打包与跨镜实体账本确定性 Diff 工具（qi-qa v6 / shi-team-qc v4）。

两个子命令：
  1. prepare : 剥离全部项目/剧本/镜头名与制作史元信息，切片 15–30s 重叠原生视频窗 +
               对 CV 标红切点输出 5 FPS 连续帧表与 ±2.5s 独立切片（带中性秒表），
               生成零上下文敌意盲审提示词 blind_prompt.md、ledger_schema.json，
               以及仅供总监反查时间戳的 manifest.json（绝不交给盲审员）。
  2. diff    : 对盲审员输出的跨镜 4 列实体状态账本 JSON 执行确定性相邻镜头比对与单镜物理检查，
               检出换脸/换衣/换画风、车马/核心道具变形或消失、群演凭空消失、人物空间瞬移、
               门墙建筑结构突变、动作挥空（contact_target=thin_air/none）以及非法降级豁免字段，
               输出 sev0_diff.json 并在 --fail-on-sev0 时以非 0 退出码硬阻断。

用法：
    gpu_python blind_review_kit.py prepare --video sample.mp4 --audit audit.json --out blind_packet/
    gpu_python blind_review_kit.py diff --ledger entity_ledger.json --out sev0_diff.json --fail-on-sev0
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

import cv2

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import probe, require_tool  # noqa: E402

FONT_CANDIDATES = (
    str(Path.home() / 'Library/Fonts/Noto Sans SC Bold (TrueType).otf'),
    str(Path.home() / 'Library/Fonts/STZHONGS.TTF'),
    '/System/Library/Fonts/PingFang.ttc',
    '/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc',
)

# 严禁出现在账本或结论中的非法豁免/降级关键词（shi-team-qc v4 硬红线）
FORBIDDEN_WAIVER_KEYS = {
    'waived_as_existing_asset',
    'downgraded_to_l2',
    'downgrade_to_l2',
    'exempt_existing_asset',
    'existing_asset_waiver',
    'waived_sev0',
    'ignore_continuity',
    'skip_sev0',
    'approved_continuity_break',
}
FORBIDDEN_WAIVER_VALUE_PATTERNS = (
    re.compile(r'waived_as_existing_asset', re.IGNORECASE),
    re.compile(r'downgraded?_to_l2', re.IGNORECASE),
    re.compile(r'exempt_existing_asset', re.IGNORECASE),
    re.compile(r'既定素材特征.*(放行|豁免|降级)', re.IGNORECASE),
    re.compile(r'(降级为|归为)\s*L2.*(放行|豁免)', re.IGNORECASE),
)

# 动作挥空判定集合（与 _norm_text 一致，下划线统一为空格）
THIN_AIR_TARGETS = {
    'thin air', 'air', 'empty air', 'none', 'nothing', 'null', 'miss',
    'missed', 'no contact', 'no target', 'empty', '空气', '挥空', '无接触', '打空', '未击中', '',
}
NON_CONTACT_ACTIONS = {
    '', 'none', 'null', 'idle', 'static', 'standing', 'walking', 'talking',
    'speaking', 'looking', 'watching', 'riding', 'driving', 'sitting', '无', '静止', '站立', '对话',
}
STRIKE_ACTION_HINTS = (
    'hit', 'strike', 'whip', 'beat', 'swing', 'slash', 'push', 'kick', 'punch',
    'cane', 'staff', 'rod', 'stick', 'smack', 'flog', 'club', 'attack',
    '打', '挥', '抽', '击', '杖', '鞭', '推', '撞', '砍', '劈', '敲',
)

# 显著远近/对侧空间瞬移词组（与 _norm_text 一致，下划线统一为空格）
FAR_POS_TOKENS = ('far', 'distant', 'background', 'deep', 'back end', 'courtyard far', '远', '背景', '远处', '角落')
CLOSE_DOOR_POS_TOKENS = ('at door', 'doorway', 'foreground', 'front door', 'close up', 'gate front', '门前', '门口', '近景', '贴近')
LEFT_POS_TOKENS = ('far left', 'left edge', 'left corner', '最左', '左边缘')
RIGHT_POS_TOKENS = ('far right', 'right edge', 'right corner', '最右', '右边缘')


def load_font(size: int):
    from PIL import ImageFont

    for fp in FONT_CANDIDATES:
        if Path(fp).exists():
            try:
                return ImageFont.truetype(fp, size)
            except Exception:
                pass
    return ImageFont.load_default()


def _video_info(video_path: Path) -> tuple[float, int, int, bool]:
    info = probe(video_path)
    dur = float(info.get('format', {}).get('duration', 0.0))
    w, h, has_audio = 1920, 1080, False
    for st in info.get('streams', []):
        if st.get('codec_type') == 'video':
            w = int(st.get('width', w))
            h = int(st.get('height', h))
            if dur <= 0.0 and st.get('duration'):
                dur = float(st['duration'])
        elif st.get('codec_type') == 'audio':
            has_audio = True
    return dur, w, h, has_audio


def _build_overlap_windows(duration_s: float, window_sec: float, overlap_sec: float) -> list[tuple[float, float]]:
    """计算覆盖整个视频的 [t0, t1] 重叠滑窗列表。"""
    window_sec = max(5.0, float(window_sec))
    overlap_sec = max(0.0, min(window_sec * 0.6, float(overlap_sec)))
    if duration_s <= window_sec + 0.5:
        return [(0.0, round(duration_s, 3))]

    step = max(1.0, window_sec - overlap_sec)
    wins: list[tuple[float, float]] = []
    t = 0.0
    while t < duration_s - 0.5:
        t1 = min(duration_s, t + window_sec)
        if t1 >= duration_s - 0.5:
            t0 = max(0.0, duration_s - window_sec)
            wins.append((round(t0, 3), round(duration_s, 3)))
            break
        wins.append((round(t, 3), round(t1, 3)))
        t += step
    return wins


def _render_neutral_badge_png(width: int, height: int, label_text: str, out_png: Path) -> None:
    """在右上角渲染极简中性标签条（仅含 CUT-XX 与相对时长说明，零原视频剧透）。"""
    from PIL import Image, ImageDraw

    bw = min(width, max(240, int(round(width * 0.22))))
    bh = max(36, int(round(height * 0.045)))
    img = Image.new('RGBA', (bw, bh), (18, 22, 30, 185))
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, bw - 1, bh - 1), outline=(230, 230, 235, 180), width=2)
    font = load_font(max(14, int(round(bh * 0.50))))
    d.text((12, int(bh * 0.20)), label_text, fill=(245, 245, 245, 255), font=font)
    img.save(out_png)


def _cut_clean_mp4(
    src_video: Path,
    t0: float,
    t1: float,
    out_mp4: Path,
    has_audio: bool,
    badge_text: str | None = None,
    width: int = 1920,
    height: int = 1080,
) -> None:
    """切出绝对去元数据的中性 MP4 片段（可选右上角极简中性编号标签）。"""
    ffmpeg = require_tool('ffmpeg')
    seg_len = max(0.3, t1 - t0)
    tmp_dir: Path | None = None
    try:
        cmd = [
            ffmpeg, '-y', '-v', 'error',
            '-ss', f'{t0:.3f}', '-t', f'{seg_len:.3f}', '-i', str(src_video),
        ]
        if badge_text:
            tmp_dir = Path(tempfile.mkdtemp(prefix='blind_badge_'))
            badge_png = tmp_dir / 'badge.png'
            _render_neutral_badge_png(width, height, badge_text, badge_png)
            cmd += [
                '-loop', '1', '-t', f'{seg_len:.3f}', '-i', str(badge_png),
                '-filter_complex', '[0:v][1:v]overlay=W-w-16:16:shortest=1[vout]',
                '-map', '[vout]',
            ]
            if has_audio:
                cmd += ['-map', '0:a:0']
            else:
                cmd += ['-an']
        else:
            cmd += ['-map', '0:v:0']
            if has_audio:
                cmd += ['-map', '0:a:0']
            else:
                cmd += ['-an']

        cmd += [
            '-map_metadata', '-1',
            '-map_chapters', '-1',
            '-fflags', '+bitexact',
            '-metadata', 'title=',
            '-metadata', 'comment=',
            '-c:v', 'libx264', '-preset', 'fast', '-crf', '18', '-pix_fmt', 'yuv420p',
        ]
        if has_audio:
            cmd += ['-c:a', 'aac', '-b:a', '192k', '-shortest']
        cmd += ['-movflags', '+faststart', str(out_mp4)]
        subprocess.run(cmd, check=True)
    finally:
        if tmp_dir is not None:
            shutil.rmtree(tmp_dir, ignore_errors=True)


def _render_cut_fps_sheet(
    src_video: Path,
    t_cut: float,
    duration_s: float,
    out_jpg: Path,
    cut_label: str,
    cut_fps: float = 5.0,
    half_span_s: float = 1.4,
    cols: int = 5,
    cell_w: int = 384,
) -> int:
    """在 [t_cut - half_span_s, t_cut + half_span_s] 按 cut_fps 抽高清帧拼成匿名连续帧表。"""
    from PIL import Image, ImageDraw

    cap = cv2.VideoCapture(str(src_video))
    if not cap.isOpened():
        raise SystemExit(f'blind_review_kit: 无法打开视频 {src_video}')
    fps = float(cap.get(cv2.CAP_PROP_FPS) or 30.0)
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT) or 0)

    step = 1.0 / max(1.0, float(cut_fps))
    n_each = max(2, int(round(half_span_s / step)))
    offsets = [round((k - n_each) * step, 3) for k in range(2 * n_each + 1)]

    font_lbl = load_font(16)
    font_hdr = load_font(20)
    cells: list[Image.Image] = []

    for off in offsets:
        t = max(0.0, min(duration_s - 0.04, t_cut + off))
        fi = max(0, min(total_frames - 1, int(round(t * fps))))
        cap.set(cv2.CAP_PROP_POS_FRAMES, fi)
        ok, frame = cap.read()
        if not ok:
            continue
        h0, w0 = frame.shape[:2]
        cell_h = int(round(cell_w * h0 / w0))
        rgb = cv2.cvtColor(cv2.resize(frame, (cell_w, cell_h), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2RGB)
        im = Image.fromarray(rgb)

        is_cut = abs(off) < (step * 0.45)
        bar_h = 26
        cell = Image.new('RGB', (cell_w, cell_h + bar_h), (150, 95, 16) if is_cut else (28, 30, 36))
        cell.paste(im, (0, bar_h))
        d = ImageDraw.Draw(cell)
        rel_str = '0.0s (TRANSITION)' if is_cut else f'{off:+.1f}s'
        d.text((8, 4), f'{cut_label}  {rel_str}', fill=(255, 245, 200) if is_cut else (230, 230, 235), font=font_lbl)
        if is_cut:
            d.rectangle((0, 0, cell_w - 1, cell_h + bar_h - 1), outline=(255, 210, 50), width=4)
        cells.append(cell)

    cap.release()
    if not cells:
        return 0

    cw, ch = cells[0].width, cells[0].height
    rows = (len(cells) + cols - 1) // cols
    pad = 8
    top_h = 38
    sheet = Image.new('RGB', (cols * cw + (cols + 1) * pad, top_h + rows * ch + (rows + 1) * pad), (12, 12, 16))
    ImageDraw.Draw(sheet).text(
        (pad + 4, 8),
        f'{cut_label}  |  {cut_fps:g} FPS Continuous Sequence (Neutral Relative Time)',
        fill=(240, 240, 245),
        font=font_hdr,
    )
    for idx, cell in enumerate(cells):
        r, c = divmod(idx, cols)
        sheet.paste(cell, (pad + c * (cw + pad), top_h + pad + r * (ch + pad)))

    out_jpg.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_jpg, quality=92)
    return len(cells)


def build_ledger_schema() -> dict[str, Any]:
    return {
        '$schema': 'https://json-schema.org/draft/2020-12/schema',
        'title': 'BlindReviewEntityLedger',
        'type': 'object',
        'required': ['packet_id', 'blind_retelling', 'shots'],
        'properties': {
            'packet_id': {'type': 'string', 'description': '中性匿名包编号（如 packet_01）'},
            'blind_retelling': {
                'type': 'array',
                'description': '步骤 1：逐窗/逐段零先验实见口述，只写肉眼看到的像素事实，严禁猜测剧情意图',
                'items': {
                    'type': 'object',
                    'required': ['source_file', 'observed_facts'],
                    'properties': {
                        'source_file': {'type': 'string'},
                        'observed_facts': {'type': 'string'},
                    },
                },
            },
            'shots': {
                'type': 'array',
                'description': '步骤 2：逐镜 4 列实体状态账本',
                'items': {
                    'type': 'object',
                    'required': [
                        'shot_seq', 't_start', 't_end', 'scene_group',
                        'characters', 'vehicles_animals', 'supporting_cast_count',
                        'exit_shown', 'architecture', 'action_event',
                        'action_contact_target', 'physics_anomaly',
                    ],
                    'properties': {
                        'shot_seq': {'type': 'integer'},
                        't_start': {'type': 'number'},
                        't_end': {'type': 'number'},
                        'scene_group': {'type': 'string', 'description': '同一连续场景共享相同编号，如 scene_A / scene_B；信息图/主持口播单列如 card_1 / host_1'},
                        'characters': {
                            'type': 'array',
                            'items': {
                                'type': 'object',
                                'required': ['role_label', 'face_traits', 'costume', 'art_style', 'position'],
                                'properties': {
                                    'role_label': {'type': 'string'},
                                    'face_traits': {'type': 'string'},
                                    'costume': {'type': 'string'},
                                    'art_style': {'type': 'string'},
                                    'position': {'type': 'string'},
                                },
                            },
                        },
                        'vehicles_animals': {
                            'type': 'array',
                            'items': {
                                'type': 'object',
                                'required': ['type', 'color', 'roof_or_structure', 'count'],
                                'properties': {
                                    'type': {'type': 'string'},
                                    'color': {'type': 'string'},
                                    'roof_or_structure': {'type': 'string'},
                                    'count': {'type': 'integer'},
                                },
                            },
                        },
                        'supporting_cast_count': {'type': 'integer'},
                        'exit_shown': {'type': 'boolean'},
                        'architecture': {
                            'type': 'object',
                            'required': ['door_type', 'wall_material', 'lighting_mood'],
                            'properties': {
                                'door_type': {'type': 'string'},
                                'wall_material': {'type': 'string'},
                                'lighting_mood': {'type': 'string'},
                            },
                        },
                        'action_event': {'type': 'string'},
                        'action_contact_target': {'type': 'string', 'description': '动作实际接触到的物理目标；若挥在空气中未碰到目标，必须如实填写 thin_air 或 none'},
                        'physics_anomaly': {'type': 'string', 'description': '穿模、悬空、肢体畸形、物体凭空消失等；无异常填 none'},
                    },
                },
            },
        },
    }


def build_blind_prompt_md(win_files: list[str], cut_files: list[tuple[str, str]]) -> str:
    """生成绝对去溯源的零上下文敌意盲审标准提示词。"""
    lines = [
        '# 零上下文视频连续性盲审指令（Hostile Blind Review）',
        '',
        '## 核心铁律（必须严格遵守）',
        '1. **只信像素，不猜意图**：你没有任何剧本、项目背景或制作历史信息。严禁脑补“可能想表达什么”，只记录你在视频和连续帧中**亲眼看到的视觉事实**。',
        '2. **敌意挑错视角**：默认把每一个相邻镜头切点都当成“可能存在穿帮”的嫌疑对象，主动核查人物、车马、道具、建筑、群演数量、站位及打击/接触动作。',
        '3. **绝对禁止豁免或降级**：**严禁**以“风格化表达”、“艺术夸张”、“既定素材特征”、“历史已审过”为由，豁免或忽略任何跨镜变形、换脸、换画风、车马消失、群演消失、人物瞬移或挥空动作；禁止在 JSON 中添加任何豁免/降级字段（如 `waived_as_existing_asset`、`downgraded_to_L2`）。',
        '',
        '## 本次待审匿名素材清单（仅看以下文件）',
        '### 1) 重叠连续视频窗（按顺序完整观看）',
    ]
    for wf in win_files:
        lines.append(f'- `{wf}`')

    if cut_files:
        lines += [
            '',
            '### 2) 重点切点局部放大包（高帧率连续帧表 + 独立切片）',
        ]
        for clip_f, sheet_f in cut_files:
            lines.append(f'- `{clip_f}` + `{sheet_f}`')

    lines += [
        '',
        '## 执行步骤',
        '### 步骤 1：逐段盲叙实见（Evidence-First Blind Retelling）',
        '- 按文件顺序，用客观白描逐段写出你亲眼看到的内容：',
        '  - 有几个人？分别长什么样（年龄/胡须/发型）、穿什么颜色和款式的衣服、画风是厚涂写实还是扁平线描？',
        '  - 有几匹马/什么颜色/几辆车？车厢是封闭篷车还是敞篷伞车？下一镜马和车还在不在、形状颜色变没变？',
        '  - 画面里原本站着几个侍从/随从？下一镜他们是否还在，还是没有离场过程就凭空消失了？人物站位是否瞬间挪移？',
        '  - 背景门窗、廊柱、墙体材质在同场景相邻镜头里是否保持一致？',
        '  - 遇到挥杖、击打、推撞等动作时，逐帧盯紧武器/手部末端：**到底有没有碰到目标**，还是挥在空气中（`thin_air`）？',
        '',
        '### 步骤 2：填写 4 列实体状态账本 JSON',
        '- 严格按照同目录 `ledger_schema.json` 输出一份合法 JSON（保存为 `entity_ledger.json`）：',
        '  1. `characters`：每镜核心角色的 `role_label`、`face_traits`、`costume`、`art_style`、`position`；',
        '  2. `vehicles_animals`：每镜车马/动物的 `type`、`color`、`roof_or_structure`、`count`；',
        '  3. `supporting_cast_count` 与 `exit_shown`：群演/随从数量，及减少时是否实际播出了离场过程；',
        '  4. `architecture`（`door_type`、`wall_material`、`lighting_mood`）与动作因果（`action_event`、`action_contact_target`、`physics_anomaly`）。',
        '- 同一连续剧情场景的所有相邻镜头必须使用**同一个 `scene_group` 名称**（如 `scene_A`）；若中间插入了地图、文字卡、图表或现代主播口播，则给插卡分配独立 `scene_group`（如 `card_1`、`host_1`）。',
        '',
        '### 交付要求',
        '- 仅输出真实视觉证据与严格合规的 `entity_ledger.json`，不要替制作方找任何借口。',
        '',
    ]
    return '\n'.join(lines)


def prepare_blind_packet(
    video_path: Path,
    out_dir: Path,
    audit_path: Path | None = None,
    window_sec: float = 25.0,
    overlap_sec: float = 5.0,
    cut_fps: float = 5.0,
    cut_half_clip_s: float = 2.5,
) -> dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    duration_s, width, height, has_audio = _video_info(video_path)
    if duration_s <= 0.1:
        raise SystemExit(f'blind_review_kit: 无法获取有效时长 {video_path}')

    # 1. 重叠原生视频窗（绝对去元数据与原文件名）
    windows = _build_overlap_windows(duration_s, window_sec, overlap_sec)
    win_files: list[str] = []
    manifest_wins: list[dict[str, Any]] = []
    for idx, (t0, t1) in enumerate(windows, start=1):
        fname = f'win_{idx:02d}.mp4'
        _cut_clean_mp4(video_path, t0, t1, out_dir / fname, has_audio=has_audio)
        win_files.append(fname)
        manifest_wins.append({'file': fname, 'orig_t0': t0, 'orig_t1': t1, 'duration_s': round(t1 - t0, 3)})

    # 2. 对 CV 标红切点生成匿名 5 FPS 连续帧表 + ±2.5s 独立切片
    cut_files: list[tuple[str, str]] = []
    manifest_cuts: list[dict[str, Any]] = []
    if audit_path is not None and Path(audit_path).exists():
        audit = json.loads(Path(audit_path).read_text(encoding='utf-8-sig'))
        flagged = [c for c in audit.get('cuts', []) if c.get('risk_level') in ('sev0_candidate', 'high_risk')]
        flagged.sort(key=lambda c: float(c['t_sec']))
        for idx, c in enumerate(flagged, start=1):
            t_cut = float(c['t_sec'])
            s0 = max(0.0, t_cut - cut_half_clip_s)
            s1 = min(duration_s, t_cut + cut_half_clip_s)
            cut_tag = f'CUT-{idx:02d}'
            clip_name = f'cut_{idx:02d}_clip.mp4'
            sheet_name = f'cut_{idx:02d}_{int(round(cut_fps))}fps_sheet.jpg'
            _cut_clean_mp4(
                video_path,
                s0,
                s1,
                out_dir / clip_name,
                has_audio=has_audio,
                badge_text=f'{cut_tag}  ({s1 - s0:.1f}s)',
                width=width,
                height=height,
            )
            frames_n = _render_cut_fps_sheet(
                video_path,
                t_cut=t_cut,
                duration_s=duration_s,
                out_jpg=out_dir / sheet_name,
                cut_label=cut_tag,
                cut_fps=cut_fps,
            )
            cut_files.append((clip_name, sheet_name))
            manifest_cuts.append({
                'anon_id': cut_tag,
                'clip_file': clip_name,
                'sheet_file': sheet_name,
                'sheet_frames': frames_n,
                'orig_cut_id': c.get('cut_id'),
                'orig_t_sec': t_cut,
                'orig_clip_t0': round(s0, 3),
                'orig_clip_t1': round(s1, 3),
                'orig_shot_before': c.get('shot_before'),
                'orig_shot_after': c.get('shot_after'),
                'audit_reasons': c.get('reasons', []),
            })

    # 3. 写入零上下文提示词与 Schema（不含任何原项目名/文件名）
    prompt_path = out_dir / 'blind_prompt.md'
    prompt_path.write_text(build_blind_prompt_md(win_files, cut_files), encoding='utf-8')

    schema_path = out_dir / 'ledger_schema.json'
    schema_path.write_text(json.dumps(build_ledger_schema(), ensure_ascii=False, indent=2), encoding='utf-8')

    # 4. 写入仅供总监核对的 manifest.json（明确标记 INTERNAL_DIRECTOR_ONLY）
    manifest = {
        'INTERNAL_DIRECTOR_ONLY': True,
        'WARNING': '严禁将本文件交给盲审员！仅用于总监回收盲审结果后反查原视频时间戳与切点号。',
        'source_video': str(video_path),
        'source_audit': str(audit_path) if audit_path else None,
        'duration_s': round(duration_s, 3),
        'window_sec': window_sec,
        'overlap_sec': overlap_sec,
        'cut_fps': cut_fps,
        'windows': manifest_wins,
        'cuts': manifest_cuts,
    }
    manifest_path = out_dir / 'manifest.json'
    manifest_path.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding='utf-8')
    return manifest


def _norm_text(val: Any) -> str:
    if val is None:
        return ''
    s = str(val).strip().lower()
    s = re.sub(r'[\s_\-,，。.;；:：/\\|()（）\[\]]+', ' ', s).strip()
    return s


def _tokens(val: Any) -> set[str]:
    norm = _norm_text(val)
    if not norm:
        return set()
    # 英文按词切，中文保留连续词块与双字 bigram 以兼顾中英文表达细微差异
    parts = norm.split()
    out: set[str] = set()
    for p in parts:
        out.add(p)
        if re.search(r'[\u4e00-\u9fff]', p) and len(p) >= 2:
            for i in range(len(p) - 1):
                out.add(p[i:i + 2])
    return out


def _is_empty_descriptor(val: Any) -> bool:
    n = _norm_text(val)
    return n in ('', 'none', 'null', 'n a', 'na', 'unknown', 'unclear', '无', '未知', '未见', '不详')


def _descriptors_conflict(a: Any, b: Any, min_overlap: float = 0.45) -> bool:
    """判断两段实体属性描述是否实质冲突（允许轻微措辞/大小写差异，杜绝明显变更漏检）。"""
    if _is_empty_descriptor(a) or _is_empty_descriptor(b):
        return False
    na, nb = _norm_text(a), _norm_text(b)
    if na == nb:
        return False
    if na in nb or nb in na:
        # 防止 "black horse" vs "not black horse" 被包含误放
        if not any(neg in nb for neg in ('not ', 'no ', 'non ', '无', '非', '不')):
            return False

    ta, tb = _tokens(a), _tokens(b)
    if not ta or not tb:
        return False
    inter = ta & tb
    # 若两者存在明确对立颜色/材质/画风核心词，直接判冲突
    opposing_groups = [
        ({'black', 'dark', '黑', '深黑', '玄'}, {'white', 'pale', 'silver', '白', '灰白', '银白'}, {'brown', 'chestnut', '棕', '褐', '黄'}),
        ({'enclosed', 'covered', 'canopy', 'roofed', '篷', '篷车', '封闭', '车厢'}, {'umbrella', 'parasol', 'open', '伞', '伞车', '敞篷', '华盖'}),
        ({'realistic', 'painterly', 'oil', 'ink', '写实', '厚涂', '水墨'}, {'flat', 'cartoon', 'anime', 'vector', '扁平', '卡通', '简笔', '插画'}),
        ({'wood', 'wooden', 'timber', '木', '木门', '木质'}, {'stone', 'brick', 'iron', 'metal', 'marble', '石', '砖', '铁', '石门', '金属'}),
        ({'double', 'arched', 'palace', '朱门', '双开', '拱门', '宫门'}, {'single', 'sliding', 'screen', 'plain', '单门', '推拉', '素墙', '矮门'}),
    ]
    for grp in opposing_groups:
        hit_a = [i for i, s in enumerate(grp) if ta & s]
        hit_b = [i for i, s in enumerate(grp) if tb & s]
        if hit_a and hit_b and set(hit_a) != set(hit_b):
            return True

    overlap = len(inter) / min(len(ta), len(tb))
    return overlap < min_overlap


def _scan_policy_violations(obj: Any, path: str = '$') -> list[dict[str, Any]]:
    """递归检查是否存在非法豁免/降级字段或字样。"""
    hits: list[dict[str, Any]] = []
    if isinstance(obj, dict):
        for k, v in obj.items():
            kl = str(k).strip().lower()
            cur_path = f'{path}.{k}'
            if kl in FORBIDDEN_WAIVER_KEYS:
                hits.append({
                    'rule_id': 'policy_violation',
                    'severity': 'Sev-0',
                    'path': cur_path,
                    'value': v,
                    'message': f'非法豁免/降级字段 `{k}` 违反 shi-team-qc v4 硬红线，严禁以既定素材/L2 豁免 Sev-0 穿帮',
                })
            hits.extend(_scan_policy_violations(v, cur_path))
    elif isinstance(obj, list):
        for i, item in enumerate(obj):
            hits.extend(_scan_policy_violations(item, f'{path}[{i}]'))
    elif isinstance(obj, str):
        for pat in FORBIDDEN_WAIVER_VALUE_PATTERNS:
            if pat.search(obj):
                hits.append({
                    'rule_id': 'policy_violation',
                    'severity': 'Sev-0',
                    'path': path,
                    'value': obj,
                    'message': f'检测到非法降级/豁免表述 `{obj}`，违反 shi-team-qc v4 硬红线',
                })
                break
    return hits


def _is_position_teleport(pos_a: str, pos_b: str, shot_b: dict[str, Any]) -> bool:
    if shot_b.get('movement_shown') or shot_b.get('transition_shown'):
        return False
    na, nb = _norm_text(pos_a), _norm_text(pos_b)
    if not na or not nb or na == nb:
        return False
    a_far = any(k in na for k in FAR_POS_TOKENS)
    b_close = any(k in nb for k in CLOSE_DOOR_POS_TOKENS)
    b_far = any(k in nb for k in FAR_POS_TOKENS)
    a_close = any(k in na for k in CLOSE_DOOR_POS_TOKENS)
    if (a_far and b_close) or (a_close and b_far):
        return True
    a_left = any(k in na for k in LEFT_POS_TOKENS)
    b_right = any(k in nb for k in RIGHT_POS_TOKENS)
    a_right = any(k in na for k in RIGHT_POS_TOKENS)
    b_left = any(k in nb for k in LEFT_POS_TOKENS)
    if (a_left and b_right) or (a_right and b_left):
        return True
    return False


def diff_entity_ledger(ledger: dict[str, Any], ledger_path: str = '') -> dict[str, Any]:
    """对盲审员提交的实体状态账本做确定性 Sev-0 规则核对。"""
    policy_violations = _scan_policy_violations(ledger)
    shots = ledger.get('shots') if isinstance(ledger, dict) else None
    if not isinstance(shots, list):
        raise SystemExit('blind_review_kit diff: ledger JSON 缺少合法的 shots 列表')

    violations: list[dict[str, Any]] = []

    def _add(rule_id: str, scene_group: str, sa: dict[str, Any], sb: dict[str, Any] | None, entity: str, before: Any, after: Any, msg: str):
        violations.append({
            'rule_id': rule_id,
            'severity': 'Sev-0',
            'scene_group': scene_group,
            'shot_before': sa.get('shot_seq'),
            'shot_after': sb.get('shot_seq') if sb else sa.get('shot_seq'),
            't_before': [sa.get('t_start'), sa.get('t_end')],
            't_after': [sb.get('t_start'), sb.get('t_end')] if sb else [sa.get('t_start'), sa.get('t_end')],
            'entity': entity,
            'before': before,
            'after': after,
            'message': msg,
        })

    # 1. 单镜物理因果与动作接触检查
    for s in shots:
        sg = str(s.get('scene_group', ''))
        act = _norm_text(s.get('action_event', ''))
        target = _norm_text(s.get('action_contact_target', ''))
        if act and act not in NON_CONTACT_ACTIONS:
            is_strike = any(h in act for h in STRIKE_ACTION_HINTS)
            if target in THIN_AIR_TARGETS and (is_strike or target in ('thin air', 'empty air', 'air', 'miss', 'missed', '挥空', '空气', '打空', '未击中')):
                _add(
                    'action_contact_miss',
                    sg,
                    s,
                    None,
                    f"action:{s.get('action_event')}",
                    s.get('action_event'),
                    s.get('action_contact_target'),
                    f"Shot {s.get('shot_seq')} 动作 `{s.get('action_event')}` 物理接触目标为 `{s.get('action_contact_target')}`（挥空未接触目标）",
                )

        phys = s.get('physics_anomaly')
        if isinstance(phys, bool) and phys:
            _add('physics_anomaly', sg, s, None, 'physics', 'expected_consistent', True, f"Shot {s.get('shot_seq')} 报告物理异常")
        elif isinstance(phys, list) and phys:
            _add('physics_anomaly', sg, s, None, 'physics', 'none', phys, f"Shot {s.get('shot_seq')} 报告物理异常: {phys}")
        elif isinstance(phys, str) and not _is_empty_descriptor(phys) and _norm_text(phys) not in ('false', 'ok', 'normal', '正常'):
            _add('physics_anomaly', sg, s, None, 'physics', 'none', phys, f"Shot {s.get('shot_seq')} 物理穿模/异常: {phys}")

    # 2. 同 scene_group 相邻镜头成对实体 Diff
    pairs_checked = 0
    for i in range(len(shots) - 1):
        sa, sb = shots[i], shots[i + 1]
        sg_a = str(sa.get('scene_group', '')).strip()
        sg_b = str(sb.get('scene_group', '')).strip()
        if not sg_a or sg_a != sg_b:
            continue
        pairs_checked += 1

        # 2a. 角色脸/衣/画风/站位连续性
        chars_a = {_norm_text(c.get('role_label')): c for c in (sa.get('characters') or []) if _norm_text(c.get('role_label'))}
        chars_b = {_norm_text(c.get('role_label')): c for c in (sb.get('characters') or []) if _norm_text(c.get('role_label'))}
        for role_k, ca in chars_a.items():
            cb = chars_b.get(role_k)
            if not cb:
                continue
            rname = ca.get('role_label') or role_k
            if _descriptors_conflict(ca.get('face_traits'), cb.get('face_traits')):
                _add(
                    'character_face_change', sg_a, sa, sb, f'character:{rname}',
                    ca.get('face_traits'), cb.get('face_traits'),
                    f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 角色 `{rname}` 脸部/年龄特征突变",
                )
            if _descriptors_conflict(ca.get('costume'), cb.get('costume')):
                _add(
                    'character_costume_change', sg_a, sa, sb, f'character:{rname}',
                    ca.get('costume'), cb.get('costume'),
                    f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 角色 `{rname}` 服饰/冠饰突变",
                )
            if _descriptors_conflict(ca.get('art_style'), cb.get('art_style')):
                _add(
                    'character_style_change', sg_a, sa, sb, f'character:{rname}',
                    ca.get('art_style'), cb.get('art_style'),
                    f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 角色 `{rname}` 画风突变",
                )
            if _is_position_teleport(str(ca.get('position', '')), str(cb.get('position', '')), sb):
                _add(
                    'character_position_teleport', sg_a, sa, sb, f'character:{rname}',
                    ca.get('position'), cb.get('position'),
                    f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 角色 `{rname}` 无过渡空间瞬移",
                )

        # 2b. 车马/核心动物道具连续性与守恒
        va_list = sa.get('vehicles_animals') or []
        vb_list = sb.get('vehicles_animals') or []
        exit_shown = bool(sb.get('exit_shown', False))

        def _va_key(item: dict[str, Any]) -> str:
            t = _norm_text(item.get('type', ''))
            if any(k in t for k in ('horse', 'steed', '马')):
                return 'horse'
            if any(k in t for k in ('carriage', 'cart', 'chariot', 'wagon', 'vehicle', '车')):
                return 'carriage'
            return t or 'vehicle_animal'

        va_map: dict[str, dict[str, Any]] = {}
        for item in va_list:
            va_map[_va_key(item)] = item
        vb_map: dict[str, dict[str, Any]] = {}
        for item in vb_list:
            vb_map[_va_key(item)] = item

        # 若整体车马列表都包含单一复合实体（如 horse_carriage），也按主实体配对
        if len(va_list) == 1 and len(vb_list) == 1 and not (set(va_map) & set(vb_map)):
            pairs_va = [('vehicle_animal', va_list[0], vb_list[0])]
        else:
            pairs_va = []
            for k, item_a in va_map.items():
                if k in vb_map:
                    pairs_va.append((k, item_a, vb_map[k]))
                else:
                    cnt_a = int(item_a.get('count', 1) or 0)
                    if cnt_a > 0 and not exit_shown:
                        _add(
                            'vehicle_animal_vanished', sg_a, sa, sb, f'vehicle_animal:{k}',
                            item_a, None,
                            f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 实体 `{item_a.get('type')}` (count={cnt_a}) 无离场交代凭空消失",
                        )

        for k, item_a, item_b in pairs_va:
            cnt_a = int(item_a.get('count', 0) or 0)
            cnt_b = int(item_b.get('count', 0) or 0)
            if cnt_a > 0 and cnt_b == 0 and not exit_shown:
                _add(
                    'vehicle_animal_vanished', sg_a, sa, sb, f'vehicle_animal:{k}',
                    item_a, item_b,
                    f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 实体 `{item_a.get('type')}` 数量从 {cnt_a} 骤减为 0 且无离场画面",
                )
            elif cnt_a > 0 and cnt_b > 0:
                if _descriptors_conflict(item_a.get('color'), item_b.get('color')):
                    _add(
                        'vehicle_animal_color_change', sg_a, sa, sb, f'vehicle_animal:{k}',
                        item_a.get('color'), item_b.get('color'),
                        f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} `{k}` 颜色突变: `{item_a.get('color')}` -> `{item_b.get('color')}`",
                    )
                if _descriptors_conflict(item_a.get('roof_or_structure'), item_b.get('roof_or_structure')):
                    _add(
                        'vehicle_animal_structure_change', sg_a, sa, sb, f'vehicle_animal:{k}',
                        item_a.get('roof_or_structure'), item_b.get('roof_or_structure'),
                        f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} `{k}` 形制结构突变: `{item_a.get('roof_or_structure')}` -> `{item_b.get('roof_or_structure')}`",
                    )
                if _descriptors_conflict(item_a.get('type'), item_b.get('type')):
                    _add(
                        'vehicle_animal_type_change', sg_a, sa, sb, f'vehicle_animal:{k}',
                        item_a.get('type'), item_b.get('type'),
                        f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 车马类型突变: `{item_a.get('type')}` -> `{item_b.get('type')}`",
                    )

        # 2c. 群演/随从数量守恒
        sc_a = int(sa.get('supporting_cast_count', 0) or 0)
        sc_b = int(sb.get('supporting_cast_count', 0) or 0)
        if sc_a > 0 and sc_b < sc_a and not exit_shown:
            _add(
                'supporting_cast_vanished', sg_a, sa, sb, 'supporting_cast_count',
                sc_a, sc_b,
                f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 群演/随从人数从 {sc_a} 骤降至 {sc_b} 且未交代离场 (exit_shown=false)",
            )

        # 2d. 建筑门墙与光场结构突变
        arch_a = sa.get('architecture') or {}
        arch_b = sb.get('architecture') or {}
        if _descriptors_conflict(arch_a.get('door_type'), arch_b.get('door_type')):
            _add(
                'architecture_door_change', sg_a, sa, sb, 'architecture.door_type',
                arch_a.get('door_type'), arch_b.get('door_type'),
                f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 同场门型突变: `{arch_a.get('door_type')}` -> `{arch_b.get('door_type')}`",
            )
        if _descriptors_conflict(arch_a.get('wall_material'), arch_b.get('wall_material')):
            _add(
                'architecture_wall_change', sg_a, sa, sb, 'architecture.wall_material',
                arch_a.get('wall_material'), arch_b.get('wall_material'),
                f"Shot {sa.get('shot_seq')}->{sb.get('shot_seq')} 同场墙体材质突变: `{arch_a.get('wall_material')}` -> `{arch_b.get('wall_material')}`",
            )

    sev0_count = len(violations) + len(policy_violations)
    return {
        'tool': 'qa/blind_review_kit:diff',
        'version': 1,
        'ledger': ledger_path,
        'shots_checked': len(shots),
        'pairs_checked': pairs_checked,
        'sev0_count': sev0_count,
        'policy_violation_count': len(policy_violations),
        'gate_b_pass': sev0_count == 0,
        'policy_violations': policy_violations,
        'violations': violations,
    }


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)

    p_prep = sub.add_parser('prepare', help='生成绝对去溯源的零上下文盲审包')
    p_prep.add_argument('--video', type=Path, required=True)
    p_prep.add_argument('--audit', type=Path, help='Layer 1 continuity_audit.json（可选）')
    p_prep.add_argument('--out', type=Path, required=True)
    p_prep.add_argument('--window-sec', type=float, default=25.0)
    p_prep.add_argument('--overlap-sec', type=float, default=5.0)
    p_prep.add_argument('--cut-fps', type=float, default=5.0)

    p_diff = sub.add_parser('diff', help='对实体状态账本 JSON 执行确定性 Sev-0 成对核对')
    p_diff.add_argument('--ledger', type=Path, required=True)
    p_diff.add_argument('--out', type=Path, required=True)
    p_diff.add_argument('--fail-on-sev0', action='store_true')

    a = p.parse_args(argv)
    if a.cmd == 'prepare':
        man = prepare_blind_packet(
            video_path=a.video,
            out_dir=a.out,
            audit_path=a.audit,
            window_sec=a.window_sec,
            overlap_sec=a.overlap_sec,
            cut_fps=a.cut_fps,
        )
        print(
            f"[blind_review_kit prepare] windows={len(man['windows'])} "
            f"cuts={len(man['cuts'])} out={a.out}",
            file=sys.stderr,
        )
        return 0

    if a.cmd == 'diff':
        ledger = json.loads(a.ledger.read_text(encoding='utf-8-sig'))
        res = diff_entity_ledger(ledger, ledger_path=str(a.ledger))
        a.out.parent.mkdir(parents=True, exist_ok=True)
        a.out.write_text(json.dumps(res, ensure_ascii=False, indent=2), encoding='utf-8')
        print(
            f"[blind_review_kit diff] shots={res['shots_checked']} pairs={res['pairs_checked']} "
            f"sev0={res['sev0_count']} policy_violations={res['policy_violation_count']} "
            f"gate_b_pass={res['gate_b_pass']}",
            file=sys.stderr,
        )
        if a.fail_on_sev0 and not res['gate_b_pass']:
            return 1
        return 0

    return 2


if __name__ == '__main__':
    raise SystemExit(main())
