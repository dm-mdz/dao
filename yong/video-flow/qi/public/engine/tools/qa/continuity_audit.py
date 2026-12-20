"""Layer 1 跨镜视觉与物理连续性确定性 CV 预筛工具（qi-qa v6 / shi-team-qc v4）。

对成片或样片的全部切点（支持 --edl + --edl-offset 对齐剪辑表镜号，无 --edl 时自动视觉切点检测），
抽取前镜末 3 帧与后镜首 3 帧，结合：
  1) 本机离线 Chinese-CLIP ViT-L/14 全图与中下主体区视觉语义余弦相似度（--no-clip 可降级轻量特征）
  2) 3x3 分区 HSV/Lab 色彩直方图相关性与灰度结构/边缘相似度
  3) 本机离线 YuNet 人脸检测（前后人脸数变化 + 最大人脸框 CLIP 相似度，专抓换脸/换画风/群演骤减）
  4) 叙事镜头内部 Farneback 稠密光流能量分析（标注高动态动作镜供物理因果复核）

输出：
  - continuity_audit.json : 完整结构化报告（含每刀指标、风险分级、报警原因、所有阈值）
  - pairwise_diff.jpg     : 高危切点前后清晰帧并排大字标分对照图
  - exception_reel.mp4    : 带顶部半透明红底告警条的 30–60s 异常切点集锦（保留原音频）

用法：
    gpu_python continuity_audit.py --video sample.mp4 --edl edl.json --edl-offset 20.0 --out out_dir/
    gpu_python continuity_audit.py --merge-audits a/continuity_audit.json b/continuity_audit.json --out-reel combined.mp4
"""
from __future__ import annotations

import argparse
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

import cv2
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _media import clock, probe, require_tool  # noqa: E402

def _runtime_root() -> Path:
    rt = os.environ.get('DAO_VAR_RUNTIME_ROOT') or os.environ.get('VIDEO_WORKFLOW_RUNTIME')
    if rt:
        return Path(rt)
    try:
        tools_dir = str(Path(__file__).resolve().parents[3] / 'tools')
        if tools_dir not in sys.path:
            sys.path.insert(0, tools_dir)
        from paths import P as _P  # noqa
        return Path(_P('runtime_root'))
    except BaseException:
        return Path.home() / '.cache' / 'video-workflow-runtime'


DEFAULT_HF_HOME = str(_runtime_root() / 'gpu-tools/models/hf')
DEFAULT_CLIP_MODEL = 'OFA-Sys/chinese-clip-vit-large-patch14'
DEFAULT_YUNET_MODEL = str(_runtime_root() / 'gpu-tools/models/yunet/face_detection_yunet_2023mar.onnx')

# 信息图/原文卡/概念动画等非连续叙事类 gfx 前缀关键词
GRAPHIC_CARD_KEYWORDS = {
    'map', 'rule', 'scale', 'quote', 'hanfei', 'king', 'card', 'title',
    'chart', 'timeline', 'diagram', 'text', 'caption', 'intro', 'outro',
    'cage', 'gate', 'gater', 'ae', 'infographic', 'cover', 'endcard',
}
NARRATIVE_SERIES_RE = re.compile(r'^([a-zA-Z_]+?)(\d+[a-z]?)(?:_hold|_v\d+|_[a-z]+)?$', re.IGNORECASE)

FONT_CANDIDATES = (
    str(Path.home() / 'Library/Fonts/Noto Sans SC Bold (TrueType).otf'),
    str(Path.home() / 'Library/Fonts/STZHONGS.TTF'),
    '/System/Library/Fonts/PingFang.ttc',
    '/System/Library/Fonts/STHeiti Medium.ttc',
    '/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc',
)


def load_font(size: int):
    from PIL import ImageFont

    for fp in FONT_CANDIDATES:
        if Path(fp).exists():
            try:
                return ImageFont.truetype(fp, size)
            except Exception:
                pass
    return ImageFont.load_default()


def format_mmss(sec: float) -> str:
    sec = max(0.0, float(sec))
    m, s = divmod(sec, 60.0)
    return f'{int(m):02d}:{s:04.1f}'


def _classify_seg(seg: dict[str, Any]) -> tuple[str, str]:
    """将 EDL 段落归类为 (category, scene_key)。

    category ∈ {'host', 'narrative', 'graphic_card', 'other'}
    """
    explicit_group = seg.get('scene_group') or seg.get('scene')
    kind = str(seg.get('kind', 'shot')).strip().lower()
    if kind == 'host':
        return 'host', str(explicit_group or 'host')

    gfx_name = str(seg.get('gfx') or '').strip()
    file_stem = Path(str(seg.get('file') or '')).stem
    token = gfx_name or file_stem

    if explicit_group:
        return 'narrative', str(explicit_group)

    low = token.lower()
    if low in GRAPHIC_CARD_KEYWORDS:
        return 'graphic_card', f'card:{low}'
    for kw in GRAPHIC_CARD_KEYWORDS:
        if low.startswith(kw) and (len(low) == len(kw) or low[len(kw):].isdigit() or low[len(kw)] in '_-'):
            return 'graphic_card', f'card:{kw}'

    m = NARRATIVE_SERIES_RE.match(token)
    if m:
        prefix = m.group(1).lower().rstrip('_')
        if prefix in GRAPHIC_CARD_KEYWORDS or prefix in ('g', 'h'):
            # 如 G_scale_v1 剥掉 G_ 再判一次
            stripped = re.sub(r'^[ghb]_', '', low)
            for kw in GRAPHIC_CARD_KEYWORDS:
                if stripped.startswith(kw):
                    return 'graphic_card', f'card:{kw}'
        return 'narrative', f'series:{prefix}'

    if kind in ('shot', 'broll', 'narrative', 'flow', 'scene', 'clip'):
        return 'narrative', f'kind:{kind}'

    if gfx_name:
        return 'graphic_card', f'card:{low}'
    return 'narrative', f'kind:{kind}'


def _seg_label(idx: int, seg: dict[str, Any]) -> str:
    if seg.get('gfx'):
        return f"#{idx:02d} {seg['gfx']}"
    if seg.get('file'):
        return f"#{idx:02d} {seg.get('kind', 'shot')}:{Path(seg['file']).stem}"
    if seg.get('id'):
        return f"#{idx:02d} {seg['id']}"
    return f"#{idx:02d} {seg.get('kind', 'shot')}"


def load_cuts_from_edl(
    edl_path: Path,
    duration_s: float,
    edl_offset: float = 0.0,
) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """解析 EDL 并减去 edl_offset 映射到 [0, duration_s]，返回 (shots, cuts)。"""
    raw = json.loads(Path(edl_path).read_text(encoding='utf-8-sig'))
    segs = raw.get('segs') if isinstance(raw, dict) else raw
    if not isinstance(segs, list) or not segs:
        raise SystemExit(f'continuity_audit: 无法从 {edl_path} 解析 segs 列表')

    mapped: list[dict[str, Any]] = []
    for idx, s in enumerate(segs):
        t0 = float(s.get('t0', 0.0)) - edl_offset
        t1 = float(s.get('t1', t0)) - edl_offset
        if t1 <= 0.05 or t0 >= duration_s - 0.05:
            continue
        ct0 = max(0.0, t0)
        ct1 = min(duration_s, t1)
        if ct1 - ct0 < 0.12:
            continue
        cat, scene_key = _classify_seg(s)
        mapped.append({
            'seg_idx': idx,
            'label': _seg_label(idx, s),
            'short_name': str(s.get('gfx') or s.get('id') or s.get('kind') or f'S{idx:02d}'),
            'kind': str(s.get('kind', 'shot')),
            'category': cat,
            'scene_key': scene_key,
            't0': round(ct0, 3),
            't1': round(ct1, 3),
            'dur_s': round(ct1 - ct0, 3),
            'orig_t0': round(float(s.get('t0', 0.0)), 3),
            'orig_t1': round(float(s.get('t1', 0.0)), 3),
        })

    cuts: list[dict[str, Any]] = []
    for i in range(len(mapped) - 1):
        sa, sb = mapped[i], mapped[i + 1]
        t_cut = sb['t0']
        if t_cut <= 0.25 or t_cut >= duration_s - 0.25:
            continue
        same_scene = (
            sa['category'] == 'narrative'
            and sb['category'] == 'narrative'
            and sa['scene_key'] == sb['scene_key']
        )
        cuts.append({
            'cut_id': f'C{len(cuts) + 1:02d}',
            't_sec': round(t_cut, 3),
            'at': format_mmss(t_cut),
            'orig_t_sec': round(t_cut + edl_offset, 3),
            'shot_before': sa['label'],
            'shot_after': sb['label'],
            'shot_before_name': sa['short_name'],
            'shot_after_name': sb['short_name'],
            'shot_before_t0': sa['t0'],
            'shot_before_t1': sa['t1'],
            'shot_after_t0': sb['t0'],
            'shot_after_t1': sb['t1'],
            'same_narrative_scene': same_scene,
            'transition_type': (
                f"same_narrative:{sa['scene_key']}" if same_scene
                else f"{sa['category']}_to_{sb['category']}"
            ),
        })
    return mapped, cuts


def detect_cuts_visually(video_path: Path, fps_sample: float = 10.0) -> tuple[list[dict[str, Any]], list[dict[str, Any]]]:
    """无 EDL 时基于灰度帧差 + HSV 直方图巴氏距离自动检测切点。"""
    cap = cv2.VideoCapture(str(video_path))
    if not cap.isOpened():
        raise SystemExit(f'continuity_audit: 无法打开视频 {video_path}')
    native_fps = float(cap.get(cv2.CAP_PROP_FPS) or 30.0)
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT) or 0)
    duration_s = total_frames / native_fps if native_fps > 0 else 0.0
    step = max(1, int(round(native_fps / fps_sample)))

    times: list[float] = []
    grays: list[np.ndarray] = []
    hists: list[np.ndarray] = []
    fi = 0
    while True:
        ok, frame = cap.read()
        if not ok:
            break
        if fi % step == 0:
            sm = cv2.resize(frame, (128, 72), interpolation=cv2.INTER_AREA)
            grays.append(cv2.cvtColor(sm, cv2.COLOR_BGR2GRAY).astype(np.float32))
            hsv = cv2.cvtColor(sm, cv2.COLOR_BGR2HSV)
            hist = cv2.calcHist([hsv], [0, 1], None, [16, 8], [0, 180, 0, 256])
            cv2.normalize(hist, hist, 1.0, 0.0, cv2.NORM_L1)
            hists.append(hist.flatten())
            times.append(fi / native_fps)
        fi += 1
    cap.release()

    if len(grays) < 3:
        return [], []

    scores = []
    for i in range(len(grays) - 1):
        luma_d = float(np.abs(grays[i + 1] - grays[i]).mean()) / 255.0
        hist_d = float(cv2.compareHist(hists[i], hists[i + 1], cv2.HISTCMP_BHATTACHARYYA))
        scores.append(0.55 * luma_d + 0.45 * hist_d)

    cut_times: list[float] = []
    for i, sc in enumerate(scores):
        around = scores[max(0, i - 6):i] + scores[i + 1:i + 7]
        med = float(np.median(around)) if around else 0.0
        if sc >= 0.22 and sc >= med * 2.6 + 0.08:
            t = times[i + 1]
            if (not cut_times or t - cut_times[-1] >= 0.7) and 0.35 < t < duration_s - 0.35:
                cut_times.append(round(t, 3))

    bounds = [0.0] + cut_times + [round(duration_s, 3)]
    shots: list[dict[str, Any]] = []
    for idx in range(len(bounds) - 1):
        shots.append({
            'seg_idx': idx,
            'label': f'#{idx:02d} shot_{idx + 1:02d}',
            'short_name': f'shot_{idx + 1:02d}',
            'kind': 'shot',
            'category': 'narrative',
            'scene_key': 'auto:narrative',
            't0': bounds[idx],
            't1': bounds[idx + 1],
            'dur_s': round(bounds[idx + 1] - bounds[idx], 3),
            'orig_t0': bounds[idx],
            'orig_t1': bounds[idx + 1],
        })

    cuts: list[dict[str, Any]] = []
    for i in range(len(shots) - 1):
        sa, sb = shots[i], shots[i + 1]
        t_cut = sb['t0']
        cuts.append({
            'cut_id': f'C{i + 1:02d}',
            't_sec': round(t_cut, 3),
            'at': format_mmss(t_cut),
            'orig_t_sec': round(t_cut, 3),
            'shot_before': sa['label'],
            'shot_after': sb['label'],
            'shot_before_name': sa['short_name'],
            'shot_after_name': sb['short_name'],
            'shot_before_t0': sa['t0'],
            'shot_before_t1': sa['t1'],
            'shot_after_t0': sb['t0'],
            'shot_after_t1': sb['t1'],
            'same_narrative_scene': True,
            'transition_type': 'auto_detected_cut',
        })
    return shots, cuts


def _read_frame_at(cap: cv2.VideoCapture, t_sec: float, fps: float, total_frames: int) -> np.ndarray | None:
    fi = max(0, min(total_frames - 1, int(round(t_sec * fps))))
    cap.set(cv2.CAP_PROP_POS_FRAMES, fi)
    ok, frame = cap.read()
    return frame if ok else None


def _sample_cut_frames(
    cap: cv2.VideoCapture,
    t_cut: float,
    t_prev_start: float,
    t_next_end: float,
    fps: float,
    total_frames: int,
) -> tuple[list[np.ndarray], list[np.ndarray]]:
    """按 t_cut - {0.15, 0.35, 0.60}s 与 t_cut + {0.15, 0.35, 0.60}s 抽前/后各 3 帧（短镜自动 clamp）。"""
    prev_span = max(0.10, t_cut - t_prev_start)
    next_span = max(0.10, t_next_end - t_cut)

    if prev_span >= 0.72:
        prev_ts = [t_cut - 0.15, t_cut - 0.35, t_cut - 0.60]
    else:
        lo = t_prev_start + min(0.08, prev_span * 0.15)
        hi = t_cut - min(0.08, prev_span * 0.15)
        prev_ts = [hi, 0.5 * (lo + hi), lo]

    if next_span >= 0.72:
        next_ts = [t_cut + 0.15, t_cut + 0.35, t_cut + 0.60]
    else:
        lo = t_cut + min(0.08, next_span * 0.15)
        hi = t_next_end - min(0.08, next_span * 0.15)
        next_ts = [lo, 0.5 * (lo + hi), hi]

    before = [f for t in prev_ts if (f := _read_frame_at(cap, t, fps, total_frames)) is not None]
    after = [f for t in next_ts if (f := _read_frame_at(cap, t, fps, total_frames)) is not None]
    return before, after


def crop_body_roi(frame_bgr: np.ndarray) -> np.ndarray:
    """中下主体区 [15%:85%, 10%:90%]，兼顾剔除最底字幕带与顶边空天。"""
    h, w = frame_bgr.shape[:2]
    y0, y1 = int(h * 0.15), max(int(h * 0.85), int(h * 0.15) + 8)
    x0, x1 = int(w * 0.10), max(int(w * 0.90), int(w * 0.10) + 8)
    return frame_bgr[y0:y1, x0:x1]


def crop_local_halves(frame_bgr: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """切分中下主体区的左半/右半窗，捕捉“背景一致但局部车马/人物突变或凭空出现”的穿帮。"""
    h, w = frame_bgr.shape[:2]
    y0, y1 = int(h * 0.15), max(int(h * 0.85), int(h * 0.15) + 8)
    left = frame_bgr[y0:y1, int(w * 0.04):max(int(w * 0.54), int(w * 0.04) + 8)]
    right = frame_bgr[y0:y1, int(w * 0.46):max(int(w * 0.96), int(w * 0.46) + 8)]
    return left, right


class VisualEncoder:
    """离线 Chinese-CLIP ViT-L/14 编码器，支持 --no-clip 退化为轻量特征。"""

    def __init__(self, use_clip: bool, hf_home: str, model_id: str):
        self.use_clip = use_clip
        self.backend = 'lightweight_proxy'
        self.device = 'cpu'
        self._model = None
        self._proc = None
        self._torch = None

        if use_clip:
            os.environ['HF_HOME'] = hf_home
            os.environ['HF_HUB_OFFLINE'] = '1'
            os.environ['TRANSFORMERS_OFFLINE'] = '1'
            import torch
            from transformers import ChineseCLIPModel, ChineseCLIPProcessor

            self._torch = torch
            self.device = 'mps' if torch.backends.mps.is_available() else 'cpu'
            self._proc = ChineseCLIPProcessor.from_pretrained(model_id, local_files_only=True)
            self._model = ChineseCLIPModel.from_pretrained(model_id, local_files_only=True)
            self._model.to(self.device)
            self._model.eval()
            self.backend = f'{model_id} ({self.device})'

    @staticmethod
    def _lightweight_embed(frame_bgr: np.ndarray) -> np.ndarray:
        """轻量特征代理：4x4 网格 Lab 色彩矩 + 方向梯度直方图，L2 归一化。"""
        sm = cv2.resize(frame_bgr, (96, 54), interpolation=cv2.INTER_AREA)
        lab = cv2.cvtColor(sm, cv2.COLOR_BGR2LAB).astype(np.float32) / 255.0
        gray = cv2.cvtColor(sm, cv2.COLOR_BGR2GRAY).astype(np.float32) / 255.0
        gx = cv2.Sobel(gray, cv2.CV_32F, 1, 0, ksize=3)
        gy = cv2.Sobel(gray, cv2.CV_32F, 0, 1, ksize=3)
        mag = np.hypot(gx, gy)
        ang = (np.arctan2(gy, gx) + math.pi) / (2.0 * math.pi)  # 0..1

        feats: list[np.ndarray] = []
        gh, gw = sm.shape[0] // 3, sm.shape[1] // 4
        for r in range(3):
            for c in range(4):
                patch_lab = lab[r * gh:(r + 1) * gh, c * gw:(c + 1) * gw]
                patch_mag = mag[r * gh:(r + 1) * gh, c * gw:(c + 1) * gw]
                patch_ang = ang[r * gh:(r + 1) * gh, c * gw:(c + 1) * gw]
                mean_std = np.concatenate([patch_lab.mean(axis=(0, 1)), patch_lab.std(axis=(0, 1))])
                hist_g, _ = np.histogram(patch_ang, bins=8, range=(0.0, 1.0), weights=patch_mag)
                hist_g = hist_g.astype(np.float32) / (float(hist_g.sum()) + 1e-6)
                feats.append(mean_std * 1.4)
                feats.append(hist_g * 0.8)
        vec = np.concatenate(feats).astype(np.float32)
        norm = float(np.linalg.norm(vec))
        return vec / (norm + 1e-8)

    def encode_batch(self, frames_bgr: list[np.ndarray]) -> np.ndarray:
        if not frames_bgr:
            return np.zeros((0, 1), dtype=np.float32)
        if not self.use_clip:
            return np.stack([self._lightweight_embed(f) for f in frames_bgr], axis=0)

        from PIL import Image

        pil_imgs = [Image.fromarray(cv2.cvtColor(f, cv2.COLOR_BGR2RGB)) for f in frames_bgr]
        inputs = self._proc(images=pil_imgs, return_tensors='pt')
        inputs = {k: v.to(self.device) for k, v in inputs.items()}
        with self._torch.no_grad():
            out = self._model.get_image_features(**inputs)
            if isinstance(out, self._torch.Tensor):
                feat = out
            elif hasattr(out, 'image_embeds') and out.image_embeds is not None:
                feat = out.image_embeds
            elif hasattr(out, 'pooler_output') and out.pooler_output is not None:
                feat = out.pooler_output
            else:
                feat = out[0]
            feat = feat.float()
            feat = feat / (feat.norm(dim=-1, keepdim=True) + 1e-8)
            return feat.cpu().numpy()

    def mean_cosine(self, frames_a: list[np.ndarray], frames_b: list[np.ndarray]) -> float:
        if not frames_a or not frames_b:
            return 1.0
        ea = self.encode_batch(frames_a).mean(axis=0)
        eb = self.encode_batch(frames_b).mean(axis=0)
        ea = ea / (float(np.linalg.norm(ea)) + 1e-8)
        eb = eb / (float(np.linalg.norm(eb)) + 1e-8)
        return float(np.clip(np.dot(ea, eb), -1.0, 1.0))


class FaceAnalyzer:
    """离线 YuNet 人脸检测器。"""

    def __init__(self, model_path: str, score_thr: float = 0.72):
        self.model_path = model_path
        self.score_thr = score_thr
        self._det = None
        self._size = (640, 360)
        if Path(model_path).exists() and hasattr(cv2, 'FaceDetectorYN'):
            self._det = cv2.FaceDetectorYN.create(
                str(model_path), '', self._size, score_threshold=score_thr, nms_threshold=0.3
            )

    def detect_in_frame(self, frame_bgr: np.ndarray) -> list[dict[str, Any]]:
        if self._det is None:
            return []
        h0, w0 = frame_bgr.shape[:2]
        dw, dh = self._size
        sm = cv2.resize(frame_bgr, (dw, dh), interpolation=cv2.INTER_AREA)
        self._det.setInputSize((dw, dh))
        _, faces = self._det.detect(sm)
        if faces is None or len(faces) == 0:
            return []
        sx, sy = w0 / dw, h0 / dh
        out: list[dict[str, Any]] = []
        for row in faces:
            x, y, w, h = float(row[0] * sx), float(row[1] * sy), float(row[2] * sx), float(row[3] * sy)
            score = float(row[14]) if len(row) > 14 else float(row[-1])
            # 过滤极小噪点与最底字幕区误检
            if w < max(24, w0 * 0.016) or h < max(24, h0 * 0.024):
                continue
            if (y + h * 0.5) > h0 * 0.86:
                continue
            out.append({
                'bbox': [
                    max(0, int(round(x))),
                    max(0, int(round(y))),
                    min(w0, int(round(x + w))),
                    min(h0, int(round(y + h))),
                ],
                'area': max(1.0, w * h),
                'score': score,
            })
        out.sort(key=lambda d: d['area'] * d['score'], reverse=True)
        return out

    @staticmethod
    def crop_face_with_context(frame_bgr: np.ndarray, bbox: list[int], pad: float = 0.30) -> np.ndarray:
        """外扩 30% 保留发饰/冠帽/衣领与画风笔触上下文。"""
        h0, w0 = frame_bgr.shape[:2]
        x0, y0, x1, y1 = bbox
        bw, bh = max(1, x1 - x0), max(1, y1 - y0)
        px, py = int(bw * pad), int(bh * pad)
        nx0, ny0 = max(0, x0 - px), max(0, y0 - int(py * 1.25))
        nx1, ny1 = min(w0, x1 + px), min(h0, y1 + py)
        return frame_bgr[ny0:ny1, nx0:nx1]

    def analyze_side(self, frames_bgr: list[np.ndarray]) -> tuple[int, list[np.ndarray], list[int] | None]:
        """对单侧 3 帧统计人脸数并收集最大人脸裁剪图，返回 (face_count, face_crops, rep_bbox)。"""
        counts: list[int] = []
        crops: list[np.ndarray] = []
        rep_bbox: list[int] | None = None
        for idx, f in enumerate(frames_bgr):
            dets = self.detect_in_frame(f)
            counts.append(len(dets))
            if dets:
                crops.append(self.crop_face_with_context(f, dets[0]['bbox']))
                if idx == 0 or rep_bbox is None:
                    rep_bbox = dets[0]['bbox']
        face_count = max(counts) if counts else 0
        return face_count, crops, rep_bbox


def compute_grid_color_and_struct(frames_a: list[np.ndarray], frames_b: list[np.ndarray]) -> tuple[float, float, float]:
    """计算 3x3 分区 HSV/Lab 色彩相关性 (均值 color_corr, 次低网格局部色变 color_corr_p20) 与结构相似度。"""
    def _prep(frame_bgr: np.ndarray) -> np.ndarray:
        h = frame_bgr.shape[0]
        # 裁去底部 15% 字幕区
        roi = frame_bgr[:int(h * 0.85), :]
        return cv2.resize(roi, (300, 150), interpolation=cv2.INTER_AREA)

    def _color_hists(img: np.ndarray) -> list[np.ndarray]:
        hsv = cv2.cvtColor(img, cv2.COLOR_BGR2HSV)
        lab = cv2.cvtColor(img, cv2.COLOR_BGR2LAB)
        gh, gw = img.shape[0] // 3, img.shape[1] // 3
        hs = []
        for r in range(3):
            for c in range(3):
                ph = hsv[r * gh:(r + 1) * gh, c * gw:(c + 1) * gw]
                pl = lab[r * gh:(r + 1) * gh, c * gw:(c + 1) * gw]
                h1 = cv2.calcHist([ph], [0, 1], None, [12, 6], [0, 180, 0, 256]).flatten()
                h2 = cv2.calcHist([pl], [1, 2], None, [8, 8], [0, 256, 0, 256]).flatten()
                vec = np.concatenate([h1, h2]).astype(np.float32)
                vec /= (float(vec.sum()) + 1e-6)
                hs.append(vec)
        return hs

    def _ssim_and_edge(img_a: np.ndarray, img_b: np.ndarray) -> float:
        ga = cv2.cvtColor(img_a, cv2.COLOR_BGR2GRAY).astype(np.float32) / 255.0
        gb = cv2.cvtColor(img_b, cv2.COLOR_BGR2GRAY).astype(np.float32) / 255.0
        c1, c2 = 0.01 ** 2, 0.03 ** 2
        mu_a = cv2.GaussianBlur(ga, (7, 7), 1.5)
        mu_b = cv2.GaussianBlur(gb, (7, 7), 1.5)
        sig_a2 = np.maximum(0.0, cv2.GaussianBlur(ga * ga, (7, 7), 1.5) - mu_a * mu_a)
        sig_b2 = np.maximum(0.0, cv2.GaussianBlur(gb * gb, (7, 7), 1.5) - mu_b * mu_b)
        sig_ab = cv2.GaussianBlur(ga * gb, (7, 7), 1.5) - mu_a * mu_b
        ssim_map = ((2 * mu_a * mu_b + c1) * (2 * sig_ab + c2)) / (
            (mu_a ** 2 + mu_b ** 2 + c1) * (sig_a2 + sig_b2 + c2) + 1e-8
        )
        ssim_val = float(np.clip(ssim_map.mean(), 0.0, 1.0))

        # 边缘梯度幅值相关性
        ea = np.hypot(cv2.Sobel(ga, cv2.CV_32F, 1, 0, ksize=3), cv2.Sobel(ga, cv2.CV_32F, 0, 1, ksize=3))
        eb = np.hypot(cv2.Sobel(gb, cv2.CV_32F, 1, 0, ksize=3), cv2.Sobel(gb, cv2.CV_32F, 0, 1, ksize=3))
        ea = cv2.GaussianBlur(ea, (5, 5), 1.0).flatten()
        eb = cv2.GaussianBlur(eb, (5, 5), 1.0).flatten()
        edge_cos = float(np.dot(ea, eb) / (np.linalg.norm(ea) * np.linalg.norm(eb) + 1e-8))
        return float(np.clip(0.55 * ssim_val + 0.45 * edge_cos, 0.0, 1.0))

    pa = [_prep(f) for f in frames_a]
    pb = [_prep(f) for f in frames_b]
    if not pa or not pb:
        return 1.0, 1.0, 1.0

    # 对前 3 帧均值直方图 vs 后 3 帧均值直方图计算 3x3 相关性
    ha_list = [_color_hists(img) for img in pa]
    hb_list = [_color_hists(img) for img in pb]
    corrs = []
    for cell in range(9):
        va = np.mean([h[cell] for h in ha_list], axis=0).astype(np.float32)
        vb = np.mean([h[cell] for h in hb_list], axis=0).astype(np.float32)
        corrs.append(float(cv2.compareHist(va, vb, cv2.HISTCMP_CORREL)))
    corrs_sorted = sorted(corrs)
    color_corr = float(np.clip(np.mean(corrs), -1.0, 1.0))
    color_corr_local = float(np.clip(corrs_sorted[1], -1.0, 1.0))  # 次低网格，稳健抓局部色变

    # 取最接近切点的代表帧与均值对比
    struct_vals = [_ssim_and_edge(pa[0], pb[0])]
    if len(pa) > 1 and len(pb) > 1:
        struct_vals.append(_ssim_and_edge(pa[1], pb[1]))
    struct_proxy = float(np.mean(struct_vals))
    return color_corr, color_corr_local, struct_proxy


def analyze_intra_shot_motion(
    cap: cv2.VideoCapture,
    shot: dict[str, Any],
    fps: float,
    total_frames: int,
    motion_energy_thr: float,
) -> dict[str, Any]:
    """用 Farneback 稠密光流检测单个叙事镜头内部的动作能量与局部动作爆发。"""
    t0, t1 = float(shot['t0']), float(shot['t1'])
    dur = max(0.0, t1 - t0)
    if dur < 0.35 or shot.get('category') != 'narrative':
        return {
            'mean_flow': 0.0,
            'p95_flow': 0.0,
            'max_p95_flow': 0.0,
            'flow_burst_ratio': 1.0,
            'peak_flow_t': round(0.5 * (t0 + t1), 3),
            'high_motion_action': False,
        }

    n_samples = min(12, max(5, int(round(dur * 3.5))))
    ts = np.linspace(t0 + 0.12, max(t0 + 0.15, t1 - 0.12), n_samples)
    grays: list[tuple[float, np.ndarray]] = []
    for t in ts:
        fr = _read_frame_at(cap, float(t), fps, total_frames)
        if fr is not None:
            h = fr.shape[0]
            roi = fr[:int(h * 0.85), :]
            sm = cv2.resize(roi, (256, 128), interpolation=cv2.INTER_AREA)
            grays.append((float(t), cv2.cvtColor(sm, cv2.COLOR_BGR2GRAY)))

    if len(grays) < 2:
        return {
            'mean_flow': 0.0,
            'p95_flow': 0.0,
            'max_p95_flow': 0.0,
            'flow_burst_ratio': 1.0,
            'peak_flow_t': round(0.5 * (t0 + t1), 3),
            'high_motion_action': False,
        }

    mean_list, p95_list, med_list = [], [], []
    peak_val, peak_t = -1.0, grays[0][0]
    for i in range(len(grays) - 1):
        t_cur, g1 = grays[i]
        t_nxt, g2 = grays[i + 1]
        flow = cv2.calcOpticalFlowFarneback(g1, g2, None, 0.5, 2, 13, 2, 5, 1.1, 0)
        mag = np.hypot(flow[..., 0], flow[..., 1])
        dt = max(0.05, t_nxt - t_cur)
        # 归一化为每 0.25s 位移像素能量，消除采样步长影响
        norm_mag = mag * (0.25 / dt)
        m_val = float(norm_mag.mean())
        p95 = float(np.percentile(norm_mag, 95))
        med = float(np.median(norm_mag))
        mean_list.append(m_val)
        p95_list.append(p95)
        med_list.append(med)
        if p95 > peak_val:
            peak_val = p95
            peak_t = 0.5 * (t_cur + t_nxt)

    mean_flow = float(np.mean(mean_list))
    p95_flow = float(np.mean(p95_list))
    max_p95 = float(np.max(p95_list))
    med_flow = float(np.mean(med_list))
    burst_ratio = float(max_p95 / (med_flow + 0.15))

    high_motion = bool(
        (max_p95 >= motion_energy_thr and burst_ratio >= 4.2)
        or (max_p95 >= motion_energy_thr * 2.0)
    )
    return {
        'mean_flow': round(mean_flow, 3),
        'p95_flow': round(p95_flow, 3),
        'max_p95_flow': round(max_p95, 3),
        'flow_burst_ratio': round(burst_ratio, 2),
        'peak_flow_t': round(peak_t, 3),
        'high_motion_action': high_motion,
    }


def render_pairwise_diff(
    cuts: list[dict[str, Any]],
    thumbs: dict[str, tuple[np.ndarray, np.ndarray, list[int] | None, list[int] | None]],
    out_path: Path,
    cell_w: int = 560,
) -> Path:
    """将高危切点（无高危则取最低相似度前 4 刀）生成上下排列的大字并排对照图。"""
    from PIL import Image, ImageDraw

    flagged = [c for c in cuts if c['risk_level'] in ('sev0_candidate', 'high_risk')]
    banner_note = ''
    if not flagged:
        nar = [c for c in cuts if c['same_narrative_scene']] or cuts
        flagged = sorted(nar, key=lambda c: c['clip_sim_body'])[:4]
        banner_note = 'NO HIGH-RISK CUTS — TOP LOWEST-SIMILARITY PAIRS SHOWN'

    font_hdr = load_font(20)
    font_sub = load_font(16)
    font_banner = load_font(22)

    rows_img: list[Image.Image] = []
    for c in flagged:
        pair = thumbs.get(c['cut_id'])
        if not pair:
            continue
        fa_bgr, fb_bgr, bbox_a, bbox_b = pair
        h0, w0 = fa_bgr.shape[:2]
        cell_h = int(round(cell_w * h0 / w0))

        def _prep_pil(bgr: np.ndarray, bbox: list[int] | None, box_col: tuple[int, int, int]) -> Image.Image:
            rgb = cv2.cvtColor(cv2.resize(bgr, (cell_w, cell_h), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2RGB)
            im = Image.fromarray(rgb)
            if bbox:
                sx, sy = cell_w / w0, cell_h / h0
                dr = ImageDraw.Draw(im)
                dr.rectangle(
                    (bbox[0] * sx, bbox[1] * sy, bbox[2] * sx, bbox[3] * sy),
                    outline=box_col,
                    width=3,
                )
            return im

        ia = _prep_pil(fa_bgr, bbox_a, (60, 235, 110))
        ib = _prep_pil(fb_bgr, bbox_b, (255, 75, 75))

        hdr_h = 64
        gap = 14
        row_w = cell_w * 2 + gap + 24
        row_h = cell_h + hdr_h + 14
        is_sev0 = c['risk_level'] == 'sev0_candidate'
        is_hi = c['risk_level'] in ('sev0_candidate', 'high_risk')
        bg = (128, 22, 24) if is_sev0 else ((135, 78, 18) if is_hi else (36, 38, 44))
        row = Image.new('RGB', (row_w, row_h), bg)
        row.paste(ia, (12, hdr_h))
        row.paste(ib, (12 + cell_w + gap, hdr_h))

        d = ImageDraw.Draw(row)
        tag = 'SEV-0 CANDIDATE' if is_sev0 else ('HIGH RISK' if is_hi else 'NORMAL')
        font_sub = load_font(14)
        face_str = f"{c['face_clip_sim']:.2f}" if c['face_clip_sim'] is not None else 'N/A'
        reason_txt = ', '.join(c['reasons']) if c['reasons'] else 'ok'
        if len(reason_txt) > 58:
            reason_txt = reason_txt[:55] + '...'
        line1 = f"[{tag}] {c['cut_id']} @ {c['at']}  |  {c['shot_before']}  ->  {c['shot_after']}"
        line2 = (
            f"body={c['clip_sim_body']:.3f} local={c.get('clip_sim_local_min', 1.0):.3f} "
            f"full={c['clip_sim_full']:.3f} face={face_str}({c['face_before']}->{c['face_after']}) "
            f"col={c['color_corr']:.2f} str={c['struct_ssim_proxy']:.2f} | {reason_txt}"
        )
        d.text((14, 7), line1, fill=(255, 248, 220), font=font_hdr)
        d.text((14, 37), line2, fill=(245, 225, 195), font=font_sub)

        # 左/右标签角标
        d.rectangle((12, hdr_h, 132, hdr_h + 26), fill=(20, 95, 45))
        d.text((18, hdr_h + 4), 'BEFORE (-0.15s)', fill=(255, 255, 255), font=load_font(13))
        d.rectangle((12 + cell_w + gap, hdr_h, 132 + cell_w + gap, hdr_h + 26), fill=(165, 30, 30))
        d.text((18 + cell_w + gap, hdr_h + 4), 'AFTER (+0.15s)', fill=(255, 255, 255), font=load_font(13))

        if is_hi:
            d.rectangle((0, 0, row_w - 1, row_h - 1), outline=(255, 80, 65), width=4)
        rows_img.append(row)

    if not rows_img:
        canvas = Image.new('RGB', (900, 120), (24, 24, 28))
        ImageDraw.Draw(canvas).text((24, 44), 'No cuts detected in video.', fill=(220, 220, 220), font=font_banner)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        canvas.save(out_path, quality=90)
        return out_path

    top_h = 44 if banner_note else 12
    pad = 12
    W = max(r.width for r in rows_img) + pad * 2
    H = top_h + sum(r.height + pad for r in rows_img) + pad
    canvas = Image.new('RGB', (W, H), (16, 16, 20))
    if banner_note:
        ImageDraw.Draw(canvas).text((pad + 6, 10), banner_note, fill=(170, 230, 180), font=font_banner)
    y = top_h
    for r in rows_img:
        canvas.paste(r, (pad, y))
        y += r.height + pad
    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(out_path, quality=90)
    return out_path


def _video_has_audio(video_path: Path) -> bool:
    try:
        info = probe(video_path)
        return any(s.get('codec_type') == 'audio' for s in info.get('streams', []))
    except Exception:
        return False


def _render_alert_bar_png(width: int, height: int, text_top: str, text_bot: str, out_png: Path) -> None:
    """用 Pillow 预渲染顶部半透明红底告警条 PNG（支持中文字体，规避 ffmpeg drawtext 兼容性问题）。"""
    from PIL import Image, ImageDraw

    bar_h = max(72, int(round(height * 0.088)))
    img = Image.new('RGBA', (width, bar_h), (180, 20, 24, 212))
    d = ImageDraw.Draw(img)
    d.rectangle((0, bar_h - 4, width, bar_h), fill=(255, 220, 70, 240))
    f1 = load_font(max(18, int(round(bar_h * 0.34))))
    f2 = load_font(max(14, int(round(bar_h * 0.25))))
    d.text((22, int(bar_h * 0.10)), text_top, fill=(255, 255, 255, 255), font=f1)
    d.text((22, int(bar_h * 0.54)), text_bot, fill=(255, 236, 175, 255), font=f2)
    img.save(out_png)


def build_exception_reel(
    entries: list[dict[str, Any]],
    out_mp4: Path,
    max_reel_sec: float = 55.0,
    pre_sec: float = 2.2,
    post_sec: float = 2.3,
) -> dict[str, Any]:
    """将若干高危切点（可来自单个或多个视频）切片叠加告警条并无缝拼成 exception_reel.mp4。

    每个 entry 需含: video, duration_s, width, height, cut (audit cut dict), 可选 source_tag。
    """
    if not entries:
        return {'created': False, 'clip_count': 0, 'duration_s': 0.0, 'path': None}

    ffmpeg = require_tool('ffmpeg')
    # 估算每个切片时长并控制在 max_reel_sec 内
    clip_dur_est = pre_sec + post_sec
    max_clips = max(1, int(max_reel_sec // clip_dur_est))
    selected = list(entries)
    if len(selected) > max_clips:
        # 优先保留 sev0_candidate，按 clip_sim_body 升序取最严重的前 max_clips 个，再按原顺序排
        ranked = sorted(
            enumerate(selected),
            key=lambda kv: (0 if kv[1]['cut']['risk_level'] == 'sev0_candidate' else 1, kv[1]['cut']['clip_sim_body']),
        )[:max_clips]
        selected = [selected[i] for i in sorted(k for k, _ in ranked)]

    # 统一输出分辨率与帧率（以首个视频为准，防止跨源拼接出错）
    target_w = int(selected[0]['width'])
    target_h = int(selected[0]['height'])
    has_any_audio = any(_video_has_audio(Path(e['video'])) for e in selected)

    tmp_dir = Path(tempfile.mkdtemp(prefix='exc_reel_'))
    try:
        seg_files: list[Path] = []
        total_dur = 0.0
        for idx, item in enumerate(selected, start=1):
            vpath = Path(item['video'])
            dur_v = float(item['duration_s'])
            c = item['cut']
            t_cut = float(c['t_sec'])
            s0 = max(0.0, t_cut - pre_sec)
            s1 = min(dur_v, t_cut + post_sec)
            seg_len = max(0.5, s1 - s0)

            src_tag = f"[{item['source_tag']}] " if item.get('source_tag') else ''
            face_s = f"face={c['face_clip_sim']:.2f}" if c.get('face_clip_sim') is not None else f"faces={c['face_before']}->{c['face_after']}"
            top_txt = (
                f"ALERT #{c['cut_id']} {src_tag}@ {c['at']}  |  "
                f"{c['shot_before_name']} -> {c['shot_after_name']}  |  "
                f"clip_body={c['clip_sim_body']:.2f}  {face_s}"
            )
            bot_txt = (
                f"clip_full={c['clip_sim_full']:.2f}  color={c['color_corr']:.2f}  "
                f"struct={c['struct_ssim_proxy']:.2f}  |  "
                f"{' + '.join(c.get('reasons', [])) or c['risk_level']}"
            )
            bar_png = tmp_dir / f'bar_{idx:02d}.png'
            _render_alert_bar_png(target_w, target_h, top_txt, bot_txt, bar_png)

            seg_mp4 = tmp_dir / f'seg_{idx:02d}.mp4'
            has_aud = _video_has_audio(vpath)
            vfilter = (
                f"[0:v]scale={target_w}:{target_h}:force_original_aspect_ratio=decrease,"
                f"pad={target_w}:{target_h}:(ow-iw)/2:(oh-ih)/2,fps=30,format=yuv420p[base];"
                f"[base][1:v]overlay=0:0:shortest=1[vout]"
            )
            cmd = [
                ffmpeg, '-y', '-v', 'error',
                '-ss', f'{s0:.3f}', '-t', f'{seg_len:.3f}', '-i', str(vpath),
                '-loop', '1', '-t', f'{seg_len:.3f}', '-i', str(bar_png),
            ]
            if has_any_audio and not has_aud:
                cmd += ['-f', 'lavfi', '-t', f'{seg_len:.3f}', '-i', 'anullsrc=channel_layout=stereo:sample_rate=48000']
                cmd += ['-filter_complex', vfilter, '-map', '[vout]', '-map', '2:a:0']
            elif has_any_audio and has_aud:
                cmd += ['-filter_complex', vfilter, '-map', '[vout]', '-map', '0:a:0']
            else:
                cmd += ['-filter_complex', vfilter, '-map', '[vout]', '-an']

            cmd += [
                '-c:v', 'libx264', '-preset', 'fast', '-crf', '18', '-pix_fmt', 'yuv420p',
                '-r', '30',
            ]
            if has_any_audio:
                cmd += ['-c:a', 'aac', '-b:a', '192k', '-ar', '48000', '-ac', '2', '-shortest']
            cmd += [str(seg_mp4)]
            subprocess.run(cmd, check=True)
            seg_files.append(seg_mp4)
            total_dur += seg_len

        concat_txt = tmp_dir / 'concat.txt'
        concat_txt.write_text(
            '\n'.join(f"file '{p.as_posix()}'" for p in seg_files) + '\n',
            encoding='utf-8',
        )
        out_mp4.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                ffmpeg, '-y', '-v', 'error', '-f', 'concat', '-safe', '0',
                '-i', str(concat_txt),
                '-c', 'copy', '-movflags', '+faststart',
                str(out_mp4),
            ],
            check=True,
        )
        return {
            'created': True,
            'clip_count': len(seg_files),
            'duration_s': round(total_dur, 2),
            'path': str(out_mp4),
        }
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


def run_continuity_audit(
    video_path: Path,
    out_dir: Path,
    edl_path: Path | None = None,
    edl_offset: float = 0.0,
    use_clip: bool = True,
    max_reel_sec: float = 55.0,
    hf_home: str = DEFAULT_HF_HOME,
    clip_model: str = DEFAULT_CLIP_MODEL,
    yunet_model: str = DEFAULT_YUNET_MODEL,
    clip_full_thr: float = 0.80,
    clip_body_thr: float = 0.78,
    clip_local_thr: float = 0.76,
    face_clip_thr: float = 0.78,
    color_corr_thr: float = 0.55,
    struct_thr: float = 0.45,
    motion_energy_thr: float = 4.8,
) -> dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    cap = cv2.VideoCapture(str(video_path))
    if not cap.isOpened():
        raise SystemExit(f'continuity_audit: 无法打开视频 {video_path}')

    fps = float(cap.get(cv2.CAP_PROP_FPS) or 30.0)
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT) or 0)
    width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH) or 1920)
    height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT) or 1080)
    duration_s = total_frames / fps if fps > 0 else 0.0

    if edl_path is not None:
        shots, cuts = load_cuts_from_edl(edl_path, duration_s, edl_offset=edl_offset)
    else:
        shots, cuts = detect_cuts_visually(video_path)

    # 1. 镜内光流动作分析
    shot_motion_by_name: dict[str, dict[str, Any]] = {}
    high_motion_shots: list[dict[str, Any]] = []
    for sh in shots:
        mot = analyze_intra_shot_motion(cap, sh, fps, total_frames, motion_energy_thr)
        sh['intra_motion_anomaly'] = mot
        shot_motion_by_name[sh['label']] = mot
        if mot['high_motion_action']:
            high_motion_shots.append({
                'shot': sh['label'],
                'short_name': sh['short_name'],
                't0': sh['t0'],
                't1': sh['t1'],
                **mot,
            })

    # 2. 初始化视觉编码器与 YuNet 人脸检测器
    encoder = VisualEncoder(use_clip=use_clip, hf_home=hf_home, model_id=clip_model)
    face_analyzer = FaceAnalyzer(model_path=yunet_model)

    # 3. 逐切点计算跨镜连续性指标与风险评级
    thumbs: dict[str, tuple[np.ndarray, np.ndarray, list[int] | None, list[int] | None]] = {}
    for c in cuts:
        fa, fb = _sample_cut_frames(
            cap,
            t_cut=c['t_sec'],
            t_prev_start=c['shot_before_t0'],
            t_next_end=c['shot_after_t1'],
            fps=fps,
            total_frames=total_frames,
        )
        if not fa or not fb:
            c.update({
                'clip_sim_full': 1.0,
                'clip_sim_body': 1.0,
                'color_corr': 1.0,
                'struct_ssim_proxy': 1.0,
                'face_before': 0,
                'face_after': 0,
                'face_clip_sim': None,
                'intra_motion_before': shot_motion_by_name.get(c['shot_before'], {}),
                'intra_motion_after': shot_motion_by_name.get(c['shot_after'], {}),
                'risk_level': 'normal',
                'reasons': [],
            })
            continue

        sim_full = encoder.mean_cosine(fa, fb)
        sim_body = encoder.mean_cosine([crop_body_roi(x) for x in fa], [crop_body_roi(x) for x in fb])
        ha_l, ha_r = zip(*(crop_local_halves(x) for x in fa))
        hb_l, hb_r = zip(*(crop_local_halves(x) for x in fb))
        sim_left = encoder.mean_cosine(list(ha_l), list(hb_l))
        sim_right = encoder.mean_cosine(list(ha_r), list(hb_r))
        sim_local_min = min(sim_left, sim_right)
        color_corr, color_corr_local, struct_proxy = compute_grid_color_and_struct(fa, fb)

        face_b, crops_b, bbox_b = face_analyzer.analyze_side(fa)
        face_a, crops_a, bbox_a = face_analyzer.analyze_side(fb)
        face_sim: float | None = None
        if crops_b and crops_a:
            face_sim = round(encoder.mean_cosine(crops_b, crops_a), 4)

        mot_b = shot_motion_by_name.get(c['shot_before'], {})
        mot_a = shot_motion_by_name.get(c['shot_after'], {})

        reasons: list[str] = []
        strong_hits = 0
        if c['same_narrative_scene']:
            if sim_body < clip_body_thr:
                reasons.append(f'clip_body<{clip_body_thr:.2f}({sim_body:.3f})')
                strong_hits += 1
            if sim_full < clip_full_thr:
                reasons.append(f'clip_full<{clip_full_thr:.2f}({sim_full:.3f})')
                strong_hits += 1
            if sim_local_min < clip_local_thr:
                reasons.append(f'clip_local<{clip_local_thr:.2f}({sim_local_min:.3f})')
                strong_hits += 1
            if face_sim is not None and face_sim < face_clip_thr:
                reasons.append(f'face_shift<{face_clip_thr:.2f}({face_sim:.3f})')
                strong_hits += 1
            if color_corr < color_corr_thr:
                reasons.append(f'color_corr<{color_corr_thr:.2f}({color_corr:.2f})')
                strong_hits += 1
            if color_corr_local < 0.35 and struct_proxy < 0.52:
                reasons.append(f'local_color_shift({color_corr_local:.2f})')
            if struct_proxy < struct_thr and sim_body < (clip_body_thr + 0.04):
                reasons.append(f'struct_break<{struct_thr:.2f}({struct_proxy:.2f})')
            if face_b >= 2 and face_a < face_b and (
                sim_body < (clip_body_thr + 0.08) or struct_proxy < (struct_thr + 0.14)
            ):
                reasons.append(f'cast_drop({face_b}->{face_a})')
                strong_hits += 1
            if mot_b.get('high_motion_action') and (
                sim_body < 0.85 or sim_local_min < 0.82 or struct_proxy < 0.48
            ):
                reasons.append('high_motion_action_cut')

            if strong_hits >= 1:
                risk = 'sev0_candidate'
            elif reasons:
                risk = 'high_risk'
            else:
                risk = 'normal'
        else:
            risk = 'cross_type_transition'

        c.update({
            'clip_sim_full': round(sim_full, 4),
            'clip_sim_body': round(sim_body, 4),
            'clip_sim_local_min': round(sim_local_min, 4),
            'color_corr': round(color_corr, 4),
            'color_corr_local': round(color_corr_local, 4),
            'struct_ssim_proxy': round(struct_proxy, 4),
            'face_before': face_b,
            'face_after': face_a,
            'face_clip_sim': face_sim,
            'intra_motion_before': mot_b,
            'intra_motion_after': mot_a,
            'risk_level': risk,
            'reasons': reasons,
        })
        thumbs[c['cut_id']] = (fa[0], fb[0], bbox_b, bbox_a)

    cap.release()

    # 4. 生成并排对照图与异常集锦
    diff_jpg = out_dir / 'pairwise_diff.jpg'
    render_pairwise_diff(cuts, thumbs, diff_jpg)

    flagged_cuts = [c for c in cuts if c['risk_level'] in ('sev0_candidate', 'high_risk')]
    reel_entries = [
        {
            'video': str(video_path),
            'duration_s': duration_s,
            'width': width,
            'height': height,
            'cut': c,
        }
        for c in flagged_cuts
    ]
    reel_mp4 = out_dir / 'exception_reel.mp4'
    reel_info = build_exception_reel(reel_entries, reel_mp4, max_reel_sec=max_reel_sec)

    thresholds = {
        'clip_full_thr': clip_full_thr,
        'clip_body_thr': clip_body_thr,
        'clip_local_thr': clip_local_thr,
        'face_clip_thr': face_clip_thr,
        'color_corr_thr': color_corr_thr,
        'struct_thr': struct_thr,
        'motion_energy_thr': motion_energy_thr,
        'max_reel_sec': max_reel_sec,
    }
    sev0_cnt = sum(1 for c in cuts if c['risk_level'] == 'sev0_candidate')
    hi_cnt = sum(1 for c in cuts if c['risk_level'] == 'high_risk')
    nar_cnt = sum(1 for c in cuts if c['same_narrative_scene'])

    report = {
        'tool': 'qa/continuity_audit',
        'version': 1,
        'video': str(video_path),
        'edl': str(edl_path) if edl_path else None,
        'edl_offset': edl_offset,
        'duration_s': round(duration_s, 3),
        'fps': round(fps, 3),
        'resolution': [width, height],
        'clip_backend': encoder.backend,
        'yunet_enabled': face_analyzer._det is not None,
        'thresholds': thresholds,
        'summary': {
            'total_cuts': len(cuts),
            'narrative_cuts': nar_cnt,
            'sev0_candidates': sev0_cnt,
            'high_risk_cuts': hi_cnt,
            'flagged_cuts': len(flagged_cuts),
            'high_motion_shots': len(high_motion_shots),
        },
        'artifacts': {
            'pairwise_diff': str(diff_jpg),
            'exception_reel': reel_info,
        },
        'high_motion_shots': high_motion_shots,
        'cuts': cuts,
        'shots': shots,
    }

    json_path = out_dir / 'continuity_audit.json'
    json_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    return report


def merge_audits_to_reel(audit_paths: list[Path], out_reel: Path, max_reel_sec: float = 55.0) -> dict[str, Any]:
    """将多份 continuity_audit.json 中的高危切点合并输出为一份 30–60s 总异常集锦。"""
    entries: list[dict[str, Any]] = []
    for idx, ap in enumerate(audit_paths, start=1):
        data = json.loads(Path(ap).read_text(encoding='utf-8-sig'))
        w, h = data.get('resolution', [1920, 1080])
        tag = f'S{idx}'
        for c in data.get('cuts', []):
            if c.get('risk_level') in ('sev0_candidate', 'high_risk'):
                entries.append({
                    'video': data['video'],
                    'duration_s': data['duration_s'],
                    'width': w,
                    'height': h,
                    'cut': c,
                    'source_tag': tag,
                })
    return build_exception_reel(entries, out_reel, max_reel_sec=max_reel_sec)


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--video', type=Path, help='待审视频 MP4')
    p.add_argument('--edl', type=Path, help='可选剪辑表 edl.json')
    p.add_argument('--edl-offset', type=float, default=0.0, help='EDL 时间偏移（秒，默认 0）')
    p.add_argument('--out', type=Path, help='输出目录')
    p.add_argument('--no-clip', action='store_true', help='关闭离线 Chinese-CLIP，改用轻量特征代理')
    p.add_argument('--max-reel-sec', type=float, default=55.0, help='exception_reel.mp4 最大总时长（秒）')
    p.add_argument('--fail-on-sev0', action='store_true', help='存在 sev0_candidate 或 high_risk 时返回退出码 1')
    p.add_argument('--clip-full-thr', type=float, default=0.80)
    p.add_argument('--clip-body-thr', type=float, default=0.78)
    p.add_argument('--clip-local-thr', type=float, default=0.76)
    p.add_argument('--face-clip-thr', type=float, default=0.78)
    p.add_argument('--color-corr-thr', type=float, default=0.55)
    p.add_argument('--struct-thr', type=float, default=0.45)
    p.add_argument('--motion-energy-thr', type=float, default=4.8)
    p.add_argument('--hf-home', type=str, default=os.environ.get('HF_HOME', DEFAULT_HF_HOME))
    p.add_argument('--clip-model', type=str, default=DEFAULT_CLIP_MODEL)
    p.add_argument('--yunet-model', type=str, default=DEFAULT_YUNET_MODEL)
    p.add_argument('--merge-audits', nargs='+', type=Path, help='合并多份 continuity_audit.json 生成总异常集锦')
    p.add_argument('--out-reel', type=Path, help='配合 --merge-audits 使用的总集锦输出路径')
    a = p.parse_args(argv)

    if a.merge_audits:
        if not a.out_reel:
            raise SystemExit('--merge-audits 需要同时指定 --out-reel')
        info = merge_audits_to_reel(a.merge_audits, a.out_reel, max_reel_sec=a.max_reel_sec)
        print(json.dumps(info, ensure_ascii=False, indent=2))
        return 0

    if not a.video or not a.out:
        raise SystemExit('必须指定 --video 和 --out（或使用 --merge-audits + --out-reel）')

    rep = run_continuity_audit(
        video_path=a.video,
        out_dir=a.out,
        edl_path=a.edl,
        edl_offset=a.edl_offset,
        use_clip=not a.no_clip,
        max_reel_sec=a.max_reel_sec,
        hf_home=a.hf_home,
        clip_model=a.clip_model,
        yunet_model=a.yunet_model,
        clip_full_thr=a.clip_full_thr,
        clip_body_thr=a.clip_body_thr,
        clip_local_thr=a.clip_local_thr,
        face_clip_thr=a.face_clip_thr,
        color_corr_thr=a.color_corr_thr,
        struct_thr=a.struct_thr,
        motion_energy_thr=a.motion_energy_thr,
    )
    s = rep['summary']
    print(
        f"[continuity_audit] backend={rep['clip_backend']} cuts={s['total_cuts']} "
        f"(narrative={s['narrative_cuts']}) sev0_candidates={s['sev0_candidates']} "
        f"high_risk={s['high_risk_cuts']} high_motion_shots={s['high_motion_shots']} "
        f"reel={rep['artifacts']['exception_reel'].get('duration_s', 0)}s",
        file=sys.stderr,
    )
    if a.fail_on_sev0 and s['flagged_cuts'] > 0:
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
