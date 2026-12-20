#!/usr/bin/env python3
"""Deterministic 0-token cinematic quality gate for video production pipelines.

Verifies real NLE/Resolve multi-node grading execution, before/after comparison
grids, flash-transition caps, cut luminance jump ratios, eye-trace focus jump
metrics, graceful DaVinci Resolve process exit, real After Effects project &
shared master template provenance, all non-card video source deduplication,
anti-consecutive-repeat & live-action motion verification, mandatory visual
review contact-sheet generation, and AV dependency fingerprint (edl_sha256)
plus frame-accurate SFX sync & audibility verification using Python stdlib +
ffmpeg/ffprobe CLI only.

Gates (fail-closed):
  G1: Real Resolve GPU run log (non-empty version, all clips >= min_nodes and
      zero failed node booleans, strict completed render status, master output
      file exists & >= 1024 bytes & matches logged size/sha256 when present,
      numeric non-zero DCTL/secondary pixel-diff proof).
  G2: Before/after comparison grid image exists, complete PNG/JPEG with header
      & trailer (>= 64 bytes), and dimensions >= 1280x720.
  G3: Flash / light-leak bridge count (non-negative int) <= max_flashes (default 6);
      missing --bridges fails closed unless --allow-no-bridges is explicitly set.
  G4: Cut luminance jump |dL| > 25/100 ratio <= max_dl25_ratio (default 0.15)
      plus adjacent live-action/narrative cut color jump gate: dWB <= max_cut_dwb
      (default 22.0), dTint <= max_cut_dtint (default 10.0), dSat <= max_cut_dsat
      (default 30.0%, >22.0% advisory WARN), excluding cards/anime A-roll/flash
      bridges and honoring explicit EDL color_bridge_note exemptions.
  G5: Focus trace JSON exists & valid; reports >0.35 share and max jump dist
      (WARN by default if exceeded, FAIL when --strict-focus is enabled).
  G6: Graceful Resolve exit check (--check-resolve-exit): zero lingering Resolve
      main processes; subprocess timeout (10s) or non-zero exit fails closed.
  G7: Real After Effects project & shared immutable master provenance (enabled
      when --ae-dir, --stitch-manifest, or --require-ae is provided): requires
      >= 1 genuine non-empty .aep (valid RIFX/Egg! binary header), verifies
      declared shared master .jsx existence/hash and real #include/evalFile
      reference from build .jsx, and rejects static-image-only render outputs.
  G8: All non-card video source anti-consecutive-repeat, deduplication & live
      motion verification (enabled when --timeline is provided): forbids
      back-to-back same-source repeats across modern live-action, generated/
      ancient/flow video, and presenter A-roll (consecutive_same_source == 0,
      regardless of src_t0/src_t1 slicing); enforces per-source max reuse
      <= max_source_reuse (default 2) and min reuse gap >= min_reuse_gap_sec
      (default 30.0s) across all non-card, non-aroll video sources; and samples
      real head/mid/tail frames of live-action shots via ffmpeg computing raw
      and pan/zoom-compensated residual MAD against --min-live-mad.
  G9: Mandatory review contact sheets & optional 1:1 corner-zoom inspection
      (enabled when --contact-sheet-out or --corner-zoom-times/--corner-zoom-out
      is provided): generates a full-video 30-frame (5x6) sheet and a first-12s
      per-second (4x3) grid from --video via ffmpeg and validates both images
      are structurally complete and >= 1280px wide; optionally extracts exact
      frames at --corner-zoom-times and stitches 1:1 native-pixel 240x180
      corner crops with color-coded borders into --corner-zoom-out.
  G10: AV dependency fingerprint & frame-accurate SFX sync/audibility gate
      (enabled when --require-av-sync, --sfx-audit, --mix-qa, or --stems-dir is
      provided): enforces Makefile-style edl_sha256 match between mix/SFX audit
      JSON and the real EDL JSON (rejects stale mix cache), verifies every AE
      card & visual anchor satisfies silent_points == 0, max_dt_sec <= 0.05s,
      and min_sfx_over_bgm_db >= 4.0 dB, and independently re-measures raw WAV
      PCM waveforms when --stems-dir is supplied to prevent spoofed JSON.
  G11: Playback smoothness & streaming readiness gate (enabled when
      --require-smooth is provided; SKIP otherwise): verifies (1) MP4 top-level
      moov box precedes mdat (+faststart, 32/64-bit box aware), (2) full-video
      packet-level max keyframe interval <= --max-gop-frames (default 60), and
      (3) 100% full-video streaming frame-by-frame fluency scan (bottom 25%
      subtitle crop) enforcing mechanical dup ratio < --max-dup-ratio (0.02),
      roughness <= --max-roughness (0.65), zigzag <= --max-zig-pct (3.0%),
      in-shot hard cuts == --max-int-cuts (0, EDL mode), and non-exempt A-roll
      freeze <= --max-aroll-freeze-pct (12.0%).

Exit codes:
  0: All enabled hard gates passed.
  1: One or more hard gates failed.
  2: CLI usage / argument error.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import math
import operator
import os
import platform
import re
import selectors
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Callable, Dict, List, Optional, Tuple, Union

PASS = "PASS"
WARN = "WARN"
FAIL = "FAIL"
SKIP = "SKIP"

DEFAULT_MIN_NODES = 4
DEFAULT_MIN_MASTER_BYTES = 1024
DEFAULT_MIN_IMAGE_BYTES = 64
DEFAULT_MIN_GRID_W = 1280
DEFAULT_MIN_GRID_H = 720
DEFAULT_MAX_FLASHES = 6
DEFAULT_MAX_DL25_RATIO = 0.15
DEFAULT_MAX_CUT_DWB = 22.0
DEFAULT_MAX_CUT_DTINT = 10.0
DEFAULT_MAX_CUT_DSAT = 30.0
DEFAULT_WARN_CUT_DSAT = 22.0
DEFAULT_MAX_FOCUS_DIST = 0.35
DEFAULT_MAX_FOCUS_JUMP_RATIO = 0.15
DEFAULT_PROC_TIMEOUT_SEC = 10
DEFAULT_MIN_AEP_BYTES = 512
DEFAULT_MAX_SOURCE_REUSE = 2
DEFAULT_MIN_REUSE_GAP_SEC = 30.0
DEFAULT_MIN_LIVE_MAD = 3.0
DEFAULT_LIVE_SAMPLE_MIN_DUR = 0.5
DEFAULT_SHEET_MIN_W = 1280
DEFAULT_FFMPEG_TIMEOUT_SEC = 180
DEFAULT_MAX_SFX_DT_SEC = 0.05
DEFAULT_MIN_SFX_OVER_BGM_DB = 4.0
DEFAULT_SFX_SILENT_PEAK_DBFS = -42.0
DEFAULT_STEM_DUR_TOL_SEC = 0.05
DEFAULT_MAX_GOP_FRAMES = 60
DEFAULT_MAX_DUP_RATIO = 0.02
DEFAULT_DUP_MAD_THRESHOLD = 0.15
DEFAULT_STATIC_WINDOW_MEAN_MAD = 0.35
DEFAULT_STATIC_HOLD_MIN_RUN = 8
DEFAULT_SMOOTH_WINDOW_SEC = 3.0
DEFAULT_SMOOTH_SLIDE_STEP_SEC = 1.5
DEFAULT_SMOOTH_EDGE_MARGIN_SEC = 2.0
DEFAULT_SMOOTH_SAMPLE_W = 128
DEFAULT_SMOOTH_SAMPLE_H = 72
DEFAULT_SMOOTH_STREAM_W = 128
DEFAULT_SMOOTH_STREAM_H = 54
DEFAULT_MAX_ROUGHNESS = 0.65
DEFAULT_MAX_ZIG_PCT = 3.0
DEFAULT_MAX_INT_CUTS = 0
DEFAULT_MAX_AROLL_FREEZE_PCT = 12.0
DEFAULT_WARN_DYNAMIC_FREEZE_PCT = 10.0
DEFAULT_FREEZE_MAD_THRESHOLD = 0.12
DEFAULT_CORNER_CROP_W = 240
DEFAULT_CORNER_CROP_H = 180
DEFAULT_CORNER_BORDER_PX = 4
DEFAULT_CORNER_GAP_PX = 4
_CORNER_COLOR_LEGEND = {
    "OVERVIEW": "#E5E5EA",
    "TL": "#FF3B30",
    "TR": "#34C759",
    "BL": "#007AFF",
    "BR": "#FFCC00",
}

_FRAME_SAMPLE_W = 96
_FRAME_SAMPLE_H = 54
_STATIC_IMAGE_EXTS = {".png", ".jpg", ".jpeg", ".bmp", ".webp", ".tif", ".tiff"}
_VIDEO_EXTS = {".mp4", ".mov", ".mkv", ".webm", ".m4v", ".avi", ".mxf"}
_LIVE_CAT_TOKENS = ("modern", "live", "broll", "b_roll", "footage", "stock", "real")
_CARD_CAT_TOKENS = (
    "paper", "card", "title", "graphic", "ae_", "save_card", "diagram",
    "chart", "overlay", "slate", "quote", "lower_third", "motion_card",
)
_AROLL_CAT_TOKENS = ("aroll", "a_roll", "host", "presenter", "talking_head", "anchor")
_GEN_VIDEO_CAT_TOKENS = (
    "ancient", "flow_i2v", "i2v", "t2v", "gen_video", "ai_video",
    "anim", "illustrat", "cinematic", "story", "narrative", "historical",
)
_NON_LIVE_CAT_TOKENS = _AROLL_CAT_TOKENS + _CARD_CAT_TOKENS + ("motion",) + _GEN_VIDEO_CAT_TOKENS

_RENDER_DENY_RE = re.compile(
    r"\b(incomplete|unsuccessful|fail|failed|failure|error|cancel|cancelled|canceled|"
    r"abort|aborted|pending|running|in_progress|queued|stopped|partial)\b",
    re.IGNORECASE,
)
_RENDER_ALLOW_EXACT = {"complete", "completed", "succeeded", "success", "done", "ok"}
_PCT_SUFFIX_RE = re.compile(r"\s*\(\s*(\d+(?:\.\d+)?)\s*%\s*\)\s*$")


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(4 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_render_status_complete(status: str) -> bool:
    """Strict exact-set matcher for completed render status (rejects 'Incomplete', 'unsuccessful', <100%)."""
    if not isinstance(status, str):
        return False
    s = status.strip()
    if not s:
        return False
    if _RENDER_DENY_RE.search(s):
        return False
    m = _PCT_SUFFIX_RE.search(s)
    if m:
        try:
            pct = float(m.group(1))
        except ValueError:
            return False
        if abs(pct - 100.0) > 1e-6:
            return False
        s = s[: m.start()].strip()
    return s.lower() in _RENDER_ALLOW_EXACT


def read_image_dimensions(path: Path, min_bytes: int = DEFAULT_MIN_IMAGE_BYTES) -> Tuple[str, int, int]:
    """Read & structurally validate PNG or JPEG (header + dimensions + trailer) using stdlib only."""
    size = path.stat().st_size
    if size < min_bytes:
        raise ValueError(f"file too small ({size}B < {min_bytes}B) to be a valid image")

    with path.open("rb") as f:
        head = f.read(32)
        if len(head) < 10:
            raise ValueError("file header truncated")

        # PNG: signature + IHDR + IDAT chunk + IEND trailer
        if head[:8] == b"\x89PNG\r\n\x1a\n":
            if len(head) < 24 or head[12:16] != b"IHDR":
                raise ValueError("PNG missing IHDR dimension header")
            w, h = struct.unpack(">II", head[16:24])
            # Walk chunk headers to ensure IDAT exists and file ends with IEND
            f.seek(8)
            has_idat = False
            has_iend = False
            while True:
                ch_hdr = f.read(8)
                if len(ch_hdr) < 8:
                    break
                ch_len = struct.unpack(">I", ch_hdr[:4])[0]
                ch_type = ch_hdr[4:8]
                if ch_type == b"IDAT" and ch_len > 0:
                    has_idat = True
                if ch_type == b"IEND":
                    crc = f.read(4)
                    if ch_len == 0 and len(crc) == 4:
                        has_iend = True
                    break
                # Skip payload + 4-byte CRC
                next_pos = f.tell() + ch_len + 4
                if next_pos > size:
                    raise ValueError(f"PNG chunk {ch_type!r} truncated past EOF")
                f.seek(next_pos)
            if not has_idat:
                raise ValueError("PNG missing non-empty IDAT image data")
            if not has_iend:
                raise ValueError("PNG missing valid IEND trailer")
            return "PNG", int(w), int(h)

        # JPEG: SOI (FF D8) + SOF dimension segment + EOI (FF D9) trailer
        if head[:2] == b"\xff\xd8":
            f.seek(max(0, size - 64))
            tail = f.read(64).rstrip(b"\x00")
            if not tail.endswith(b"\xff\xd9"):
                raise ValueError("JPEG missing EOI (FFD9) trailer")

            f.seek(2)
            sof_markers = {
                0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7,
                0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF,
            }
            while True:
                b = f.read(1)
                if not b:
                    break
                if b != b"\xff":
                    continue
                marker_b = f.read(1)
                while marker_b == b"\xff":
                    marker_b = f.read(1)
                if not marker_b:
                    break
                marker = marker_b[0]
                if marker in (0xD8, 0xD9, 0x01) or (0xD0 <= marker <= 0xD7):
                    continue
                seg_len_b = f.read(2)
                if len(seg_len_b) < 2:
                    break
                seg_len = struct.unpack(">H", seg_len_b)[0]
                if seg_len < 2:
                    break
                if marker in sof_markers:
                    sof = f.read(5)
                    if len(sof) < 5:
                        break
                    h, w = struct.unpack(">HH", sof[1:5])
                    return "JPEG", int(w), int(h)
                f.seek(seg_len - 2, os.SEEK_CUR)
            raise ValueError("JPEG missing SOF dimension header")

    raise ValueError("unsupported or invalid image format (expected PNG or JPEG)")


def _load_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def _extract_resolve_version(data: Dict[str, Any]) -> str:
    for cand in (
        data.get("resolve_version"),
        data.get("version"),
        (data.get("resolve_runtime") or {}).get("version") if isinstance(data.get("resolve_runtime"), dict) else None,
        (data.get("resolve") or {}).get("version") if isinstance(data.get("resolve"), dict) else None,
    ):
        if isinstance(cand, str) and cand.strip():
            return cand.strip()
    return ""


def _extract_render_status(data: Dict[str, Any]) -> str:
    for cand in (
        data.get("render_status"),
        (data.get("render_job") or {}).get("status") if isinstance(data.get("render_job"), dict) else None,
        (data.get("render") or {}).get("status") if isinstance(data.get("render"), dict) else None,
    ):
        if isinstance(cand, str) and cand.strip():
            return cand.strip()
    return ""


def _extract_master_meta(data: Dict[str, Any]) -> Tuple[str, Optional[int], Optional[str]]:
    rj = data.get("render_job") if isinstance(data.get("render_job"), dict) else {}
    rd = data.get("render") if isinstance(data.get("render"), dict) else {}

    path_str = ""
    for cand in (data.get("output_path"), data.get("master_path"), rj.get("output_path"), rd.get("output_path")):
        if isinstance(cand, str) and cand.strip():
            path_str = cand.strip()
            break

    logged_size = None
    for cand in (data.get("output_size_bytes"), rj.get("output_size_bytes"), rd.get("output_size_bytes"), rj.get("size_bytes")):
        if cand is not None and not isinstance(cand, bool):
            try:
                logged_size = int(cand)
                break
            except (TypeError, ValueError):
                logged_size = -1
                break

    logged_sha = None
    for cand in (data.get("output_sha256"), rj.get("output_sha256"), rd.get("output_sha256"), rj.get("sha256")):
        if isinstance(cand, str) and cand.strip():
            logged_sha = cand.strip().lower()
            break

    return path_str, logged_size, logged_sha


def _extract_clip_nodes(data: Dict[str, Any]) -> Tuple[List[Tuple[str, int]], List[str]]:
    rows = None
    for key in ("nodes_per_shot", "shots", "clips", "timeline_items", "items"):
        val = data.get(key)
        if isinstance(val, list) and val:
            rows = val
            break
    if not rows:
        return [], []
    out: List[Tuple[str, int]] = []
    failed_flags: List[str] = []
    for idx, row in enumerate(rows):
        if not isinstance(row, dict):
            continue
        label = str(row.get("shot_id") or row.get("clip_name") or row.get("name") or f"clip_{idx + 1}")
        node_val = None
        for nk in ("num_nodes", "nodes", "GetNumNodes", "node_count"):
            if nk in row and row[nk] is not None and not isinstance(row[nk], bool):
                try:
                    node_val = int(row[nk])
                    break
                except (TypeError, ValueError):
                    pass
        if node_val is None:
            node_val = 0
        out.append((label, node_val))

        # Check all per-clip node/operation boolean flags (n1_ok..n4_ok, cdl_ok, lut_ok, dctl_ok, etc.)
        for k, v in row.items():
            kl = k.lower()
            if kl.endswith("_ok") or kl in ("cdl_ok", "lut_ok", "dctl_ok", "drx_ok"):
                if v is not True:
                    failed_flags.append(f"{label}.{k}={v!r}")
    return out, failed_flags


def _extract_dctl_proof(data: Dict[str, Any]) -> Tuple[bool, Dict[str, Any]]:
    proof_obj = None
    for key in (
        "n4_dctl_gpu_real_effect_proof",
        "dctl_proof",
        "secondary_proof",
        "node4_proof",
    ):
        if isinstance(data.get(key), dict):
            proof_obj = data[key]
            break
    if proof_obj is None:
        proof_obj = data

    mad = None
    for mk in (
        "overall_pixel_mad_255",
        "pixel_mad",
        "mad",
        "mad_255",
        "dctl_mad",
        "mean_abs_diff",
    ):
        val = proof_obj.get(mk)
        if val is not None and not isinstance(val, bool):
            try:
                mad = float(val)
                break
            except (TypeError, ValueError):
                pass

    delta_metric_name = None
    delta_metric_val = None
    for dk in (
        "vignette_corner_drop_pct",
        "corner_delta",
        "red_orange_desat_delta_pct",
        "sat_delta",
        "luma_delta",
    ):
        val = proof_obj.get(dk)
        if val is not None and not isinstance(val, bool):
            try:
                fv = float(val)
                if abs(fv) > 0.0:
                    delta_metric_name = dk
                    delta_metric_val = fv
                    break
            except (TypeError, ValueError):
                pass

    active_flag = None
    for ak in ("verified_gpu_active", "dctl_active", "secondary_active", "active", "non_silent"):
        if ak in proof_obj and isinstance(proof_obj[ak], bool):
            active_flag = proof_obj[ak]
            break

    # Require measured non-zero numeric proof; boolean-only assertion MUST NOT pass!
    has_numeric_proof = (mad is not None and mad > 0.0) or (delta_metric_val is not None and abs(delta_metric_val) > 0.0)
    ok = has_numeric_proof and (active_flag is not False)

    return ok, {
        "mad": mad,
        "delta_metric": delta_metric_name,
        "delta_value": delta_metric_val,
        "active_flag": active_flag,
        "has_numeric_proof": has_numeric_proof,
    }


def check_g1_resolve_run(
    resolve_log: Optional[Path],
    min_nodes: int = DEFAULT_MIN_NODES,
    min_master_bytes: int = DEFAULT_MIN_MASTER_BYTES,
) -> Dict[str, Any]:
    """G1: Verify real Resolve multi-node execution, node flags, master integrity, and numeric DCTL proof."""
    gaps: List[str] = []
    if resolve_log is None:
        return {
            "gate": "G1_resolve_real_run",
            "status": FAIL,
            "summary": "missing --resolve-log",
            "gaps": ["G1: missing required real DaVinci Resolve run log (--resolve-log)"],
            "metrics": {},
        }
    if not resolve_log.exists():
        return {
            "gate": "G1_resolve_real_run",
            "status": FAIL,
            "summary": f"resolve log not found: {resolve_log}",
            "gaps": [f"G1: Resolve run log does not exist: {resolve_log}"],
            "metrics": {"resolve_log": str(resolve_log)},
        }
    try:
        data = _load_json(resolve_log)
        if not isinstance(data, dict):
            raise ValueError("top-level JSON must be an object")
    except Exception as exc:
        return {
            "gate": "G1_resolve_real_run",
            "status": FAIL,
            "summary": f"invalid resolve log JSON: {exc}",
            "gaps": [f"G1: failed to parse Resolve run log: {exc}"],
            "metrics": {"resolve_log": str(resolve_log)},
        }

    version = _extract_resolve_version(data)
    if not version:
        gaps.append("G1: resolve_version is empty or missing")

    clip_nodes, failed_node_flags = _extract_clip_nodes(data)
    if not clip_nodes:
        gaps.append("G1: no per-clip node counts found in resolve log")
    bad_nodes = [(lbl, n) for lbl, n in clip_nodes if n < min_nodes]
    if bad_nodes:
        gaps.append(
            f"G1: {len(bad_nodes)} clip(s) below min_nodes={min_nodes}: "
            + ", ".join(f"{lbl}={n}" for lbl, n in bad_nodes[:6])
        )
    if failed_node_flags:
        gaps.append(
            f"G1: {len(failed_node_flags)} failed node/op flag(s): " + ", ".join(failed_node_flags[:6])
        )

    render_status = _extract_render_status(data)
    if not is_render_status_complete(render_status):
        gaps.append(f"G1: render_status not strictly completed (got {render_status!r})")

    master_str, logged_size, logged_sha = _extract_master_meta(data)
    master_size = 0
    master_exists = False
    sha_checked = False
    if not master_str:
        gaps.append("G1: rendered master output_path missing in resolve log")
    else:
        mp = Path(master_str)
        if not mp.is_absolute():
            mp = (resolve_log.parent / mp).resolve()
        if mp.exists() and mp.is_file():
            master_exists = True
            master_size = mp.stat().st_size
            if master_size < min_master_bytes:
                gaps.append(f"G1: rendered master too small ({master_size}B < {min_master_bytes}B): {mp}")
            if logged_size is not None and logged_size != master_size:
                gaps.append(f"G1: master size mismatch (logged={logged_size}B != disk={master_size}B)")
            if logged_sha is not None:
                if len(logged_sha) < 12 or not re.fullmatch(r"[0-9a-f]+", logged_sha):
                    gaps.append(f"G1: invalid logged sha256 format ({logged_sha!r})")
                else:
                    try:
                        actual_sha = _sha256_file(mp)
                    except OSError as exc:
                        gaps.append(f"G1: failed to hash rendered master ({mp}): {exc}")
                    else:
                        sha_checked = True
                        if not actual_sha.startswith(logged_sha):
                            gaps.append(
                                f"G1: master sha256 mismatch (logged={logged_sha[:12]} != disk={actual_sha[:12]})"
                            )
        else:
            gaps.append(f"G1: rendered master file does not exist: {mp}")

    dctl_ok, dctl_meta = _extract_dctl_proof(data)
    if not dctl_ok:
        gaps.append(
            "G1: missing or silent numeric DCTL/secondary GPU effect proof "
            f"(mad={dctl_meta['mad']}, delta={dctl_meta['delta_value']}, active={dctl_meta['active_flag']})"
        )

    status = PASS if not gaps else FAIL
    return {
        "gate": "G1_resolve_real_run",
        "status": status,
        "summary": (
            f"Resolve {version}, {len(clip_nodes)} clips >= {min_nodes} nodes, "
            f"render={render_status}, master={master_size}B, dctl_mad={dctl_meta['mad']}"
            if status == PASS
            else f"{len(gaps)} failure(s) in Resolve run log"
        ),
        "gaps": gaps,
        "metrics": {
            "resolve_version": version,
            "clip_count": len(clip_nodes),
            "min_nodes_observed": min((n for _, n in clip_nodes), default=0),
            "min_nodes_required": min_nodes,
            "failed_node_flags": failed_node_flags,
            "render_status": render_status,
            "master_exists": master_exists,
            "master_size_bytes": master_size,
            "master_sha256_verified": sha_checked,
            "dctl_proof": dctl_meta,
        },
        "_parsed_log": data,
    }


def check_g2_compare_grid(
    compare_grids: List[Path],
    min_w: int = DEFAULT_MIN_GRID_W,
    min_h: int = DEFAULT_MIN_GRID_H,
) -> Dict[str, Any]:
    """G2: Verify before/after comparison grid image(s) exist, complete PNG/JPEG, >= 1280x720."""
    gaps: List[str] = []
    details: List[Dict[str, Any]] = []
    if not compare_grids:
        return {
            "gate": "G2_compare_grid",
            "status": FAIL,
            "summary": "missing --compare-grid",
            "gaps": ["G2: missing required before/after comparison grid (--compare-grid)"],
            "metrics": {"images": []},
        }

    for p in compare_grids:
        if not p.exists() or not p.is_file():
            gaps.append(f"G2: comparison grid not found: {p}")
            details.append({"path": str(p), "exists": False})
            continue
        try:
            fmt, w, h = read_image_dimensions(p)
        except Exception as exc:
            gaps.append(f"G2: invalid or truncated image {p}: {exc}")
            details.append({"path": str(p), "exists": True, "error": str(exc)})
            continue
        ok = (w >= min_w and h >= min_h)
        if not ok:
            gaps.append(f"G2: image {p.name} too small ({w}x{h} < {min_w}x{min_h})")
        details.append({"path": str(p), "exists": True, "format": fmt, "width": w, "height": h, "ok": ok})

    status = PASS if not gaps else FAIL
    return {
        "gate": "G2_compare_grid",
        "status": status,
        "summary": (
            ", ".join(f"{Path(d['path']).name}({d['format']} {d['width']}x{d['height']})" for d in details if d.get("ok"))
            if status == PASS
            else f"{len(gaps)} comparison grid check failure(s)"
        ),
        "gaps": gaps,
        "metrics": {"min_width": min_w, "min_height": min_h, "images": details},
    }


def _is_flash_entry(item: Any) -> bool:
    if isinstance(item, str):
        low = item.lower()
        return any(tok in low for tok in ("flash", "light_leak", "lightleak"))
    if not isinstance(item, dict):
        return False
    combined = " ".join(
        str(item.get(k, "")) for k in ("file", "type", "kind", "name", "bridge_type", "transition")
    ).lower()
    if any(tok in combined for tok in ("warm_dark_dip", "warm_dip", "soft_focus", "hard_cut", "clean_cut")):
        return False
    if any(tok in combined for tok in ("flash", "light_leak", "lightleak")):
        return True
    if not combined.strip() and ("cut_f" in item or "dL" in item or "f0" in item):
        return True
    return False


def check_g3_flash_cap(
    bridges_path: Optional[Path],
    max_flashes: int = DEFAULT_MAX_FLASHES,
    allow_no_bridges: bool = False,
) -> Dict[str, Any]:
    """G3: Verify flash / light-leak bridge count <= max_flashes (fail-closed if omitted without opt-in)."""
    if bridges_path is None:
        if allow_no_bridges:
            return {
                "gate": "G3_flash_bridge_cap",
                "status": PASS,
                "summary": f"0 flashes (--allow-no-bridges explicitly set, cap={max_flashes})",
                "gaps": [],
                "metrics": {
                    "bridges_file": None,
                    "allow_no_bridges": True,
                    "flash_count": 0,
                    "total_entries": 0,
                    "max_flashes": max_flashes,
                },
            }
        return {
            "gate": "G3_flash_bridge_cap",
            "status": FAIL,
            "summary": "missing --bridges (fail-closed)",
            "gaps": ["G3: missing --bridges JSON (pass --allow-no-bridges only when zero flash bridges is intentional)"],
            "metrics": {"bridges_file": None, "allow_no_bridges": False, "max_flashes": max_flashes},
        }
    if not bridges_path.exists():
        return {
            "gate": "G3_flash_bridge_cap",
            "status": FAIL,
            "summary": f"bridges file not found: {bridges_path}",
            "gaps": [f"G3: bridges JSON file does not exist: {bridges_path}"],
            "metrics": {"bridges_file": str(bridges_path), "max_flashes": max_flashes},
        }
    try:
        raw = _load_json(bridges_path)
    except Exception as exc:
        return {
            "gate": "G3_flash_bridge_cap",
            "status": FAIL,
            "summary": f"invalid bridges JSON: {exc}",
            "gaps": [f"G3: failed to parse bridges JSON: {exc}"],
            "metrics": {"bridges_file": str(bridges_path), "max_flashes": max_flashes},
        }

    flash_count = 0
    total_entries = 0
    if isinstance(raw, list):
        total_entries = len(raw)
        flash_count = sum(1 for x in raw if _is_flash_entry(x))
    elif isinstance(raw, dict):
        entries = None
        for key in ("bridges", "flashes", "events", "items", "transitions"):
            if isinstance(raw.get(key), list):
                entries = raw[key]
                break
        if entries is not None:
            total_entries = len(entries)
            flash_count = sum(1 for x in entries if _is_flash_entry(x))
        elif "flash_count" in raw:
            fc = raw["flash_count"]
            if not isinstance(fc, int) or isinstance(fc, bool) or fc < 0:
                return {
                    "gate": "G3_flash_bridge_cap",
                    "status": FAIL,
                    "summary": f"invalid flash_count={fc!r}",
                    "gaps": [f"G3: flash_count must be a non-negative integer (got {fc!r})"],
                    "metrics": {"bridges_file": str(bridges_path), "flash_count": fc, "max_flashes": max_flashes},
                }
            flash_count = fc
            total_entries = raw.get("total_entries", flash_count)
            if not isinstance(total_entries, int) or isinstance(total_entries, bool) or total_entries < 0:
                total_entries = flash_count
        else:
            return {
                "gate": "G3_flash_bridge_cap",
                "status": FAIL,
                "summary": "unrecognized bridges JSON dict structure",
                "gaps": ["G3: bridges dict must contain bridges/flashes/events/items/transitions list or flash_count"],
                "metrics": {"bridges_file": str(bridges_path), "max_flashes": max_flashes},
            }
    else:
        return {
            "gate": "G3_flash_bridge_cap",
            "status": FAIL,
            "summary": "bridges JSON must be list or dict",
            "gaps": ["G3: bridges JSON must be a list or object"],
            "metrics": {"bridges_file": str(bridges_path), "max_flashes": max_flashes},
        }

    gaps: List[str] = []
    if flash_count > max_flashes:
        gaps.append(f"G3: flash/light-leak count {flash_count} exceeds cap {max_flashes}")

    status = PASS if not gaps else FAIL
    return {
        "gate": "G3_flash_bridge_cap",
        "status": status,
        "summary": f"flashes={flash_count}/{max_flashes} (entries={total_entries})",
        "gaps": gaps,
        "metrics": {
            "bridges_file": str(bridges_path),
            "flash_count": flash_count,
            "total_entries": total_entries,
            "max_flashes": max_flashes,
        },
    }


def _extract_dl_100_list(data: Dict[str, Any]) -> Tuple[List[Tuple[str, float]], Optional[float]]:
    """Extract per-cut (pair, |dL| on 0..100 scale) list or precomputed ratio."""
    for key in ("cut_dL_comparison_A_vs_B", "cut_dL", "cuts", "luma_jumps"):
        rows = data.get(key)
        if isinstance(rows, list) and rows:
            parsed: List[Tuple[str, float]] = []
            for idx, r in enumerate(rows):
                if not isinstance(r, dict):
                    continue
                pair = str(r.get("pair") or f"cut_{idx + 1}")
                val = None
                for k100 in ("resolve_4node_b_dL_100", "dL_100", "dl_100", "delta_luma_100"):
                    if k100 in r and r[k100] is not None:
                        val = abs(float(r[k100]))
                        break
                if val is None:
                    for k255 in ("resolve_4node_b_dL_255", "dL_255", "dl_255"):
                        if k255 in r and r[k255] is not None:
                            val = abs(float(r[k255])) / 2.55
                            break
                if val is None:
                    for kgen in ("dL", "dl", "luma_jump", "delta_luma"):
                        if kgen in r and r[kgen] is not None:
                            v = abs(float(r[kgen]))
                            scale = str(r.get("scale") or data.get("luma_scale") or "").lower()
                            val = (v / 2.55) if ("255" in scale) else v
                            break
                if val is not None:
                    parsed.append((pair, round(val, 3)))
            if parsed:
                return parsed, None

    summary = data.get("summary") if isinstance(data.get("summary"), dict) else data
    for rk in ("dl25_ratio", "luma_jump_gt25_ratio", "jump_gt_25_ratio"):
        if rk in summary and summary[rk] is not None:
            return [], float(summary[rk])

    return [], None


def _extract_valid_exempt_note(row: Dict[str, Any], keys: Tuple[str, ...]) -> Optional[str]:
    """Extract explicit non-empty exemption note (string with >= 4 non-whitespace chars; rejects bool/empty)."""
    for k in keys:
        val = row.get(k)
        if isinstance(val, str):
            stripped = val.strip()
            if len(stripped) >= 4:
                return stripped
    return None


def _extract_shot_trans_in(row: Dict[str, Any]) -> str:
    """Extract normalized lowercase incoming transition descriptor from an EDL shot entry."""
    parts = [
        str(row.get(k, "")).strip().lower()
        for k in ("trans_in", "transition_in", "transition", "bridge_in", "bridge_type")
        if row.get(k) is not None
    ]
    return " ".join(p for p in parts if p)


def _is_flash_transition_str(trans: str) -> bool:
    low = trans.lower()
    if any(tok in low for tok in ("warm_dark_dip", "warm_dip", "soft_focus", "hard_cut", "clean_cut")):
        return False
    return any(tok in low for tok in ("flash", "light_leak", "lightleak"))


def _load_flash_bridge_markers(bridges_path: Optional[Path], fps: float) -> Tuple[set, List[float]]:
    """Load flash/light-leak cut pair labels and timestamps from --bridges JSON for G4 exclusion."""
    flash_pairs: set = set()
    flash_times: List[float] = []
    if bridges_path is None or not bridges_path.exists() or not bridges_path.is_file():
        return flash_pairs, flash_times
    try:
        raw = _load_json(bridges_path)
    except Exception:
        return flash_pairs, flash_times

    entries: List[Any] = []
    if isinstance(raw, list):
        entries = raw
    elif isinstance(raw, dict):
        for key in ("bridges", "flashes", "events", "items", "transitions"):
            if isinstance(raw.get(key), list):
                entries = raw[key]
                break

    for item in entries:
        if not _is_flash_entry(item):
            continue
        if isinstance(item, dict):
            pair_val = item.get("pair")
            if isinstance(pair_val, str) and pair_val.strip():
                flash_pairs.add(pair_val.strip().lower().replace(" ", ""))
            for tk in ("cut_sec", "t_sec", "time_sec", "t0", "timestamp_sec"):
                fv = _as_optional_float(item.get(tk))
                if fv is not None:
                    flash_times.append(fv)
                    break
            else:
                for fk in ("cut_f", "f0", "frame"):
                    fv = _as_optional_float(item.get(fk))
                    if fv is not None and fps > 0:
                        flash_times.append(fv / fps)
                        break
    return flash_pairs, flash_times


def sample_video_rgb_frame(
    video_path: Path,
    timestamp_sec: float,
    width: int = _FRAME_SAMPLE_W,
    height: int = _FRAME_SAMPLE_H,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> bytes:
    """Sample a single center safe-ROI RGB24 frame (y in [12%,80%], x in [10%,90%]) via ffmpeg."""
    ts = max(0.0, float(timestamp_sec))
    fast = max(0.0, ts - 2.0)
    fine = ts - fast
    vf = (
        f"crop=iw*0.80:ih*0.68:iw*0.10:ih*0.12,"
        f"scale={width}:{height}:flags=area,"
        f"format=rgb24"
    )
    cmd = [
        "ffmpeg", "-v", "error",
        "-ss", f"{fast:.3f}",
        "-i", str(video_path),
        "-ss", f"{fine:.3f}",
        "-frames:v", "1",
        "-vf", vf,
        "-f", "rawvideo",
        "pipe:1",
    ]
    r = subprocess.run(cmd, capture_output=True, check=False, timeout=timeout_sec)
    expected = width * height * 3
    if r.returncode != 0 or len(r.stdout) != expected:
        err = r.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(
            f"ffmpeg RGB frame sample failed at {ts:.3f}s (rc={r.returncode}, bytes={len(r.stdout)}/{expected}): {err}"
        )
    return r.stdout


def compute_rgb_color_metrics(rgb_bytes: bytes) -> Dict[str, float]:
    """Compute ROI mean R/G/B, WB=R-B, Tint=G-0.5*(R+B), HSV Sat% (0..100), and L_100 (0..100)."""
    total_bytes = len(rgb_bytes)
    if total_bytes < 3 or (total_bytes % 3) != 0:
        raise ValueError(f"invalid RGB24 byte length: {total_bytes}")
    n_pix = total_bytes // 3
    r_sum = 0
    g_sum = 0
    b_sum = 0
    sat_sum = 0.0
    for i in range(0, total_bytes, 3):
        r = rgb_bytes[i]
        g = rgb_bytes[i + 1]
        b = rgb_bytes[i + 2]
        r_sum += r
        g_sum += g
        b_sum += b
        mx = r if r >= g else g
        if b > mx:
            mx = b
        if mx > 0:
            mn = r if r <= g else g
            if b < mn:
                mn = b
            sat_sum += ((mx - mn) * 100.0) / mx

    r_mean = r_sum / n_pix
    g_mean = g_sum / n_pix
    b_mean = b_sum / n_pix
    wb = r_mean - b_mean
    tint = g_mean - 0.5 * (r_mean + b_mean)
    sat = sat_sum / n_pix
    luma_100 = (0.299 * r_mean + 0.587 * g_mean + 0.114 * b_mean) / 2.55
    return {
        "R": round(r_mean, 3),
        "G": round(g_mean, 3),
        "B": round(b_mean, 3),
        "WB": round(wb, 3),
        "Tint": round(tint, 3),
        "Sat": round(sat, 3),
        "L_100": round(luma_100, 3),
    }


def _compute_cut_sample_times(shot_a: Dict[str, Any], shot_b: Dict[str, Any], fps: float) -> Tuple[float, float]:
    """Compute safe tail/head sampling timestamps for adjacent shots (shot_a -> shot_b)."""
    eff_fps = fps if fps > 0 else 30.0
    dur_f_a = max(1, int(round(shot_a["dur_sec"] * eff_fps)))
    dur_f_b = max(1, int(round(shot_b["dur_sec"] * eff_fps)))
    pad_out = min(5, dur_f_a // 3)

    trans_b = shot_b.get("trans_in", "")
    if any(tok in trans_b for tok in ("flash", "light_leak", "lightleak", "blur", "soft_focus")):
        base_in = 10
    elif any(tok in trans_b for tok in ("dip", "fade", "dissolve")):
        base_in = 7
    else:
        base_in = 4
    pad_in = min(base_in, dur_f_b // 3)

    ts_a = max(shot_a["t0"], shot_a["t1"] - (pad_out + 0.5) / eff_fps)
    ts_b = min(max(shot_b["t0"], shot_b["t1"] - 0.5 / eff_fps), shot_b["t0"] + (pad_in + 0.5) / eff_fps)
    return round(ts_a, 4), round(ts_b, 4)


def _is_color_cut_eligible_shot(shot: Dict[str, Any], include_aroll_color: bool = False) -> bool:
    role = shot["role"]
    if role in ("live", "generated_video"):
        return True
    if role == "aroll" and (include_aroll_color or shot.get("is_live_aroll") is True):
        return True
    return False


def measure_video_cut_color_jumps(
    timeline_path: Path,
    video_path: Path,
    bridges_path: Optional[Path] = None,
    include_aroll_color: bool = False,
    rgb_frame_sampler: Optional[Callable[[Path, float], bytes]] = None,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Dict[str, Any]:
    """Measure adjacent live/narrative cut dWB, dTint, dSat, and dL directly from video + EDL/timeline.

    Pairs strictly adjacent shots (all_shots[i], all_shots[i+1]) on the full time-sorted sequence
    so live -> card -> live never cross-pairs across an intervening card or A-roll shot.
    """
    raw_tl = _load_json(timeline_path)
    entries, fps = _extract_timeline_entries(raw_tl)
    if not entries:
        raise ValueError("timeline/EDL JSON contains zero shots/clips")

    has_any_cat = any(
        any(r.get(k) is not None for k in ("cat", "category", "type", "kind", "shot_type", "track", "is_live_action", "live_action"))
        for r in entries
    )

    all_shots: List[Dict[str, Any]] = []
    for idx, row in enumerate(entries):
        times = _extract_shot_times(row, fps)
        if times is None:
            continue
        t0, t1 = times
        role = _classify_shot_role(row, has_any_cat)
        sid = str(row.get("shot_id") or row.get("id") or row.get("name") or f"shot_{idx + 1}")
        all_shots.append(
            {
                "idx": idx,
                "shot_id": sid,
                "role": role,
                "t0": round(t0, 4),
                "t1": round(t1, 4),
                "dur_sec": round(t1 - t0, 4),
                "trans_in": _extract_shot_trans_in(row),
                "is_live_aroll": row.get("is_live_aroll") is True,
                "color_bridge_note": _extract_valid_exempt_note(row, ("color_bridge_note", "color_contrast_exempt")),
            }
        )

    all_shots.sort(key=lambda x: (x["t0"], x["idx"]))
    flash_pairs, flash_times = _load_flash_bridge_markers(bridges_path, fps)
    sampler = rgb_frame_sampler or (
        lambda vp, ts: sample_video_rgb_frame(vp, ts, timeout_sec=timeout_sec)
    )

    measured_cuts: List[Dict[str, Any]] = []
    skipped_non_live_cuts: List[Dict[str, Any]] = []
    skipped_flash_cuts: List[Dict[str, Any]] = []
    exempted_color_cuts: List[Dict[str, Any]] = []
    total_adjacent_pairs = 0

    for i in range(len(all_shots) - 1):
        shot_a = all_shots[i]
        shot_b = all_shots[i + 1]
        gap_sec = round(shot_b["t0"] - shot_a["t1"], 4)
        if gap_sec > 1.0:
            continue
        total_adjacent_pairs += 1
        pair_label = f"{shot_a['shot_id']}->{shot_b['shot_id']}"
        pair_norm = pair_label.lower().replace(" ", "")

        # 1) Full-sequence adjacency role filter (prevents live->card->live false cross-pairing)
        if not (_is_color_cut_eligible_shot(shot_a, include_aroll_color) and _is_color_cut_eligible_shot(shot_b, include_aroll_color)):
            skipped_non_live_cuts.append(
                {
                    "pair": pair_label,
                    "roles": f"{shot_a['role']}->{shot_b['role']}",
                    "cut_sec": shot_b["t0"],
                }
            )
            continue

        # 2) Flash / light-leak bridge exclusion
        is_flash = _is_flash_transition_str(shot_b["trans_in"])
        if not is_flash and pair_norm in flash_pairs:
            is_flash = True
        if not is_flash and any(abs(ft - shot_b["t0"]) <= 0.5 for ft in flash_times):
            is_flash = True
        if is_flash:
            skipped_flash_cuts.append(
                {
                    "pair": pair_label,
                    "trans_in": shot_b["trans_in"] or "bridges_flash",
                    "cut_sec": shot_b["t0"],
                }
            )
            continue

        # 3) Explicit EDL color_bridge_note / color_contrast_exempt (>= 4 chars)
        note = shot_b["color_bridge_note"]
        if note is not None:
            exempted_color_cuts.append(
                {
                    "pair": pair_label,
                    "cut_sec": shot_b["t0"],
                    "note": note,
                }
            )
            continue

        ts_a, ts_b = _compute_cut_sample_times(shot_a, shot_b, fps)
        rgb_a = sampler(video_path, ts_a)
        rgb_b = sampler(video_path, ts_b)
        m_a = compute_rgb_color_metrics(rgb_a)
        m_b = compute_rgb_color_metrics(rgb_b)

        measured_cuts.append(
            {
                "pair": pair_label,
                "cut_sec": shot_b["t0"],
                "ts_a": ts_a,
                "ts_b": ts_b,
                "dL_100": round(abs(m_b["L_100"] - m_a["L_100"]), 3),
                "dWB": round(abs(m_b["WB"] - m_a["WB"]), 3),
                "dTint": round(abs(m_b["Tint"] - m_a["Tint"]), 3),
                "dSat": round(abs(m_b["Sat"] - m_a["Sat"]), 3),
                "a": m_a,
                "b": m_b,
            }
        )

    return {
        "fps": fps,
        "shot_count": len(all_shots),
        "total_adjacent_pairs": total_adjacent_pairs,
        "cuts": measured_cuts,
        "skipped_non_live_cuts": skipped_non_live_cuts,
        "skipped_flash_cuts": skipped_flash_cuts,
        "exempted_color_cuts": exempted_color_cuts,
    }


def _extract_precomputed_cut_color(data: Dict[str, Any]) -> Dict[str, Any]:
    """Extract optional precomputed dWB/dTint/dSat cut entries from continuity/resolve JSON."""
    cuts: List[Dict[str, Any]] = []
    skipped_flash: List[Dict[str, Any]] = []
    exempted: List[Dict[str, Any]] = []
    for key in ("cut_color_jumps", "color_cuts", "cut_dL_comparison_A_vs_B", "cut_dL", "cuts", "luma_jumps"):
        rows = data.get(key)
        if not isinstance(rows, list) or not rows:
            continue
        found_in_key = False
        for idx, r in enumerate(rows):
            if not isinstance(r, dict):
                continue
            dwb = _as_optional_float(r.get("dWB") if r.get("dWB") is not None else r.get("dwb"))
            dtint = _as_optional_float(r.get("dTint") if r.get("dTint") is not None else r.get("dtint"))
            dsat = _as_optional_float(r.get("dSat") if r.get("dSat") is not None else r.get("dsat"))
            if dwb is None and dtint is None and dsat is None:
                continue
            found_in_key = True
            pair = str(r.get("pair") or f"cut_{idx + 1}")
            trans = _extract_shot_trans_in(r)
            if _is_flash_transition_str(trans) or r.get("is_flash") is True:
                skipped_flash.append({"pair": pair, "trans_in": trans or "precomputed_flash"})
                continue
            note = _extract_valid_exempt_note(r, ("color_bridge_note", "color_contrast_exempt"))
            if note is not None:
                exempted.append({"pair": pair, "note": note})
                continue
            cuts.append(
                {
                    "pair": pair,
                    "dWB": round(abs(dwb), 3) if dwb is not None else None,
                    "dTint": round(abs(dtint), 3) if dtint is not None else None,
                    "dSat": round(abs(dsat), 3) if dsat is not None else None,
                }
            )
        if found_in_key:
            break
    return {
        "has_precomputed": bool(cuts or skipped_flash or exempted),
        "cuts": cuts,
        "skipped_flash_cuts": skipped_flash,
        "exempted_color_cuts": exempted,
    }


def check_g4_luma_jump_ratio(
    continuity_report: Optional[Path],
    parsed_resolve_log: Optional[Dict[str, Any]],
    max_dl25_ratio: float = DEFAULT_MAX_DL25_RATIO,
    video_path: Optional[Path] = None,
    timeline_path: Optional[Path] = None,
    bridges_path: Optional[Path] = None,
    max_cut_dwb: float = DEFAULT_MAX_CUT_DWB,
    max_cut_dtint: float = DEFAULT_MAX_CUT_DTINT,
    max_cut_dsat: float = DEFAULT_MAX_CUT_DSAT,
    warn_cut_dsat: float = DEFAULT_WARN_CUT_DSAT,
    include_aroll_color: bool = False,
    require_cut_color: bool = False,
    rgb_frame_sampler: Optional[Callable[[Path, float], bytes]] = None,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Dict[str, Any]:
    """G4: Verify cut |dL|>25/100 ratio and adjacent live/narrative dWB/dTint/dSat color continuity."""
    source_name = None
    data = None
    gaps: List[str] = []
    warnings: List[str] = []

    if continuity_report is not None:
        if not continuity_report.exists():
            return {
                "gate": "G4_luma_jump_ratio",
                "status": FAIL,
                "summary": f"continuity report not found: {continuity_report}",
                "gaps": [f"G4: continuity report does not exist: {continuity_report}"],
                "warnings": [],
                "metrics": {"source": str(continuity_report), "max_dl25_ratio": max_dl25_ratio},
            }
        try:
            data = _load_json(continuity_report)
            source_name = str(continuity_report)
        except Exception as exc:
            return {
                "gate": "G4_luma_jump_ratio",
                "status": FAIL,
                "summary": f"invalid continuity report JSON: {exc}",
                "gaps": [f"G4: failed to parse continuity report: {exc}"],
                "warnings": [],
                "metrics": {"source": str(continuity_report), "max_dl25_ratio": max_dl25_ratio},
            }
    elif isinstance(parsed_resolve_log, dict):
        data = parsed_resolve_log
        source_name = "resolve_run_log"

    # Attempt direct video + timeline/EDL RGB sampling when both are provided (or required)
    video_color_res: Optional[Dict[str, Any]] = None
    can_sample_video = video_path is not None and timeline_path is not None
    if can_sample_video:
        if not timeline_path.exists() or not timeline_path.is_file():
            gaps.append(f"G4: timeline/EDL file does not exist for cut color check: {timeline_path}")
        elif not video_path.exists() or not video_path.is_file():
            gaps.append(f"G4: --video file does not exist for cut color check: {video_path}")
        else:
            try:
                video_color_res = measure_video_cut_color_jumps(
                    timeline_path=timeline_path,
                    video_path=video_path,
                    bridges_path=bridges_path,
                    include_aroll_color=include_aroll_color,
                    rgb_frame_sampler=rgb_frame_sampler,
                    timeout_sec=timeout_sec,
                )
            except Exception as exc:
                gaps.append(f"G4: fail-closed video cut color sampling error: {exc}")

    # 1) Luminance jump |dL|>25/100 ratio (JSON first, fallback to direct video+EDL RGB measurement)
    pairs: List[Tuple[str, float]] = []
    pre_ratio: Optional[float] = None
    if isinstance(data, dict):
        pairs, pre_ratio = _extract_dl_100_list(data)

    if not pairs and pre_ratio is None and video_color_res is not None:
        source_name = f"video+edl({timeline_path.name})" if timeline_path else "video+edl"
        pairs = [(c["pair"], c["dL_100"]) for c in video_color_res["cuts"]]

    if pairs:
        total = len(pairs)
        over = [(p, v) for p, v in pairs if v > 25.0]
        ratio = len(over) / total
        max_dl: Optional[float] = max(v for _, v in pairs)
    elif pre_ratio is not None:
        total = int(((data or {}).get("summary") or {}).get("total_cuts", 0))
        over = []
        ratio = pre_ratio
        max_dl = None
    elif video_color_res is not None:
        # Valid timeline/video provided, but all adjacent pairs were excluded/exempted (e.g. live->card->live)
        total = 0
        over = []
        ratio = 0.0
        max_dl = 0.0
    else:
        if not gaps:
            gaps.append(
                "G4: neither --continuity-report, resolve_run_log, nor --video + --edl/--timeline "
                "contains cut |dL| measurements"
            )
        return {
            "gate": "G4_luma_jump_ratio",
            "status": FAIL,
            "summary": "no luma/color jump measurements available",
            "gaps": gaps,
            "warnings": warnings,
            "metrics": {"source": source_name, "max_dl25_ratio": max_dl25_ratio},
        }

    if ratio > max_dl25_ratio + 1e-9:
        detail = ", ".join(f"{p}={v:.1f}" for p, v in over[:6])
        gaps.append(
            f"G4: cut |dL|>25 ratio {ratio:.3f} ({len(over)}/{total}) exceeds max {max_dl25_ratio:.3f}"
            + (f" [{detail}]" if detail else "")
        )

    # 2) Cross-source cut color jump check (dWB / dTint / dSat)
    pre_color = _extract_precomputed_cut_color(data) if isinstance(data, dict) else {
        "has_precomputed": False, "cuts": [], "skipped_flash_cuts": [], "exempted_color_cuts": [],
    }
    color_cuts: List[Dict[str, Any]] = []
    skipped_non_live_cuts: List[Dict[str, Any]] = []
    skipped_flash_cuts: List[Dict[str, Any]] = []
    exempted_color_cuts: List[Dict[str, Any]] = []
    color_source: Optional[str] = None
    cut_color_checked = False

    if video_color_res is not None:
        color_cuts = list(video_color_res["cuts"])
        skipped_non_live_cuts = list(video_color_res["skipped_non_live_cuts"])
        skipped_flash_cuts = list(video_color_res["skipped_flash_cuts"])
        exempted_color_cuts = list(video_color_res["exempted_color_cuts"])
        color_source = "video+edl"
        cut_color_checked = True
    elif pre_color["has_precomputed"]:
        color_cuts = list(pre_color["cuts"])
        skipped_flash_cuts = list(pre_color["skipped_flash_cuts"])
        exempted_color_cuts = list(pre_color["exempted_color_cuts"])
        color_source = f"precomputed:{source_name}"
        cut_color_checked = True
    elif require_cut_color and not gaps:
        gaps.append(
            "G4: --require-cut-color enabled but neither precomputed dWB/dTint/dSat "
            "nor --video + --edl/--timeline was provided (fail-closed)"
        )

    dwb_violations: List[Dict[str, Any]] = []
    dtint_violations: List[Dict[str, Any]] = []
    dsat_violations: List[Dict[str, Any]] = []
    dsat_warnings: List[Dict[str, Any]] = []
    max_dwb_obs: Optional[float] = None
    max_dtint_obs: Optional[float] = None
    max_dsat_obs: Optional[float] = None

    for c in color_cuts:
        pair = c["pair"]
        dwb = c.get("dWB")
        dtint = c.get("dTint")
        dsat = c.get("dSat")
        if dwb is not None:
            max_dwb_obs = dwb if max_dwb_obs is None else max(max_dwb_obs, dwb)
            if dwb > max_cut_dwb + 1e-9:
                dwb_violations.append({"pair": pair, "dWB": dwb, "max_allowed": max_cut_dwb})
        if dtint is not None:
            max_dtint_obs = dtint if max_dtint_obs is None else max(max_dtint_obs, dtint)
            if dtint > max_cut_dtint + 1e-9:
                dtint_violations.append({"pair": pair, "dTint": dtint, "max_allowed": max_cut_dtint})
        if dsat is not None:
            max_dsat_obs = dsat if max_dsat_obs is None else max(max_dsat_obs, dsat)
            if dsat > max_cut_dsat + 1e-9:
                dsat_violations.append({"pair": pair, "dSat": dsat, "max_allowed": max_cut_dsat})
            elif dsat > warn_cut_dsat + 1e-9:
                dsat_warnings.append({"pair": pair, "dSat": dsat, "warn_threshold": warn_cut_dsat})
                warnings.append(
                    f"G4: cut {pair} dSat={dsat:.1f}% > {warn_cut_dsat:.1f}% "
                    f"(advisory review, <= hard cap {max_cut_dsat:.1f}%)"
                )

    if dwb_violations:
        detail = ", ".join(f"{v['pair']}(dWB={v['dWB']:.1f})" for v in dwb_violations[:6])
        gaps.append(
            f"G4: {len(dwb_violations)} adjacent live cut(s) exceed max_cut_dwb={max_cut_dwb:.1f}: {detail}"
        )
    if dtint_violations:
        detail = ", ".join(f"{v['pair']}(dTint={v['dTint']:.1f})" for v in dtint_violations[:6])
        gaps.append(
            f"G4: {len(dtint_violations)} adjacent live cut(s) exceed max_cut_dtint={max_cut_dtint:.1f}: {detail}"
        )
    if dsat_violations:
        detail = ", ".join(f"{v['pair']}(dSat={v['dSat']:.1f}%)" for v in dsat_violations[:6])
        gaps.append(
            f"G4: {len(dsat_violations)} adjacent live cut(s) exceed max_cut_dsat={max_cut_dsat:.1f}%: {detail}"
        )

    status = PASS if not gaps else FAIL
    color_summary = ""
    if cut_color_checked:
        color_summary = (
            f"; color_cuts={len(color_cuts)} "
            f"(max dWB={max_dwb_obs}, dTint={max_dtint_obs}, dSat={max_dsat_obs}%, "
            f"skip_nonlive={len(skipped_non_live_cuts)}, skip_flash={len(skipped_flash_cuts)}, "
            f"exempt={len(exempted_color_cuts)})"
        )
    return {
        "gate": "G4_luma_jump_ratio",
        "status": status,
        "summary": (
            f"|dL|>25 ratio={ratio:.3f} ({len(over)}/{total}, max={max_dl}, cap={max_dl25_ratio:.2f})"
            + color_summary
        ),
        "gaps": gaps,
        "warnings": warnings,
        "metrics": {
            "source": source_name,
            "total_cuts": total,
            "gt25_count": len(over),
            "gt25_ratio": round(ratio, 4),
            "max_dl_100": max_dl,
            "max_dl25_ratio": max_dl25_ratio,
            "over_cuts": [{"pair": p, "dL_100": v} for p, v in over],
            "cut_color_checked": cut_color_checked,
            "color_source": color_source,
            "color_cuts_measured": len(color_cuts),
            "max_cut_dwb": max_cut_dwb,
            "max_cut_dtint": max_cut_dtint,
            "max_cut_dsat": max_cut_dsat,
            "warn_cut_dsat": warn_cut_dsat,
            "observed_max_dwb": max_dwb_obs,
            "observed_max_dtint": max_dtint_obs,
            "observed_max_dsat": max_dsat_obs,
            "dwb_violations": dwb_violations,
            "dtint_violations": dtint_violations,
            "dsat_violations": dsat_violations,
            "dsat_warnings": dsat_warnings,
            "skipped_non_live_cuts": skipped_non_live_cuts,
            "skipped_flash_cuts": skipped_flash_cuts,
            "exempted_color_cuts": exempted_color_cuts,
            "color_cuts": color_cuts,
        },
    }


def check_g5_focus_trace(
    focus_report: Optional[Path],
    max_focus_dist: float = DEFAULT_MAX_FOCUS_DIST,
    max_focus_jump_ratio: float = DEFAULT_MAX_FOCUS_JUMP_RATIO,
    strict_focus: bool = False,
) -> Dict[str, Any]:
    """G5: Verify focus_trace JSON exists and report >0.35 share & max jump distance."""
    if focus_report is None:
        return {
            "gate": "G5_focus_trace",
            "status": FAIL,
            "summary": "missing --focus-report",
            "gaps": ["G5: missing required focus_trace report (--focus-report)"],
            "metrics": {},
        }
    if not focus_report.exists():
        return {
            "gate": "G5_focus_trace",
            "status": FAIL,
            "summary": f"focus report not found: {focus_report}",
            "gaps": [f"G5: focus_trace report does not exist: {focus_report}"],
            "metrics": {"focus_report": str(focus_report)},
        }
    try:
        data = _load_json(focus_report)
        if not isinstance(data, dict):
            raise ValueError("top-level JSON must be an object")
    except Exception as exc:
        return {
            "gate": "G5_focus_trace",
            "status": FAIL,
            "summary": f"invalid focus report JSON: {exc}",
            "gaps": [f"G5: failed to parse focus_trace report: {exc}"],
            "metrics": {"focus_report": str(focus_report)},
        }

    summary = data.get("summary") if isinstance(data.get("summary"), dict) else {}
    cuts = data.get("cuts") if isinstance(data.get("cuts"), list) else []

    if cuts:
        dists = [float(c["dist"]) for c in cuts if isinstance(c, dict) and c.get("dist") is not None]
        if not dists:
            return {
                "gate": "G5_focus_trace",
                "status": FAIL,
                "summary": "cuts list has no dist values",
                "gaps": ["G5: focus_trace cuts contain no numeric dist values"],
                "metrics": {"focus_report": str(focus_report)},
            }
        cuts_analyzed = len(dists)
        over_count = sum(1 for d in dists if d > max_focus_dist)
        jump_share = over_count / cuts_analyzed
        max_dist = max(dists)
    elif "cuts_analyzed" in summary and "dist_max" in summary:
        cuts_analyzed = int(summary["cuts_analyzed"])
        over_count = int(summary.get("focus_jump_count", 0))
        jump_share = float(summary.get("focus_jump_share", over_count / max(1, cuts_analyzed)))
        max_dist = float(summary["dist_max"])
    else:
        return {
            "gate": "G5_focus_trace",
            "status": FAIL,
            "summary": "missing cuts/summary focus metrics",
            "gaps": ["G5: focus_trace JSON lacks both cuts[].dist and summary.dist_max"],
            "metrics": {"focus_report": str(focus_report)},
        }

    warnings: List[str] = []
    if max_dist > max_focus_dist:
        warnings.append(f"G5: max focus jump dist {max_dist:.4f} > {max_focus_dist:.2f}")
    if jump_share > max_focus_jump_ratio:
        warnings.append(
            f"G5: focus jump >{max_focus_dist:.2f} share {jump_share:.3f} ({over_count}/{cuts_analyzed}) > {max_focus_jump_ratio:.2f}"
        )

    if warnings:
        status = FAIL if strict_focus else WARN
        gaps = warnings if strict_focus else []
    else:
        status = PASS
        gaps = []

    return {
        "gate": "G5_focus_trace",
        "status": status,
        "summary": (
            f"cuts={cuts_analyzed}, >{max_focus_dist:.2f}={over_count} ({jump_share:.3f}), "
            f"max_dist={max_dist:.4f}, strict={strict_focus}"
        ),
        "gaps": gaps,
        "warnings": warnings,
        "metrics": {
            "focus_report": str(focus_report),
            "cuts_analyzed": cuts_analyzed,
            "over_threshold_count": over_count,
            "over_threshold_share": round(jump_share, 4),
            "max_dist": round(max_dist, 4),
            "threshold_dist": max_focus_dist,
            "max_focus_jump_ratio": max_focus_jump_ratio,
            "strict_focus": strict_focus,
        },
    }


def list_host_processes(timeout_sec: int = DEFAULT_PROC_TIMEOUT_SEC) -> List[Tuple[int, str]]:
    """Return list of (pid, executable_basename) currently running on host; raises on non-zero rc or timeout."""
    sys_name = platform.system().lower()
    procs: List[Tuple[int, str]] = []
    if sys_name == "windows":
        cmd = ["tasklist", "/FO", "CSV", "/NH"]
        r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
        if r.returncode != 0:
            raise RuntimeError(f"tasklist failed (rc={r.returncode}): {r.stderr.strip()}")
        for line in r.stdout.splitlines():
            parts = [p.strip().strip('"') for p in line.split(",")]
            if len(parts) >= 2:
                try:
                    procs.append((int(parts[1]), parts[0]))
                except ValueError:
                    pass
    else:
        cmd = ["ps", "-eo", "pid=,comm="]
        r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
        if r.returncode != 0:
            raise RuntimeError(f"ps failed (rc={r.returncode}): {r.stderr.strip()}")
        for line in r.stdout.splitlines():
            s = line.strip()
            if not s:
                continue
            parts = s.split(None, 1)
            if len(parts) == 2:
                try:
                    pid = int(parts[0])
                except ValueError:
                    continue
                comm = os.path.basename(parts[1].strip())
                procs.append((pid, comm))
    return procs


def check_g6_resolve_exit(
    enabled: bool,
    process_lister: Callable[[], List[Tuple[int, str]]] = list_host_processes,
) -> Dict[str, Any]:
    """G6: Verify no lingering DaVinci Resolve main process remains running (fail-closed on query error)."""
    if not enabled:
        return {
            "gate": "G6_resolve_graceful_exit",
            "status": SKIP,
            "summary": "skipped (--check-resolve-exit not set)",
            "gaps": [],
            "metrics": {"checked": False, "lingering_processes": []},
        }
    target_names = {"resolve", "resolve.exe", "davinci resolve"}
    try:
        procs = process_lister()
    except Exception as exc:
        return {
            "gate": "G6_resolve_graceful_exit",
            "status": FAIL,
            "summary": f"process check failed (fail-closed): {exc}",
            "gaps": [f"G6: fail-closed process check error: {exc}"],
            "metrics": {"checked": True, "error": str(exc), "lingering_processes": []},
        }

    lingering = [
        {"pid": pid, "name": name}
        for pid, name in procs
        if name.lower() in target_names
    ]
    gaps = (
        [f"G6: lingering DaVinci Resolve process(es) detected: {lingering}"]
        if lingering
        else []
    )
    status = PASS if not lingering else FAIL
    return {
        "gate": "G6_resolve_graceful_exit",
        "status": status,
        "summary": "zero Resolve processes running" if status == PASS else f"{len(lingering)} Resolve process(es) still running",
        "gaps": gaps,
        "metrics": {"checked": True, "lingering_processes": lingering},
    }


def validate_aep_file(path: Path, min_bytes: int = DEFAULT_MIN_AEP_BYTES) -> Tuple[bool, str, int]:
    """Validate genuine After Effects .aep binary container (RIFX + Egg! header, non-empty)."""
    if not path.exists() or not path.is_file():
        return False, f"file not found: {path}", 0
    size = path.stat().st_size
    if size < min_bytes:
        return False, f"file too small ({size}B < {min_bytes}B)", size
    try:
        with path.open("rb") as f:
            head = f.read(16)
    except OSError as exc:
        return False, f"read error: {exc}", size
    if len(head) < 12:
        return False, "header truncated (< 12 bytes)", size
    magic = head[:4]
    form_type = head[8:12]
    if magic != b"RIFX" or form_type not in (b"Egg!", b"EGG!"):
        return False, f"invalid AEP magic header (got {head[:12]!r}, expected RIFX....Egg!)", size
    declared_len = struct.unpack(">I", head[4:8])[0]
    if declared_len < 4:
        return False, f"invalid RIFX container size ({declared_len})", size
    return True, "ok", size


def _strip_js_comments(text: str) -> str:
    """Remove /* ... */ block comments and // line comments for directive matching."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.DOTALL)
    lines = []
    for line in text.splitlines():
        stripped = line.lstrip()
        # Preserve ExtendScript preprocessor directives such as '#include ...'
        if stripped.startswith("//"):
            continue
        lines.append(line)
    return "\n".join(lines)


def _jsx_references_master(jsx_text: str, master_path: Path) -> bool:
    """Check whether ExtendScript build code references master_path via #include or $.evalFile."""
    cleaned = _strip_js_comments(jsx_text)
    target_name = master_path.name
    target_posix = master_path.as_posix()
    for line in cleaned.splitlines():
        s = line.strip()
        if not s:
            continue
        # Match preprocessor #include "path" or //@include "path"
        m_inc = re.match(r"^(?:#include|//@include)\s+['\"]([^'\"]+)['\"]", s)
        if m_inc:
            ref = m_inc.group(1).replace("\\", "/")
            if ref == target_posix or Path(ref).name == target_name:
                return True
        # Match $.evalFile(...)
        m_eval = re.search(r"\$\.evalFile\s*\(([^)]+)\)", s)
        if m_eval:
            arg = m_eval.group(1).replace("\\", "/")
            if target_name in arg or target_posix in arg:
                return True
    return False


def _resolve_rel(raw_path: str, base_dir: Path) -> Path:
    p = Path(raw_path)
    if not p.is_absolute():
        p = (base_dir / p).resolve()
    return p


def check_g7_ae_project(
    ae_dir: Optional[Path] = None,
    stitch_manifest: Optional[Path] = None,
    require_ae: bool = False,
    min_aep_bytes: int = DEFAULT_MIN_AEP_BYTES,
) -> Dict[str, Any]:
    """G7: Verify real After Effects .aep project, build .jsx, shared master include, and non-static renders."""
    if ae_dir is None and stitch_manifest is None and not require_ae:
        return {
            "gate": "G7_ae_project_master",
            "status": SKIP,
            "summary": "skipped (no --ae-dir, --stitch-manifest, or --require-ae)",
            "gaps": [],
            "metrics": {"checked": False},
        }

    gaps: List[str] = []
    manifest_data: Optional[Dict[str, Any]] = None
    manifest_base = stitch_manifest.parent if stitch_manifest is not None else Path(".")

    if stitch_manifest is not None:
        if not stitch_manifest.exists() or not stitch_manifest.is_file():
            gaps.append(f"G7: stitch/AE manifest does not exist: {stitch_manifest}")
        else:
            try:
                parsed = _load_json(stitch_manifest)
                if not isinstance(parsed, dict):
                    raise ValueError("top-level JSON must be an object")
                manifest_data = parsed
            except Exception as exc:
                gaps.append(f"G7: failed to parse stitch/AE manifest: {exc}")

    if ae_dir is not None and (not ae_dir.exists() or not ae_dir.is_dir()):
        gaps.append(f"G7: --ae-dir does not exist or is not a directory: {ae_dir}")

    if ae_dir is None and manifest_data is None and require_ae and not gaps:
        gaps.append("G7: --require-ae set but neither --ae-dir nor valid --stitch-manifest was provided")

    # Collect candidate .aep files from --ae-dir and manifest
    aep_candidates: List[Path] = []
    seen_aep = set()

    def _add_aep(p: Path) -> None:
        key = str(p)
        if key not in seen_aep:
            seen_aep.add(key)
            aep_candidates.append(p)

    if ae_dir is not None and ae_dir.exists() and ae_dir.is_dir():
        for p in sorted(ae_dir.rglob("*.aep")):
            _add_aep(p)

    if manifest_data is not None:
        for k in ("aep_path", "aep", "ae_project"):
            val = manifest_data.get(k)
            if isinstance(val, str) and val.strip():
                _add_aep(_resolve_rel(val.strip(), manifest_base))
        for k in ("ae_projects", "aep_paths"):
            val = manifest_data.get(k)
            if isinstance(val, list):
                for item in val:
                    if isinstance(item, str) and item.strip():
                        _add_aep(_resolve_rel(item.strip(), manifest_base))

    valid_aeps: List[Dict[str, Any]] = []
    invalid_aeps: List[Dict[str, Any]] = []
    for p in aep_candidates:
        ok, reason, sz = validate_aep_file(p, min_bytes=min_aep_bytes)
        rec = {"path": str(p), "size_bytes": sz, "valid": ok, "reason": reason}
        if ok:
            valid_aeps.append(rec)
        else:
            invalid_aeps.append(rec)

    if not valid_aeps:
        if invalid_aeps:
            detail = "; ".join(f"{Path(r['path']).name}({r['reason']})" for r in invalid_aeps[:4])
            gaps.append(f"G7: no valid real .aep project found; rejected: {detail}")
        else:
            gaps.append("G7: zero .aep After Effects project files found")

    # Check declared shared immutable master template & build .jsx #include reference
    master_path: Optional[Path] = None
    master_expected_sha: Optional[str] = None
    if manifest_data is not None:
        for mk in ("master_jsx", "master_template", "shared_master_jsx", "immutable_master_jsx"):
            mv = manifest_data.get(mk)
            if isinstance(mv, str) and mv.strip():
                master_path = _resolve_rel(mv.strip(), manifest_base)
                break
        for sk in ("master_template_sha256", "master_jsx_sha256"):
            sv = manifest_data.get(sk)
            if isinstance(sv, str) and sv.strip():
                master_expected_sha = sv.strip().lower()
                break

    # Collect .jsx build scripts (excluding master script itself)
    jsx_candidates: List[Path] = []
    seen_jsx = set()

    def _add_jsx(p: Path) -> None:
        if master_path is not None and p.resolve() == master_path.resolve():
            return
        key = str(p)
        if key not in seen_jsx:
            seen_jsx.add(key)
            jsx_candidates.append(p)

    if manifest_data is not None:
        for jk in ("jsx_path", "build_jsx", "ae_script"):
            jv = manifest_data.get(jk)
            if isinstance(jv, str) and jv.strip():
                _add_jsx(_resolve_rel(jv.strip(), manifest_base))
        for jk in ("jsx_scripts", "build_scripts"):
            jv = manifest_data.get(jk)
            if isinstance(jv, list):
                for item in jv:
                    if isinstance(item, str) and item.strip():
                        _add_jsx(_resolve_rel(item.strip(), manifest_base))
    if ae_dir is not None and ae_dir.exists() and ae_dir.is_dir():
        for p in sorted(ae_dir.rglob("*.jsx")):
            _add_jsx(p)

    master_exists = False
    master_sha_verified = False
    master_included_by: List[str] = []
    if master_path is not None:
        if not master_path.exists() or not master_path.is_file() or master_path.stat().st_size < 16:
            gaps.append(f"G7: declared shared master JSX missing or empty: {master_path}")
        else:
            master_exists = True
            if master_expected_sha is not None:
                if len(master_expected_sha) < 12 or not re.fullmatch(r"[0-9a-f]+", master_expected_sha):
                    gaps.append(f"G7: invalid master_template_sha256 format ({master_expected_sha!r})")
                else:
                    actual_sha = _sha256_file(master_path)
                    master_sha_verified = True
                    if not actual_sha.startswith(master_expected_sha):
                        gaps.append(
                            f"G7: shared master JSX sha256 mismatch "
                            f"(logged={master_expected_sha[:12]} != disk={actual_sha[:12]})"
                        )
            for jp in jsx_candidates:
                if jp.exists() and jp.is_file():
                    try:
                        txt = jp.read_text(encoding="utf-8", errors="replace")
                    except OSError:
                        continue
                    if _jsx_references_master(txt, master_path):
                        master_included_by.append(str(jp))
            if not master_included_by:
                gaps.append(
                    f"G7: no build .jsx script includes declared master '{master_path.name}' "
                    f"(checked {len(jsx_candidates)} script(s))"
                )

    # Check manifest rendered comps/outputs (reject missing or static-image-only outputs)
    render_entries: List[Dict[str, Any]] = []
    static_only_renders: List[str] = []
    missing_renders: List[str] = []
    if manifest_data is not None:
        raw_renders = None
        for rk in ("comps", "renders", "ae_renders", "outputs"):
            if isinstance(manifest_data.get(rk), list):
                raw_renders = manifest_data[rk]
                break
        if raw_renders is not None:
            if len(raw_renders) == 0:
                gaps.append("G7: manifest render list is empty (0 rendered AE comps)")
            for item in raw_renders:
                rpath_str = None
                if isinstance(item, str):
                    rpath_str = item
                elif isinstance(item, dict):
                    for pk in ("path", "output_path", "file", "render_path"):
                        if isinstance(item.get(pk), str) and item[pk].strip():
                            rpath_str = item[pk].strip()
                            break
                if not rpath_str:
                    continue
                rp = _resolve_rel(rpath_str, manifest_base)
                ext = rp.suffix.lower()
                is_static = ext in _STATIC_IMAGE_EXTS
                exists_ok = rp.exists() and rp.is_file() and rp.stat().st_size >= DEFAULT_MIN_MASTER_BYTES
                if is_static:
                    static_only_renders.append(rp.name)
                if not exists_ok:
                    missing_renders.append(str(rp))
                render_entries.append({"path": str(rp), "exists": exists_ok, "is_static_image": is_static})
            if render_entries and len(static_only_renders) == len(render_entries):
                gaps.append(
                    f"G7: all {len(render_entries)} manifest outputs are static images instead of rendered AE video"
                )
            elif static_only_renders:
                gaps.append(
                    f"G7: {len(static_only_renders)} static image output(s) found in AE render manifest: "
                    + ", ".join(static_only_renders[:5])
                )
            if missing_renders:
                gaps.append(
                    f"G7: {len(missing_renders)} rendered AE output(s) missing or too small: "
                    + ", ".join(Path(x).name for x in missing_renders[:5])
                )

    # Also verify at least one build .jsx exists when valid .aep exists and no manifest render list checked
    existing_jsx = [str(p) for p in jsx_candidates if p.exists() and p.is_file() and p.stat().st_size > 0]
    if valid_aeps and not existing_jsx and not render_entries:
        gaps.append("G7: valid .aep found but neither build .jsx script nor render manifest outputs present")

    status = PASS if not gaps else FAIL
    return {
        "gate": "G7_ae_project_master",
        "status": status,
        "summary": (
            f"valid_aep={len(valid_aeps)}, jsx={len(existing_jsx)}, "
            f"master_included={bool(master_included_by) if master_path else 'n/a'}, renders={len(render_entries)}"
            if status == PASS
            else f"{len(gaps)} AE project/master failure(s)"
        ),
        "gaps": gaps,
        "metrics": {
            "checked": True,
            "ae_dir": str(ae_dir) if ae_dir else None,
            "stitch_manifest": str(stitch_manifest) if stitch_manifest else None,
            "valid_aep_count": len(valid_aeps),
            "valid_aeps": valid_aeps,
            "invalid_aeps": invalid_aeps,
            "jsx_count": len(existing_jsx),
            "master_path": str(master_path) if master_path else None,
            "master_exists": master_exists,
            "master_sha256_verified": master_sha_verified,
            "master_included_by": master_included_by,
            "render_count": len(render_entries),
            "static_render_count": len(static_only_renders),
            "missing_render_count": len(missing_renders),
        },
    }


def _extract_timeline_entries(data: Any) -> Tuple[List[Dict[str, Any]], float]:
    """Extract normalized shot/clip list and fps from flexible timeline/EDL JSON structures."""
    fps = 30.0
    rows: Any = None
    if isinstance(data, list):
        rows = data
    elif isinstance(data, dict):
        if data.get("fps") is not None and not isinstance(data.get("fps"), bool):
            try:
                fps = float(data["fps"])
            except (TypeError, ValueError):
                fps = 30.0
        for k in ("shots", "clips", "segments", "items", "timeline"):
            if isinstance(data.get(k), list):
                rows = data[k]
                break
    if not isinstance(rows, list):
        return [], fps
    return [r for r in rows if isinstance(r, dict)], fps


def _classify_shot_role(shot: Dict[str, Any], has_any_category: bool) -> str:
    """Classify a timeline shot into 'live', 'generated_video', 'aroll', 'card', or 'unknown'."""
    for bk in ("is_live_action", "live_action"):
        if bk in shot and shot[bk] is True:
            return "live"

    cat_vals = [
        str(shot.get(k, "")).strip().lower()
        for k in ("cat", "category", "type", "kind", "shot_type", "track")
        if shot.get(k) is not None
    ]
    cat_str = " ".join(cat_vals).strip()
    if cat_str:
        if any(tok in cat_str for tok in _CARD_CAT_TOKENS):
            return "card"
        if any(tok in cat_str for tok in _AROLL_CAT_TOKENS):
            return "aroll"
        if any(tok in cat_str for tok in _LIVE_CAT_TOKENS):
            return "live"
        if any(tok in cat_str for tok in _GEN_VIDEO_CAT_TOKENS) or "motion" in cat_str:
            return "generated_video"

    src = str(
        shot.get("origin_source_path")
        or shot.get("src_path")
        or shot.get("source_path")
        or shot.get("file")
        or ""
    ).lower().replace("\\", "/")
    ext = Path(src).suffix if src else ""

    if any(tok in src for tok in ("/ae/", "/ae_v", "ae_render", "save_card")) or (
        any(tok in src for tok in _CARD_CAT_TOKENS) and "flow_i2v" not in src
    ):
        return "card"
    if any(tok in src for tok in _AROLL_CAT_TOKENS):
        return "aroll"
    if any(tok in src for tok in _GEN_VIDEO_CAT_TOKENS):
        return "generated_video"
    if not has_any_category and src:
        return "live"
    if ext in _VIDEO_EXTS:
        return "generated_video"
    return "unknown"


def _is_live_action_shot(shot: Dict[str, Any], has_any_category: bool) -> bool:
    """Identify live-action / modern B-roll shots in a brand-neutral way."""
    return _classify_shot_role(shot, has_any_category) == "live"


def _extract_shot_times(shot: Dict[str, Any], fps: float) -> Optional[Tuple[float, float]]:
    t0 = None
    t1 = None
    for k in ("t0", "start", "start_sec", "in_sec", "timeline_start"):
        if shot.get(k) is not None and not isinstance(shot[k], bool):
            try:
                t0 = float(shot[k])
                break
            except (TypeError, ValueError):
                pass
    for k in ("t1", "end", "end_sec", "out_sec", "timeline_end"):
        if shot.get(k) is not None and not isinstance(shot[k], bool):
            try:
                t1 = float(shot[k])
                break
            except (TypeError, ValueError):
                pass
    if t0 is not None and t1 is None:
        for dk in ("dur_sec", "duration", "duration_sec"):
            if shot.get(dk) is not None and not isinstance(shot[dk], bool):
                try:
                    t1 = t0 + float(shot[dk])
                    break
                except (TypeError, ValueError):
                    pass
    if (t0 is None or t1 is None) and fps > 0:
        f0 = shot.get("f0")
        f1 = shot.get("f1")
        if f0 is not None and f1 is not None and not isinstance(f0, bool) and not isinstance(f1, bool):
            try:
                t0 = float(f0) / fps
                t1 = float(f1) / fps
            except (TypeError, ValueError):
                pass
    if t0 is None or t1 is None or t1 <= t0:
        return None
    return t0, t1


def _extract_shot_source_id(shot: Dict[str, Any]) -> str:
    """Resolve canonical underlying source identity (origin source preferred over sliced clip path)."""
    for opk in ("origin_source_path", "origin_path", "raw_source_path", "master_source_path"):
        v = shot.get(opk)
        if isinstance(v, str) and v.strip():
            raw = v.strip().replace("\\", "/")
            name = Path(raw).name
            return name if name else raw
    for oidk in ("origin_source_id", "source_id"):
        v = shot.get(oidk)
        if isinstance(v, str) and v.strip():
            return v.strip()
    for pk in ("src_path", "source_path", "media_path", "file", "asset_path", "source"):
        v = shot.get(pk)
        if isinstance(v, str) and v.strip():
            raw = v.strip().replace("\\", "/")
            # Normalize by filename when path looks like a file path so moved copies still dedup
            name = Path(raw).name
            return name if name else raw
    for kk in ("src_key", "asset_id", "media_id"):
        v = shot.get(kk)
        if isinstance(v, str) and v.strip():
            return v.strip()
    return ""


def _sample_video_gray_frame(
    video_path: Path,
    timestamp_sec: float,
    width: int = _FRAME_SAMPLE_W,
    height: int = _FRAME_SAMPLE_H,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> bytes:
    """Sample a single center-ROI blurred grayscale frame via ffmpeg (stdlib only)."""
    ts = max(0.0, float(timestamp_sec))
    fast = max(0.0, ts - 2.0)
    fine = ts - fast
    vf = (
        f"crop=iw*0.70:ih*0.56:iw*0.15:ih*0.22,"
        f"scale={width}:{height}:flags=area,"
        f"gblur=sigma=1.0,format=gray"
    )
    cmd = [
        "ffmpeg", "-v", "error",
        "-ss", f"{fast:.3f}",
        "-i", str(video_path),
        "-ss", f"{fine:.3f}",
        "-frames:v", "1",
        "-vf", vf,
        "-f", "rawvideo",
        "pipe:1",
    ]
    r = subprocess.run(cmd, capture_output=True, check=False, timeout=timeout_sec)
    expected = width * height
    if r.returncode != 0 or len(r.stdout) != expected:
        err = r.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(
            f"ffmpeg frame sample failed at {ts:.3f}s (rc={r.returncode}, bytes={len(r.stdout)}/{expected}): {err}"
        )
    return r.stdout


def _raw_frame_mad(a: bytes, b: bytes) -> float:
    if not a or len(a) != len(b):
        return 0.0
    return sum(abs(x - y) for x, y in zip(a, b)) / len(a)


def _pan_zoom_compensated_mad(
    a: bytes,
    b: bytes,
    width: int = _FRAME_SAMPLE_W,
    height: int = _FRAME_SAMPLE_H,
) -> Tuple[float, Tuple[float, float, float]]:
    """Compute minimum residual MAD after global 2D translation + uniform zoom (detects Ken Burns stills)."""
    mx = max(4, width // 6)
    my = max(3, height // 6)
    cx = width / 2.0
    cy = height / 2.0

    def eval_mad(dx: float, dy: float, sc: float, step: int) -> float:
        total = 0.0
        cnt = 0
        for y in range(my, height - my, step):
            fy = (y - cy) * sc + cy + dy
            y0 = int(fy)
            if y0 < 0 or y0 >= height - 1:
                return 255.0
            wy = fy - y0
            ra = y * width
            r0 = y0 * width
            r1 = r0 + width
            for x in range(mx, width - mx, step):
                fx = (x - cx) * sc + cx + dx
                x0 = int(fx)
                if x0 < 0 or x0 >= width - 1:
                    return 255.0
                wx = fx - x0
                bv = (
                    (b[r0 + x0] * (1.0 - wx) + b[r0 + x0 + 1] * wx) * (1.0 - wy)
                    + (b[r1 + x0] * (1.0 - wx) + b[r1 + x0 + 1] * wx) * wy
                )
                total += abs(a[ra + x] - bv)
                cnt += 1
        return (total / cnt) if cnt else 255.0

    max_dx = max(4, mx - 2)
    max_dy = max(3, my - 2)
    best = 255.0
    bp = (0.0, 0.0, 1.0)
    dx_grid = list(range(-max_dx, max_dx + 1, 4))
    if 0 not in dx_grid:
        dx_grid.append(0)
    dy_grid = list(range(-max_dy, max_dy + 1, 4))
    if 0 not in dy_grid:
        dy_grid.append(0)

    for si in range(82, 121, 4):
        sc = si / 100.0
        for dy in dy_grid:
            for dx in dx_grid:
                v = eval_mad(float(dx), float(dy), sc, step=4)
                if v < best:
                    best = v
                    bp = (float(dx), float(dy), sc)

    dx, dy, sc = bp
    for d_step, s_step, st in ((2.0, 0.02, 2), (1.0, 0.01, 2), (0.5, 0.005, 1)):
        improved = True
        while improved:
            improved = False
            cur = eval_mad(dx, dy, sc, step=st)
            for ndx, ndy, nsc in (
                (dx + d_step, dy, sc), (dx - d_step, dy, sc),
                (dx, dy + d_step, sc), (dx, dy - d_step, sc),
                (dx, dy, sc + s_step), (dx, dy, sc - s_step),
            ):
                if abs(ndx) > max_dx + 1 or abs(ndy) > max_dy + 1 or nsc < 0.78 or nsc > 1.25:
                    continue
                v = eval_mad(ndx, ndy, nsc, step=st)
                if v + 1e-4 < cur:
                    dx, dy, sc, cur = ndx, ndy, nsc, v
                    improved = True

    final_mad = eval_mad(dx, dy, sc, step=1)
    return round(final_mad, 3), (round(dx, 2), round(dy, 2), round(sc, 3))


def check_g8_live_motion_dedup(
    timeline_path: Optional[Path] = None,
    video_path: Optional[Path] = None,
    max_source_reuse: int = DEFAULT_MAX_SOURCE_REUSE,
    min_reuse_gap_sec: float = DEFAULT_MIN_REUSE_GAP_SEC,
    min_live_mad: float = DEFAULT_MIN_LIVE_MAD,
    frame_sampler: Optional[Callable[[Path, float], bytes]] = None,
) -> Dict[str, Any]:
    """G8: Verify live-action source dedup (reuse count & gap) and real pixel motion via ffmpeg."""
    if timeline_path is None:
        return {
            "gate": "G8_live_motion_and_dedup",
            "status": SKIP,
            "summary": "skipped (--timeline not set)",
            "gaps": [],
            "metrics": {"checked": False},
        }

    if not timeline_path.exists() or not timeline_path.is_file():
        return {
            "gate": "G8_live_motion_and_dedup",
            "status": FAIL,
            "summary": f"timeline file not found: {timeline_path}",
            "gaps": [f"G8: timeline JSON does not exist: {timeline_path}"],
            "metrics": {"checked": True, "timeline": str(timeline_path)},
        }

    try:
        raw_tl = _load_json(timeline_path)
    except Exception as exc:
        return {
            "gate": "G8_live_motion_and_dedup",
            "status": FAIL,
            "summary": f"invalid timeline JSON: {exc}",
            "gaps": [f"G8: failed to parse timeline JSON: {exc}"],
            "metrics": {"checked": True, "timeline": str(timeline_path)},
        }

    entries, fps = _extract_timeline_entries(raw_tl)
    if not entries:
        return {
            "gate": "G8_live_motion_and_dedup",
            "status": FAIL,
            "summary": "timeline contains zero shots/clips",
            "gaps": ["G8: timeline JSON contains no valid shot/clip entries"],
            "metrics": {"checked": True, "timeline": str(timeline_path)},
        }

    has_any_cat = any(
        any(r.get(k) is not None for k in ("cat", "category", "type", "kind", "shot_type", "track", "is_live_action", "live_action"))
        for r in entries
    )

    all_shots: List[Dict[str, Any]] = []
    live_shots: List[Dict[str, Any]] = []
    generated_shots: List[Dict[str, Any]] = []
    aroll_shots: List[Dict[str, Any]] = []
    card_shots: List[Dict[str, Any]] = []

    for idx, row in enumerate(entries):
        times = _extract_shot_times(row, fps)
        if times is None:
            continue
        t0, t1 = times
        role = _classify_shot_role(row, has_any_cat)
        sid = str(row.get("shot_id") or row.get("id") or row.get("name") or f"shot_{idx + 1}")
        src_id = _extract_shot_source_id(row)
        rec = {
            "idx": idx,
            "shot_id": sid,
            "role": role,
            "cat": str(row.get("cat") or row.get("category") or ""),
            "source_id": src_id,
            "t0": round(t0, 3),
            "t1": round(t1, 3),
            "dur_sec": round(t1 - t0, 3),
        }
        all_shots.append(rec)
        if role == "live":
            live_shots.append(rec)
        elif role == "generated_video":
            generated_shots.append(rec)
        elif role == "aroll":
            aroll_shots.append(rec)
        elif role == "card":
            card_shots.append(rec)

    all_shots.sort(key=lambda x: (x["t0"], x["idx"]))
    dedup_shots = [s for s in all_shots if s["role"] in ("live", "generated_video")]

    gaps: List[str] = []

    # 1) Back-to-back consecutive same-source repeat check across ALL non-card video sources
    #    (live/modern, generated/ancient/flow_i2v, and presenter aroll; regardless of src_t0/src_t1 slicing)
    consecutive_violations: List[Dict[str, Any]] = []
    for i in range(len(all_shots) - 1):
        prev_s = all_shots[i]
        next_s = all_shots[i + 1]
        if prev_s["role"] not in ("live", "generated_video", "aroll"):
            continue
        if next_s["role"] not in ("live", "generated_video", "aroll"):
            continue
        gap_sec = round(next_s["t0"] - prev_s["t1"], 3)
        if prev_s["source_id"] and prev_s["source_id"] == next_s["source_id"] and gap_sec <= 1.0:
            consecutive_violations.append(
                {
                    "source_id": prev_s["source_id"],
                    "pair": f"{prev_s['shot_id']}->{next_s['shot_id']}",
                    "prev_role": prev_s["role"],
                    "next_role": next_s["role"],
                    "prev_t1": prev_s["t1"],
                    "next_t0": next_s["t0"],
                    "gap_sec": gap_sec,
                }
            )

    if consecutive_violations:
        detail = ", ".join(f"{v['source_id']}[{v['pair']}]" for v in consecutive_violations[:8])
        gaps.append(
            f"G8: {len(consecutive_violations)} consecutive same-source repeat(s) detected "
            f"(consecutive_same_source must be 0): {detail}"
        )

    # 2) Global source reuse frequency (<= max_source_reuse) & min reuse gap (>= min_reuse_gap_sec)
    #    across all non-card, non-aroll video sources (modern live-action + ancient/flow generated video)
    by_source: Dict[str, List[Dict[str, Any]]] = {}
    for s in dedup_shots:
        if s["source_id"]:
            by_source.setdefault(s["source_id"], []).append(s)

    reuse_count_violations: List[Dict[str, Any]] = []
    reuse_gap_violations: List[Dict[str, Any]] = []
    for src_id, occs in sorted(by_source.items()):
        occs_sorted = sorted(occs, key=lambda x: (x["t0"], x["idx"]))
        roles_used = sorted({o["role"] for o in occs_sorted})
        if len(occs_sorted) > max_source_reuse:
            reuse_count_violations.append(
                {
                    "source_id": src_id,
                    "count": len(occs_sorted),
                    "max_allowed": max_source_reuse,
                    "roles": roles_used,
                    "shots": [o["shot_id"] for o in occs_sorted],
                }
            )
        for i in range(len(occs_sorted) - 1):
            prev_s = occs_sorted[i]
            next_s = occs_sorted[i + 1]
            gap_sec = round(next_s["t0"] - prev_s["t1"], 3)
            if gap_sec < min_reuse_gap_sec - 1e-6:
                reuse_gap_violations.append(
                    {
                        "source_id": src_id,
                        "pair": f"{prev_s['shot_id']}->{next_s['shot_id']}",
                        "roles": roles_used,
                        "gap_sec": gap_sec,
                        "min_required_sec": min_reuse_gap_sec,
                    }
                )

    if reuse_count_violations:
        detail = ", ".join(f"{v['source_id']}({v['count']}x)" for v in reuse_count_violations[:8])
        gaps.append(
            f"G8: {len(reuse_count_violations)} video source(s) exceed max_source_reuse={max_source_reuse}: {detail}"
        )
    if reuse_gap_violations:
        detail = ", ".join(f"{v['source_id']}[{v['pair']}={v['gap_sec']}s]" for v in reuse_gap_violations[:8])
        gaps.append(
            f"G8: {len(reuse_gap_violations)} source reuse gap(s) < {min_reuse_gap_sec}s: {detail}"
        )

    # 3) Real pixel motion check on --video for live-action shots (fail-closed if --video missing)
    sampler = frame_sampler or _sample_video_gray_frame
    motion_measurements: List[Dict[str, Any]] = []
    static_violations: List[Dict[str, Any]] = []
    skipped_short = 0

    if not dedup_shots:
        gaps.append("G8: zero non-card video shots (live-action or generated/flow) identified in timeline")
    elif live_shots:
        if video_path is None:
            gaps.append("G8: missing --video MP4 required for real live-motion pixel verification (fail-closed)")
        elif not video_path.exists() or not video_path.is_file():
            gaps.append(f"G8: --video file does not exist: {video_path}")
        else:
            for s in live_shots:
                dur = s["dur_sec"]
                if dur < DEFAULT_LIVE_SAMPLE_MIN_DUR:
                    skipped_short += 1
                    continue
                ts0 = s["t0"] + dur * 0.15
                ts1 = s["t0"] + dur * 0.50
                ts2 = s["t0"] + dur * 0.85
                try:
                    f0 = sampler(video_path, ts0)
                    f1 = sampler(video_path, ts1)
                    f2 = sampler(video_path, ts2)
                except Exception as exc:
                    gaps.append(f"G8: fail-closed frame sampling error on {s['shot_id']}: {exc}")
                    break
                raw01 = _raw_frame_mad(f0, f1)
                raw12 = _raw_frame_mad(f1, f2)
                raw02 = _raw_frame_mad(f0, f2)
                raw_max = round(max(raw01, raw12, raw02), 3)
                if raw_max < min_live_mad:
                    comp02 = round(raw02, 3)
                    transform = (0.0, 0.0, 1.0)
                else:
                    comp02, transform = _pan_zoom_compensated_mad(f0, f2)
                effective_mad = round(min(raw_max, comp02), 3)
                rec = {
                    "shot_id": s["shot_id"],
                    "source_id": s["source_id"],
                    "t0": s["t0"],
                    "t1": s["t1"],
                    "raw_mad_max": raw_max,
                    "compensated_mad_02": comp02,
                    "effective_mad": effective_mad,
                    "best_pan_zoom": list(transform),
                    "is_static": effective_mad < min_live_mad,
                }
                motion_measurements.append(rec)
                if rec["is_static"]:
                    static_violations.append(rec)

            if static_violations:
                detail = ", ".join(
                    f"{v['shot_id']}({v['source_id']}: raw={v['raw_mad_max']}, comp={v['compensated_mad_02']})"
                    for v in static_violations[:6]
                )
                gaps.append(
                    f"G8: {len(static_violations)} static/Ken-Burns-still live shot(s) below min_live_mad={min_live_mad}: {detail}"
                )

    status = PASS if not gaps else FAIL
    return {
        "gate": "G8_live_motion_and_dedup",
        "status": status,
        "summary": (
            f"video_shots={len(dedup_shots)} (live={len(live_shots)}, gen={len(generated_shots)}, aroll={len(aroll_shots)}), "
            f"unique_sources={len(by_source)}, consec=0, reuse_over=0, gap_under=0, static=0 (min_live_mad={min_live_mad})"
            if status == PASS
            else f"{len(gaps)} video-dedup/motion failure(s) "
                 f"(consec={len(consecutive_violations)}, reuse_over={len(reuse_count_violations)}, "
                 f"gap_under={len(reuse_gap_violations)}, static={len(static_violations)})"
        ),
        "gaps": gaps,
        "metrics": {
            "checked": True,
            "timeline": str(timeline_path),
            "video": str(video_path) if video_path else None,
            "live_shot_count": len(live_shots),
            "generated_video_shot_count": len(generated_shots),
            "non_card_video_shot_count": len(dedup_shots),
            "aroll_shot_count": len(aroll_shots),
            "card_shot_count": len(card_shots),
            "unique_source_count": len(by_source),
            "sampled_motion_shots": len(motion_measurements),
            "skipped_short_shots": skipped_short,
            "max_source_reuse": max_source_reuse,
            "min_reuse_gap_sec": min_reuse_gap_sec,
            "min_live_mad": min_live_mad,
            "consecutive_same_source_count": len(consecutive_violations),
            "consecutive_same_source_violations": consecutive_violations,
            "reuse_count_violations": reuse_count_violations,
            "reuse_gap_violations": reuse_gap_violations,
            "static_violations": static_violations,
            "motion_measurements": motion_measurements,
        },
    }


def _parse_ffprobe_rate(rate_str: Any) -> Optional[float]:
    """Parse ffprobe frame-rate fraction string such as '30/1' or '30000/1001'."""
    if not isinstance(rate_str, str):
        return None
    s = rate_str.strip()
    if not s:
        return None
    try:
        if "/" in s:
            num_s, den_s = s.split("/", 1)
            num = float(num_s)
            den = float(den_s)
            if den <= 0.0 or num <= 0.0:
                return None
            return num / den
        val = float(s)
        return val if val > 0.0 else None
    except (TypeError, ValueError, ZeroDivisionError):
        return None


def _probe_video_stream_info(video_path: Path, timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC) -> Dict[str, Any]:
    """Probe primary video stream geometry, fps, codec, and duration via ffprobe."""
    cmd = [
        "ffprobe", "-v", "error",
        "-select_streams", "v:0",
        "-show_entries", "stream=codec_name,width,height,r_frame_rate,avg_frame_rate,duration",
        "-show_entries", "format=duration",
        "-of", "json",
        str(video_path),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
    if r.returncode != 0:
        raise RuntimeError(f"ffprobe stream probe failed (rc={r.returncode}): {r.stderr.strip()}")
    try:
        data = json.loads(r.stdout)
    except Exception as exc:
        raise RuntimeError(f"failed to parse ffprobe JSON: {exc}") from exc

    streams = data.get("streams") if isinstance(data.get("streams"), list) else []
    if not streams or not isinstance(streams[0], dict):
        raise RuntimeError("no primary video stream found in file")
    st = streams[0]
    fmt = data.get("format") if isinstance(data.get("format"), dict) else {}

    dur = _as_optional_float(fmt.get("duration"))
    if dur is None or dur <= 0.0:
        dur = _as_optional_float(st.get("duration"))
    if dur is None or dur <= 0.0:
        raise RuntimeError(f"non-positive or missing video duration: {dur!r}")

    w = int(st.get("width") or 0)
    h = int(st.get("height") or 0)
    if w <= 0 or h <= 0:
        raise RuntimeError(f"invalid video dimensions: {w}x{h}")

    fps = _parse_ffprobe_rate(st.get("avg_frame_rate")) or _parse_ffprobe_rate(st.get("r_frame_rate"))
    codec = str(st.get("codec_name") or "").strip()
    return {
        "duration_sec": float(dur),
        "width": w,
        "height": h,
        "fps": round(fps, 4) if fps is not None else None,
        "codec_name": codec,
    }


def _probe_video_duration(video_path: Path, timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC) -> float:
    """Return video duration in seconds via ffprobe (fail-closed on error)."""
    cmd = [
        "ffprobe", "-v", "error",
        "-show_entries", "format=duration",
        "-of", "default=noprint_wrappers=1:nokey=1",
        str(video_path),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
    if r.returncode != 0:
        raise RuntimeError(f"ffprobe failed (rc={r.returncode}): {r.stderr.strip()}")
    val = float(r.stdout.strip())
    if val <= 0.0:
        raise RuntimeError(f"non-positive video duration: {val}")
    return val


def parse_corner_zoom_times(raw: Optional[Union[str, List[float], Tuple[float, ...]]]) -> List[float]:
    """Parse comma-separated timestamp string (or float list) into validated non-negative seconds."""
    if raw is None:
        return []
    items: List[Any]
    if isinstance(raw, str):
        items = [tok.strip() for tok in re.split(r"[,;]+", raw) if tok.strip()]
    elif isinstance(raw, (list, tuple)):
        items = list(raw)
    else:
        raise ValueError(f"unsupported corner_zoom_times type: {type(raw).__name__}")
    if not items:
        raise ValueError("corner_zoom_times contains no timestamps")
    out: List[float] = []
    for tok in items:
        if isinstance(tok, bool):
            raise ValueError(f"invalid boolean timestamp: {tok!r}")
        try:
            val = float(tok)
        except (TypeError, ValueError) as exc:
            raise ValueError(f"invalid numeric timestamp {tok!r}") from exc
        if not math.isfinite(val) or val < 0.0:
            raise ValueError(f"timestamp must be finite and >= 0 (got {val!r})")
        out.append(round(val, 4))
    return out


def generate_corner_zoom_sheet(
    video_path: Path,
    timestamps: List[float],
    out_path: Path,
    crop_w: int = DEFAULT_CORNER_CROP_W,
    crop_h: int = DEFAULT_CORNER_CROP_H,
    border_px: int = DEFAULT_CORNER_BORDER_PX,
    gap_px: int = DEFAULT_CORNER_GAP_PX,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Dict[str, Any]:
    """Extract 1 exact frame per timestamp and stitch 1:1 native-pixel 240x180 corners with color borders.

    Layout per row (1 row per timestamp, stacked vertically):
      [OVERVIEW (white #E5E5EA) | TL 1:1 (red #FF3B30) | TR 1:1 (green #34C759)
       | BL 1:1 (blue #007AFF) | BR 1:1 (yellow #FFCC00)]
    Corner crops are strictly 1:1 native pixels with outer-only colored pad borders
    (zero scaling, zero pixel occlusion).
    """
    if not video_path.exists() or not video_path.is_file():
        raise FileNotFoundError(f"video file does not exist: {video_path}")
    if not timestamps:
        raise ValueError("timestamps must not be empty")
    if crop_w <= 0 or crop_h <= 0 or border_px < 0 or gap_px < 0:
        raise ValueError("invalid crop/border/gap dimensions")

    info = _probe_video_stream_info(video_path, timeout_sec=timeout_sec)
    vw, vh, dur = info["width"], info["height"], info["duration_sec"]
    for t in timestamps:
        if t > dur + 1e-6:
            raise ValueError(f"corner-zoom timestamp {t}s exceeds video duration {dur:.3f}s")

    cw = min(int(crop_w), vw)
    ch = min(int(crop_h), vh)
    cell_w = cw + 2 * (border_px + gap_px)
    cell_h = ch + 2 * (border_px + gap_px)
    inner_w = cw + 2 * border_px
    inner_h = ch + 2 * border_px

    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists():
        try:
            out_path.unlink()
        except OSError:
            pass

    cmd: List[str] = ["ffmpeg", "-y", "-v", "error"]
    fc_parts: List[str] = []
    row_labels: List[str] = []
    for idx, ts in enumerate(timestamps):
        seek_t = min(ts, max(0.0, dur - 0.05)) if dur > 0.05 else 0.0
        cmd.extend(["-ss", f"{seek_t:.3f}", "-i", str(video_path)])
        fc_parts.append(
            f"[{idx}:v]trim=end_frame=1,setpts=PTS-STARTPTS,"
            f"split=5[ov{idx}][tl{idx}][tr{idx}][bl{idx}][br{idx}]"
        )
        fc_parts.append(
            f"[ov{idx}]scale={cw}:{ch}:force_original_aspect_ratio=decrease,"
            f"pad={cw}:{ch}:(ow-iw)/2:(oh-ih)/2:color=0x101010,"
            f"pad={inner_w}:{inner_h}:{border_px}:{border_px}:color=0xE5E5EA,"
            f"pad={cell_w}:{cell_h}:{gap_px}:{gap_px}:color=0x181818[p_ov{idx}]"
        )
        fc_parts.append(
            f"[tl{idx}]crop={cw}:{ch}:0:0,"
            f"pad={inner_w}:{inner_h}:{border_px}:{border_px}:color=0xFF3B30,"
            f"pad={cell_w}:{cell_h}:{gap_px}:{gap_px}:color=0x181818[p_tl{idx}]"
        )
        fc_parts.append(
            f"[tr{idx}]crop={cw}:{ch}:iw-{cw}:0,"
            f"pad={inner_w}:{inner_h}:{border_px}:{border_px}:color=0x34C759,"
            f"pad={cell_w}:{cell_h}:{gap_px}:{gap_px}:color=0x181818[p_tr{idx}]"
        )
        fc_parts.append(
            f"[bl{idx}]crop={cw}:{ch}:0:ih-{ch},"
            f"pad={inner_w}:{inner_h}:{border_px}:{border_px}:color=0x007AFF,"
            f"pad={cell_w}:{cell_h}:{gap_px}:{gap_px}:color=0x181818[p_bl{idx}]"
        )
        fc_parts.append(
            f"[br{idx}]crop={cw}:{ch}:iw-{cw}:ih-{ch},"
            f"pad={inner_w}:{inner_h}:{border_px}:{border_px}:color=0xFFCC00,"
            f"pad={cell_w}:{cell_h}:{gap_px}:{gap_px}:color=0x181818[p_br{idx}]"
        )
        fc_parts.append(
            f"[p_ov{idx}][p_tl{idx}][p_tr{idx}][p_bl{idx}][p_br{idx}]hstack=inputs=5[row{idx}]"
        )
        row_labels.append(f"[row{idx}]")

    if len(row_labels) == 1:
        map_lbl = row_labels[0]
    else:
        fc_parts.append("".join(row_labels) + f"vstack=inputs={len(row_labels)}[outv]")
        map_lbl = "[outv]"

    cmd.extend(["-filter_complex", ";".join(fc_parts), "-map", map_lbl, "-frames:v", "1"])
    if out_path.suffix.lower() != ".png":
        cmd.extend(["-q:v", "2"])
    cmd.append(str(out_path))

    r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
    if r.returncode != 0 or not out_path.exists():
        raise RuntimeError(f"ffmpeg corner-zoom generation failed (rc={r.returncode}): {r.stderr.strip()}")

    fmt, out_w, out_h = read_image_dimensions(out_path)
    expected_w = 5 * cell_w
    expected_h = len(timestamps) * cell_h
    if out_w != expected_w or out_h != expected_h:
        raise RuntimeError(
            f"corner-zoom image dimensions mismatch: got {out_w}x{out_h}, expected {expected_w}x{expected_h}"
        )

    return {
        "path": str(out_path),
        "ok": True,
        "format": fmt,
        "width": out_w,
        "height": out_h,
        "expected_width": expected_w,
        "expected_height": expected_h,
        "crop_size": [cw, ch],
        "source_resolution": [vw, vh],
        "timestamps": list(timestamps),
        "corner_color_legend": dict(_CORNER_COLOR_LEGEND),
        "size_bytes": out_path.stat().st_size,
        "sha256": _sha256_file(out_path),
    }


def check_g9_contact_sheets(
    video_path: Optional[Path] = None,
    contact_sheet_out: Optional[Path] = None,
    min_width: int = DEFAULT_SHEET_MIN_W,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
    corner_zoom_times: Optional[Union[str, List[float], Tuple[float, ...]]] = None,
    corner_zoom_out: Optional[Path] = None,
) -> Dict[str, Any]:
    """G9: Generate & validate mandatory 30f/12s review contact sheets and optional 1:1 corner-zoom sheet."""
    want_sheets = contact_sheet_out is not None
    want_corners = (corner_zoom_times is not None) or (corner_zoom_out is not None)

    if not want_sheets and not want_corners:
        return {
            "gate": "G9_review_contact_sheets",
            "status": SKIP,
            "summary": "skipped (--contact-sheet-out not set)",
            "gaps": [],
            "metrics": {"checked": False},
        }

    gaps: List[str] = []
    if video_path is None:
        return {
            "gate": "G9_review_contact_sheets",
            "status": FAIL,
            "summary": "missing --video for G9 visual review generation",
            "gaps": ["G9: --contact-sheet-out / --corner-zoom-* requires --video MP4 (fail-closed)"],
            "metrics": {
                "checked": True,
                "out_dir": str(contact_sheet_out) if contact_sheet_out else None,
                "corner_zoom_out": str(corner_zoom_out) if corner_zoom_out else None,
            },
        }
    if not video_path.exists() or not video_path.is_file():
        return {
            "gate": "G9_review_contact_sheets",
            "status": FAIL,
            "summary": f"video not found: {video_path}",
            "gaps": [f"G9: --video file does not exist: {video_path}"],
            "metrics": {
                "checked": True,
                "video": str(video_path),
                "out_dir": str(contact_sheet_out) if contact_sheet_out else None,
                "corner_zoom_out": str(corner_zoom_out) if corner_zoom_out else None,
            },
        }

    dur: Optional[float] = None
    sheets_meta: Dict[str, Any] = {}
    if want_sheets and contact_sheet_out is not None:
        try:
            dur = _probe_video_duration(video_path, timeout_sec=timeout_sec)
        except Exception as exc:
            gaps.append(f"G9: failed to probe video duration: {exc}")
        else:
            try:
                contact_sheet_out.mkdir(parents=True, exist_ok=True)
            except OSError as exc:
                gaps.append(f"G9: failed to create --contact-sheet-out directory: {exc}")
            else:
                sheet_30 = contact_sheet_out / "contact_sheet_30f.jpg"
                sheet_12s = contact_sheet_out / "first_12s_grid.jpg"

                fps_30 = 30.0 / max(dur, 0.1)
                first_window = min(12.0, dur)
                fps_12 = 1.0 if dur >= 12.0 else (12.0 / max(dur, 0.1))

                jobs = [
                    (
                        "full_30f_5x6",
                        sheet_30,
                        [
                            "ffmpeg", "-y", "-v", "error", "-i", str(video_path),
                            "-vf", (
                                f"fps={fps_30:.6f},"
                                f"scale=384:216:force_original_aspect_ratio=decrease,"
                                f"pad=384:216:(ow-iw)/2:(oh-ih)/2,"
                                f"tile=5x6"
                            ),
                            "-frames:v", "1", "-q:v", "3", str(sheet_30),
                        ],
                    ),
                    (
                        "first_12s_4x3",
                        sheet_12s,
                        [
                            "ffmpeg", "-y", "-v", "error", "-i", str(video_path),
                            "-t", f"{first_window:.3f}",
                            "-vf", (
                                f"fps={fps_12:.6f},"
                                f"scale=480:270:force_original_aspect_ratio=decrease,"
                                f"pad=480:270:(ow-iw)/2:(oh-ih)/2,"
                                f"tile=4x3"
                            ),
                            "-frames:v", "1", "-q:v", "3", str(sheet_12s),
                        ],
                    ),
                ]

                for label, out_path, cmd in jobs:
                    if out_path.exists():
                        try:
                            out_path.unlink()
                        except OSError:
                            pass
                    try:
                        r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
                    except Exception as exc:
                        gaps.append(f"G9: ffmpeg failed generating {label}: {exc}")
                        sheets_meta[label] = {"path": str(out_path), "ok": False, "error": str(exc)}
                        continue
                    if r.returncode != 0 or not out_path.exists():
                        gaps.append(f"G9: ffmpeg did not produce {label} (rc={r.returncode}): {r.stderr.strip()}")
                        sheets_meta[label] = {"path": str(out_path), "ok": False, "returncode": r.returncode}
                        continue
                    try:
                        fmt, w, h = read_image_dimensions(out_path)
                    except Exception as exc:
                        gaps.append(f"G9: generated {label} failed image integrity check: {exc}")
                        sheets_meta[label] = {"path": str(out_path), "ok": False, "error": str(exc)}
                        continue
                    ok = (w >= min_width and h > 0)
                    if not ok:
                        gaps.append(f"G9: {label} width {w}px < required {min_width}px ({w}x{h})")
                    sheets_meta[label] = {
                        "path": str(out_path),
                        "ok": ok,
                        "format": fmt,
                        "width": w,
                        "height": h,
                        "size_bytes": out_path.stat().st_size,
                        "sha256": _sha256_file(out_path),
                    }

    corner_meta: Optional[Dict[str, Any]] = None
    if want_corners:
        if corner_zoom_times is None or (isinstance(corner_zoom_times, str) and not corner_zoom_times.strip()):
            gaps.append("G9: --corner-zoom-out requires --corner-zoom-times (fail-closed)")
            corner_meta = {"ok": False, "error": "missing --corner-zoom-times"}
        elif corner_zoom_out is None:
            gaps.append("G9: --corner-zoom-times requires --corner-zoom-out (fail-closed)")
            corner_meta = {"ok": False, "error": "missing --corner-zoom-out"}
        else:
            try:
                parsed_ts = parse_corner_zoom_times(corner_zoom_times)
                corner_meta = generate_corner_zoom_sheet(
                    video_path=video_path,
                    timestamps=parsed_ts,
                    out_path=corner_zoom_out,
                    timeout_sec=timeout_sec,
                )
            except Exception as exc:
                gaps.append(f"G9: 1:1 corner-zoom generation failed: {exc}")
                corner_meta = {"path": str(corner_zoom_out), "ok": False, "error": str(exc)}

    status = PASS if not gaps else FAIL
    summary_parts: List[str] = []
    if want_sheets and status == PASS:
        summary_parts.append(
            f"30f={sheets_meta.get('full_30f_5x6', {}).get('width')}x{sheets_meta.get('full_30f_5x6', {}).get('height')}, "
            f"12s={sheets_meta.get('first_12s_4x3', {}).get('width')}x{sheets_meta.get('first_12s_4x3', {}).get('height')}"
        )
    if want_corners and corner_meta and corner_meta.get("ok"):
        cw, ch = corner_meta["crop_size"]
        summary_parts.append(
            f"corner_zoom={corner_meta['width']}x{corner_meta['height']} "
            f"({len(corner_meta['timestamps'])}ts, {cw}x{ch} 1:1)"
        )

    metrics: Dict[str, Any] = {
        "checked": True,
        "video": str(video_path),
        "duration_sec": round(dur, 3) if dur is not None else None,
        "out_dir": str(contact_sheet_out) if contact_sheet_out else None,
        "min_width": min_width,
        "sheets": sheets_meta,
    }
    if want_corners:
        metrics["corner_zoom"] = corner_meta

    return {
        "gate": "G9_review_contact_sheets",
        "status": status,
        "summary": (
            ", ".join(summary_parts)
            if status == PASS and summary_parts
            else f"{len(gaps)} contact-sheet/corner-zoom generation failure(s)"
        ),
        "gaps": gaps,
        "metrics": metrics,
    }


class _WavPcmReader:
    """Minimal stdlib-only random-access WAV PCM/IEEE-Float reader (supports WAVE_FORMAT_EXTENSIBLE)."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self._fh = path.open("rb")
        try:
            hdr = self._fh.read(12)
            if len(hdr) < 12 or hdr[:4] != b"RIFF" or hdr[8:12] != b"WAVE":
                raise ValueError(f"not a valid RIFF/WAVE file: {path}")
            fmt_info: Optional[Tuple[int, int, int, int, int]] = None
            data_offset: Optional[int] = None
            data_size = 0
            file_size = path.stat().st_size
            while True:
                ch = self._fh.read(8)
                if len(ch) < 8:
                    break
                cid = ch[:4]
                csz = struct.unpack("<I", ch[4:8])[0]
                pos = self._fh.tell()
                if cid == b"fmt ":
                    if csz < 16:
                        raise ValueError(f"truncated fmt chunk ({csz}B): {path}")
                    raw = self._fh.read(min(csz, 64))
                    afmt, nch, sr, _br, balign, bps = struct.unpack("<HHIIHH", raw[:16])
                    eff_fmt = afmt
                    if afmt == 0xFFFE:
                        if len(raw) < 40:
                            raise ValueError(f"truncated WAVE_FORMAT_EXTENSIBLE fmt chunk: {path}")
                        eff_fmt = struct.unpack("<H", raw[24:26])[0]
                    fmt_info = (eff_fmt, nch, sr, balign, bps)
                elif cid == b"data":
                    data_offset = pos
                    data_size = min(csz, max(0, file_size - pos))
                    break
                next_pos = pos + csz + (csz & 1)
                if next_pos > file_size:
                    break
                self._fh.seek(next_pos)

            if fmt_info is None or data_offset is None:
                raise ValueError(f"WAV missing fmt or data chunk: {path}")
            eff_fmt, nch, sr, balign, bps = fmt_info
            if eff_fmt not in (1, 3):
                raise ValueError(f"unsupported WAV audio format {eff_fmt} (expected PCM=1 or IEEE_FLOAT=3): {path}")
            if eff_fmt == 1 and bps not in (16, 24, 32):
                raise ValueError(f"unsupported PCM bit depth {bps}: {path}")
            if eff_fmt == 3 and bps != 32:
                raise ValueError(f"unsupported IEEE_FLOAT bit depth {bps}: {path}")
            if nch <= 0 or sr <= 0 or balign <= 0:
                raise ValueError(f"invalid WAV geometry ch={nch} sr={sr} block_align={balign}: {path}")
            nframes = data_size // balign
            if nframes <= 0:
                raise ValueError(f"WAV has zero audio frames: {path}")

            self.audio_format = eff_fmt
            self.channels = nch
            self.sample_rate = sr
            self.block_align = balign
            self.bits_per_sample = bps
            self.data_offset = data_offset
            self.nframes = nframes
            self.duration_sec = nframes / float(sr)
        except Exception:
            self._fh.close()
            raise

    def close(self) -> None:
        if self._fh is not None and not self._fh.closed:
            self._fh.close()

    def __enter__(self) -> "_WavPcmReader":
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> None:
        self.close()

    def read_interleaved_floats(self, start_frame: int, end_frame: int) -> List[float]:
        f0 = max(0, min(self.nframes, int(start_frame)))
        f1 = max(f0, min(self.nframes, int(end_frame)))
        nf = f1 - f0
        if nf <= 0:
            return []
        self._fh.seek(self.data_offset + f0 * self.block_align)
        raw = self._fh.read(nf * self.block_align)
        bps = self.bits_per_sample
        fmt = self.audio_format
        if fmt == 1 and bps == 24:
            n_samp = len(raw) // 3
            if n_samp <= 0:
                return []
            b4 = bytearray(n_samp * 4)
            b4[1::4] = raw[0 : n_samp * 3 : 3]
            b4[2::4] = raw[1 : n_samp * 3 : 3]
            b4[3::4] = raw[2 : n_samp * 3 : 3]
            ints = struct.unpack(f"<{n_samp}i", b4)
            scale = 1.0 / 2147483648.0
            return [v * scale for v in ints]
        if fmt == 1 and bps == 16:
            n_samp = len(raw) // 2
            ints = struct.unpack(f"<{n_samp}h", raw[: n_samp * 2])
            scale = 1.0 / 32768.0
            return [v * scale for v in ints]
        if fmt == 1 and bps == 32:
            n_samp = len(raw) // 4
            ints = struct.unpack(f"<{n_samp}i", raw[: n_samp * 4])
            scale = 1.0 / 2147483648.0
            return [v * scale for v in ints]
        if fmt == 3 and bps == 32:
            n_samp = len(raw) // 4
            return list(struct.unpack(f"<{n_samp}f", raw[: n_samp * 4]))
        raise ValueError(f"unsupported WAV decoding fmt={fmt} bps={bps}")


def _samples_rms_dbfs(samples: List[float]) -> float:
    if not samples:
        return -240.0
    ms = sum(x * x for x in samples) / len(samples)
    return 20.0 * math.log10(math.sqrt(ms) + 1e-12)


def _measure_pcm_sync_point(
    bgm_rdr: _WavPcmReader,
    fx_rdr: _WavPcmReader,
    des_rdr: _WavPcmReader,
    target_sec: float,
    silent_peak_dbfs: float = DEFAULT_SFX_SILENT_PEAK_DBFS,
) -> Dict[str, Any]:
    """Independently measure SFX presence, onset/peak offset dt_sec, and SFX-over-BGM SNR from raw WAV PCM."""
    sr = bgm_rdr.sample_rate
    ch = fx_rdr.channels
    n_frames = min(bgm_rdr.nframes, fx_rdr.nframes, des_rdr.nframes)

    w0 = max(0, int(round((target_sec - 0.07) * sr)))
    w1 = min(n_frames, int(round((target_sec + 0.11) * sr)))
    hop = max(1, sr // 500)  # 2 ms
    nb = (w1 - w0) // hop
    if nb < 2:
        return {
            "present": False,
            "dt_sec": None,
            "measured_onset_sec": None,
            "measured_peak_sec": None,
            "sfx_peak_dbfs": -240.0,
            "sfx_rms20_dbfs": -240.0,
            "bgm_rms_dbfs": -240.0,
            "bgm_paused_at_point": True,
            "sfx_over_bgm_db": -999.0,
        }

    fx_seg = fx_rdr.read_interleaved_floats(w0, w1)
    des_seg = des_rdr.read_interleaved_floats(w0, w1)
    comb = [a + b for a, b in zip(fx_seg, des_seg)]

    hop_s = hop * ch
    r2_db: List[float] = []
    for bi in range(nb):
        sl = comb[bi * hop_s : (bi + 1) * hop_s]
        if not sl:
            r2_db.append(-240.0)
        else:
            ms = sum(x * x for x in sl) / len(sl)
            r2_db.append(20.0 * math.log10(math.sqrt(ms + 1e-12)))

    pk_i = max(range(len(r2_db)), key=lambda i: r2_db[i])
    pk_t = (w0 + pk_i * hop) / float(sr)
    pk2_db = r2_db[pk_i]

    e0 = max(w0, int(round((target_sec - 0.05) * sr)))
    e1 = min(w1, int(round((target_sec + 0.11) * sr)))
    off_s = (e0 - w0) * ch
    end_s = (e1 - w0) * ch
    ec = comb[off_s:end_s]
    sfx_pk = max((abs(x) for x in ec), default=0.0)
    sfx_pk_dbfs = 20.0 * math.log10(sfx_pk + 1e-12)

    hh20 = max(1, sr // 50)  # 20 ms
    hh20_s = hh20 * ch
    nb20 = (e1 - e0) // hh20
    if nb20 > 0:
        rmax = max(
            math.sqrt(sum(x * x for x in ec[i * hh20_s : (i + 1) * hh20_s]) / hh20_s)
            for i in range(nb20)
        )
        sfx_rms20 = 20.0 * math.log10(rmax + 1e-12)
    else:
        sfx_rms20 = _samples_rms_dbfs(ec)

    thr = max(pk2_db - 14.0, -44.0)
    on_t = pk_t
    for bi, val in enumerate(r2_db):
        if val >= thr:
            on_t = (w0 + bi * hop) / float(sr)
            break

    bgm_loc_seg = bgm_rdr.read_interleaved_floats(e0, e1)
    bgm_rms_loc = _samples_rms_dbfs(bgm_loc_seg)
    bgm_paused = bgm_rms_loc < -65.0
    if bgm_paused:
        b_pre = bgm_rdr.read_interleaved_floats(
            max(0, int((target_sec - 2.5) * sr)),
            max(1, int((target_sec - 0.8) * sr)),
        )
        b_post = bgm_rdr.read_interleaved_floats(
            min(n_frames - 1, int((target_sec + 0.8) * sr)),
            min(n_frames, int((target_sec + 2.5) * sr)),
        )
        bgm_ref_rms = max(_samples_rms_dbfs(b_pre), _samples_rms_dbfs(b_post))
    else:
        bgm_ref_rms = bgm_rms_loc

    present = sfx_pk_dbfs > silent_peak_dbfs
    dt_sec = round(min(abs(on_t - target_sec), abs(pk_t - target_sec)), 4) if present else None
    sfx_over_bgm = round(sfx_rms20 - bgm_ref_rms, 2)
    return {
        "present": present,
        "dt_sec": dt_sec,
        "measured_onset_sec": round(on_t, 3) if present else None,
        "measured_peak_sec": round(pk_t, 3) if present else None,
        "sfx_peak_dbfs": round(sfx_pk_dbfs, 2),
        "sfx_rms20_dbfs": round(sfx_rms20, 2),
        "bgm_rms_dbfs": round(bgm_rms_loc, 2),
        "bgm_paused_at_point": bgm_paused,
        "sfx_over_bgm_db": sfx_over_bgm,
    }


def _extract_edl_sha256(data: Dict[str, Any]) -> Optional[str]:
    """Extract edl_sha256 dependency fingerprint from top-level or standard nested blocks."""
    top_keys = ("edl_sha256", "edl_sha256_12", "timeline_sha256", "timeline_sha256_12")
    for k in top_keys:
        v = data.get(k)
        if isinstance(v, str) and v.strip():
            return v.strip().lower()
    for block_key in ("dependencies", "inputs", "source_edl", "edl", "summary", "sync_audit_summary", "provenance"):
        blk = data.get(block_key)
        if isinstance(blk, dict):
            for k in top_keys + ("sha256", "sha256_12"):
                v = blk.get(k)
                if isinstance(v, str) and v.strip():
                    return v.strip().lower()
    return None


def _as_optional_float(val: Any) -> Optional[float]:
    if val is None or isinstance(val, bool):
        return None
    try:
        return float(val)
    except (TypeError, ValueError):
        return None


def _extract_point_measurement(
    pt: Dict[str, Any],
    preferred_ver: Optional[str] = None,
) -> Dict[str, Any]:
    """Normalize a single SFX audit point across flat, measured, and versioned schemas."""
    m: Optional[Dict[str, Any]] = None
    if preferred_ver:
        cand = pt.get(f"{preferred_ver}_measured")
        if isinstance(cand, dict):
            m = cand
    if m is None:
        for mk in ("measured", "actual", "metrics"):
            if isinstance(pt.get(mk), dict):
                m = pt[mk]
                break

    def _pick(keys: Tuple[str, ...]) -> Any:
        if m is not None:
            for k in keys:
                if k in m and m[k] is not None:
                    return m[k]
        if preferred_ver:
            for k in keys:
                vk = f"{preferred_ver}_{k}"
                if vk in pt and pt[vk] is not None:
                    return pt[vk]
        for k in keys:
            if k in pt and pt[k] is not None:
                return pt[k]
        return None

    present_raw = _pick(("present", "sfx_present", "detected"))
    present = present_raw if isinstance(present_raw, bool) else None
    dt_sec = _as_optional_float(_pick(("dt_sec", "offset_sec", "sync_dt_sec", "abs_dt_sec")))
    sfx_peak_dbfs = _as_optional_float(_pick(("sfx_peak_dbfs", "peak_dbfs")))
    sfx_over_bgm_db = _as_optional_float(
        _pick(("sfx_rms20_over_bgm_rms_db", "sfx_over_bgm_db", "rms_over_bgm_db", "snr_over_bgm_db"))
    )
    target_sec = _as_optional_float(pt.get("target_sec") if pt.get("target_sec") is not None else pt.get("t_sec"))
    return {
        "id": str(pt.get("id") or pt.get("point_id") or pt.get("name") or "point"),
        "shot_id": str(pt.get("shot_id") or "").strip(),
        "target_sec": target_sec,
        "present": present,
        "dt_sec": dt_sec,
        "sfx_peak_dbfs": sfx_peak_dbfs,
        "sfx_over_bgm_db": sfx_over_bgm_db,
    }


def _extract_sfx_audit_points(
    data: Dict[str, Any],
    version_key: Optional[str] = None,
) -> Tuple[List[Dict[str, Any]], Optional[Dict[str, Any]]]:
    """Extract normalized audit points and optional summary object from an audit or mix QA JSON."""
    doc_ver = str(data.get("version") or "").strip() or None
    preferred_ver = version_key.strip() if isinstance(version_key, str) and version_key.strip() else doc_ver

    summary_obj: Optional[Dict[str, Any]] = None
    for sk in ("sync_audit_summary", "summary"):
        if isinstance(data.get(sk), dict):
            s = data[sk]
            if any(
                k in s
                for k in (
                    "total_audited_points", "max_dt_sec", "min_sfx_rms20_over_bgm_db",
                    "min_sfx_over_bgm_db", "silent_points", "all_dt_pass_le_0_05s",
                    "all_audibility_pass_ge_4db",
                )
            ):
                summary_obj = s
                break

    raw_points: Optional[List[Dict[str, Any]]] = None
    for pk in ("detailed_points", "points", "audit_points", "sync_points", "anchors"):
        if isinstance(data.get(pk), list):
            raw_points = [x for x in data[pk] if isinstance(x, dict)]
            break

    if raw_points is None:
        for ck in ("per_card", "per_card_v2_vs_v3", "cards"):
            cards_obj = data.get(ck)
            if isinstance(cards_obj, dict):
                collected: List[Dict[str, Any]] = []
                for card_id, cval in cards_obj.items():
                    if isinstance(cval, dict) and isinstance(cval.get("points"), list):
                        for p in cval["points"]:
                            if isinstance(p, dict):
                                pc = dict(p)
                                pc.setdefault("shot_id", str(card_id))
                                collected.append(pc)
                if collected:
                    raw_points = collected
                    break

    points: List[Dict[str, Any]] = []
    if raw_points:
        for idx, pt in enumerate(raw_points):
            norm = _extract_point_measurement(pt, preferred_ver=preferred_ver)
            if norm["id"] == "point":
                norm["id"] = f"point_{idx + 1}"
            points.append(norm)
    return points, summary_obj


def _extract_edl_card_anchors(edl_data: Any) -> List[Dict[str, Any]]:
    """Extract AE/graphic card shot entry timestamps from an EDL/timeline JSON."""
    entries, fps = _extract_timeline_entries(edl_data)
    if not entries:
        return []
    has_any_cat = any(
        any(r.get(k) is not None for k in ("cat", "category", "type", "kind", "shot_type", "track", "is_live_action", "live_action"))
        for r in entries
    )
    anchors: List[Dict[str, Any]] = []
    for idx, row in enumerate(entries):
        if _classify_shot_role(row, has_any_cat) != "card":
            continue
        times = _extract_shot_times(row, fps)
        if times is None:
            continue
        sid = str(row.get("shot_id") or row.get("id") or row.get("name") or f"card_{idx + 1}")
        anchors.append({"id": f"EDL_CARD_{sid}_enter", "shot_id": sid, "target_sec": round(times[0], 3)})
    return anchors


def _locate_stem_wav(stems_dir: Path, candidates: Tuple[str, ...]) -> Optional[Path]:
    for name in candidates:
        p = stems_dir / name
        if p.exists() and p.is_file():
            return p
    return None


def check_g10_av_dependency_and_sfx_sync(
    edl_path: Optional[Path] = None,
    sfx_audit_path: Optional[Path] = None,
    mix_qa_path: Optional[Path] = None,
    stems_dir: Optional[Path] = None,
    require_av_sync: bool = False,
    max_sfx_dt_sec: float = DEFAULT_MAX_SFX_DT_SEC,
    min_sfx_over_bgm_db: float = DEFAULT_MIN_SFX_OVER_BGM_DB,
    audit_version_key: Optional[str] = None,
) -> Dict[str, Any]:
    """G10: Verify EDL->Mix Makefile dependency fingerprint (edl_sha256) and frame-accurate SFX sync/audibility."""
    if not require_av_sync and sfx_audit_path is None and mix_qa_path is None and stems_dir is None:
        return {
            "gate": "G10_av_dependency_and_sfx_sync",
            "status": SKIP,
            "summary": "skipped (no --sfx-audit, --mix-qa, --stems-dir, or --require-av-sync)",
            "gaps": [],
            "metrics": {"checked": False},
        }

    gaps: List[str] = []

    # 1) Resolve real EDL file & compute ground-truth SHA-256
    actual_edl_sha256: Optional[str] = None
    edl_card_anchors: List[Dict[str, Any]] = []
    if edl_path is None:
        gaps.append("G10: missing --edl (or --timeline) required for edl_sha256 dependency verification")
    elif not edl_path.exists() or not edl_path.is_file():
        gaps.append(f"G10: EDL file does not exist: {edl_path}")
    else:
        try:
            actual_edl_sha256 = _sha256_file(edl_path)
            edl_parsed = _load_json(edl_path)
            edl_card_anchors = _extract_edl_card_anchors(edl_parsed)
        except Exception as exc:
            gaps.append(f"G10: failed to read/parse EDL JSON ({edl_path}): {exc}")

    # 2) Load --sfx-audit and/or --mix-qa JSONs
    audit_docs: List[Tuple[str, Path, Dict[str, Any]]] = []
    sfx_audit_doc: Optional[Dict[str, Any]] = None
    mix_qa_doc: Optional[Dict[str, Any]] = None

    for label, p in (("sfx_audit", sfx_audit_path), ("mix_qa", mix_qa_path)):
        if p is None:
            continue
        if not p.exists() or not p.is_file():
            gaps.append(f"G10: --{label.replace('_', '-')} file does not exist: {p}")
            continue
        try:
            doc = _load_json(p)
            if not isinstance(doc, dict):
                raise ValueError("top-level JSON must be an object")
            audit_docs.append((label, p, doc))
            if label == "sfx_audit":
                sfx_audit_doc = doc
            else:
                mix_qa_doc = doc
        except Exception as exc:
            gaps.append(f"G10: failed to parse --{label.replace('_', '-')} JSON ({p}): {exc}")

    if sfx_audit_path is None and mix_qa_path is None:
        gaps.append("G10: missing both --sfx-audit and --mix-qa JSON (fail-closed)")

    # 3) Makefile dependency edge: every supplied audit/mix QA JSON MUST declare matching edl_sha256
    edl_sha_checks: Dict[str, Any] = {}
    edl_sha_all_ok = bool(audit_docs) and (actual_edl_sha256 is not None)
    for label, p, doc in audit_docs:
        logged_sha = _extract_edl_sha256(doc)
        if not logged_sha:
            edl_sha_all_ok = False
            edl_sha_checks[label] = {"path": str(p), "logged_edl_sha256": None, "matched": False}
            gaps.append(
                f"G10: {label} ({p.name}) missing edl_sha256 dependency fingerprint "
                "(stale or unbound mix cache rejected)"
            )
        elif len(logged_sha) < 12 or len(logged_sha) > 64 or not re.fullmatch(r"[0-9a-f]+", logged_sha):
            edl_sha_all_ok = False
            edl_sha_checks[label] = {"path": str(p), "logged_edl_sha256": logged_sha, "matched": False}
            gaps.append(f"G10: {label} ({p.name}) invalid edl_sha256 format ({logged_sha!r})")
        elif actual_edl_sha256 is not None and not actual_edl_sha256.startswith(logged_sha):
            edl_sha_all_ok = False
            edl_sha_checks[label] = {
                "path": str(p),
                "logged_edl_sha256": logged_sha,
                "actual_edl_sha256_12": actual_edl_sha256[:12],
                "matched": False,
            }
            gaps.append(
                f"G10: {label} ({p.name}) edl_sha256 mismatch "
                f"(logged={logged_sha[:12]} != actual={actual_edl_sha256[:12]}): stale mix cache for modified EDL"
            )
        else:
            edl_sha_checks[label] = {
                "path": str(p),
                "logged_edl_sha256": logged_sha,
                "matched": actual_edl_sha256 is not None,
            }

    # 4) JSON SFX frame-sync & audibility evaluation
    points: List[Dict[str, Any]] = []
    summary_obj: Optional[Dict[str, Any]] = None
    points_source: Optional[str] = None
    if sfx_audit_doc is not None:
        points, summary_obj = _extract_sfx_audit_points(sfx_audit_doc, version_key=audit_version_key)
        points_source = "sfx_audit"
    if not points and mix_qa_doc is not None:
        mq_pts, mq_sum = _extract_sfx_audit_points(mix_qa_doc, version_key=audit_version_key)
        if mq_pts:
            points = mq_pts
            points_source = "mix_qa"
        if summary_obj is None and mq_sum is not None:
            summary_obj = mq_sum
            if points_source is None:
                points_source = "mix_qa_summary"

    json_silent_points: List[str] = []
    json_dt_violations: List[Dict[str, Any]] = []
    json_aud_violations: List[Dict[str, Any]] = []
    json_max_dt: Optional[float] = None
    json_min_snr: Optional[float] = None
    missing_edl_cards: List[str] = []

    if points:
        for pt in points:
            pid = pt["id"]
            is_silent = (
                pt["present"] is False
                or (pt["sfx_peak_dbfs"] is not None and pt["sfx_peak_dbfs"] <= DEFAULT_SFX_SILENT_PEAK_DBFS)
                or (pt["present"] is None and pt["dt_sec"] is None)
            )
            if is_silent:
                json_silent_points.append(pid)
            dt = pt["dt_sec"]
            if dt is not None:
                json_max_dt = abs(dt) if json_max_dt is None else max(json_max_dt, abs(dt))
            if dt is None or abs(dt) > max_sfx_dt_sec + 1e-9:
                json_dt_violations.append({"id": pid, "dt_sec": dt, "max_allowed_sec": max_sfx_dt_sec})
            snr = pt["sfx_over_bgm_db"]
            if snr is None or snr < min_sfx_over_bgm_db - 1e-9:
                json_aud_violations.append({"id": pid, "sfx_over_bgm_db": snr, "min_required_db": min_sfx_over_bgm_db})
            if snr is not None:
                json_min_snr = snr if json_min_snr is None else min(json_min_snr, snr)

        if json_silent_points:
            gaps.append(
                f"G10: {len(json_silent_points)}/{len(points)} audited SFX point(s) are silent (must be 0): "
                + ", ".join(json_silent_points[:8])
            )
        if json_dt_violations:
            detail = ", ".join(f"{v['id']}(dt={v['dt_sec']})" for v in json_dt_violations[:6])
            gaps.append(
                f"G10: {len(json_dt_violations)}/{len(points)} SFX point(s) exceed max_dt_sec={max_sfx_dt_sec}s: {detail}"
            )
        if json_aud_violations:
            detail = ", ".join(f"{v['id']}(snr={v['sfx_over_bgm_db']}dB)" for v in json_aud_violations[:6])
            gaps.append(
                f"G10: {len(json_aud_violations)}/{len(points)} SFX point(s) below min_sfx_over_bgm_db={min_sfx_over_bgm_db}dB: {detail}"
            )

        # Ensure every AE/graphic card shot declared in EDL is audited when shot_id is present
        audited_shot_ids = {pt["shot_id"] for pt in points if pt["shot_id"]}
        if edl_card_anchors and audited_shot_ids:
            missing_edl_cards = sorted(
                {a["shot_id"] for a in edl_card_anchors if a["shot_id"] not in audited_shot_ids}
            )
            if missing_edl_cards:
                gaps.append(
                    f"G10: {len(missing_edl_cards)} EDL AE/card shot(s) missing from SFX sync audit: "
                    + ", ".join(missing_edl_cards[:8])
                )

        # Also cross-check summary flags when not overriding version_key
        if summary_obj is not None and not audit_version_key:
            if summary_obj.get("all_dt_pass_le_0_05s") is False and not json_dt_violations:
                gaps.append("G10: audit summary reports all_dt_pass_le_0_05s=False")
            if summary_obj.get("all_audibility_pass_ge_4db") is False and not json_aud_violations:
                gaps.append("G10: audit summary reports all_audibility_pass_ge_4db=False")
    elif summary_obj is not None:
        tot_pts = summary_obj.get("total_audited_points")
        if not isinstance(tot_pts, int) or isinstance(tot_pts, bool) or tot_pts <= 0:
            gaps.append(f"G10: sync audit summary has invalid total_audited_points={tot_pts!r}")
        sil_cnt = summary_obj.get("silent_points")
        if sil_cnt is not None and (not isinstance(sil_cnt, int) or isinstance(sil_cnt, bool) or sil_cnt != 0):
            gaps.append(f"G10: sync audit summary reports silent_points={sil_cnt!r} (must be 0)")
        s_dt = _as_optional_float(summary_obj.get("max_dt_sec"))
        s_snr = _as_optional_float(
            summary_obj.get("min_sfx_rms20_over_bgm_db")
            if summary_obj.get("min_sfx_rms20_over_bgm_db") is not None
            else summary_obj.get("min_sfx_over_bgm_db")
        )
        json_max_dt = s_dt
        json_min_snr = s_snr
        if s_dt is None or s_dt > max_sfx_dt_sec + 1e-9:
            gaps.append(f"G10: sync audit summary max_dt_sec={s_dt} exceeds {max_sfx_dt_sec}s")
        if s_snr is None or s_snr < min_sfx_over_bgm_db - 1e-9:
            gaps.append(f"G10: sync audit summary min_sfx_over_bgm_db={s_snr} < {min_sfx_over_bgm_db}dB")
        if summary_obj.get("all_dt_pass_le_0_05s") is False:
            gaps.append("G10: sync audit summary all_dt_pass_le_0_05s=False")
        if summary_obj.get("all_audibility_pass_ge_4db") is False:
            gaps.append("G10: sync audit summary all_audibility_pass_ge_4db=False")
    else:
        gaps.append(
            "G10: missing SFX sync audit points and sync_audit_summary "
            "(provide --sfx-audit JSON with AE card & visual anchor metrics)"
        )

    # 5) Independent raw WAV PCM waveform verification (anti-spoof when --stems-dir provided)
    pcm_checked = False
    pcm_anchor_source: Optional[str] = None
    pcm_total = 0
    pcm_silent: List[str] = []
    pcm_dt_violations: List[Dict[str, Any]] = []
    pcm_aud_violations: List[Dict[str, Any]] = []
    pcm_spoof_discrepancies: List[str] = []
    pcm_max_dt: Optional[float] = None
    pcm_min_snr: Optional[float] = None

    if stems_dir is not None:
        if not stems_dir.exists() or not stems_dir.is_dir():
            gaps.append(f"G10: --stems-dir does not exist or is not a directory: {stems_dir}")
        else:
            bgm_wav = _locate_stem_wav(stems_dir, ("stem2_music.wav", "music.wav"))
            fx_wav = _locate_stem_wav(stems_dir, ("stem3_fx.wav", "fx.wav"))
            des_wav = _locate_stem_wav(stems_dir, ("stem5_des.wav", "des.wav"))
            missing_stems = [
                lbl for lbl, wp in (
                    ("stem2_music.wav", bgm_wav),
                    ("stem3_fx.wav", fx_wav),
                    ("stem5_des.wav", des_wav),
                )
                if wp is None
            ]
            if missing_stems:
                gaps.append(f"G10: --stems-dir missing required WAV stem(s): {', '.join(missing_stems)}")
            else:
                pcm_targets: List[Dict[str, Any]] = [
                    pt for pt in points if pt.get("target_sec") is not None
                ]
                if pcm_targets:
                    pcm_anchor_source = "audit_points"
                elif edl_card_anchors:
                    pcm_targets = edl_card_anchors
                    pcm_anchor_source = "edl_card_entries"

                if not pcm_targets:
                    gaps.append("G10: --stems-dir provided but zero timestamp anchors found for PCM verification")
                else:
                    try:
                        with (
                            _WavPcmReader(bgm_wav) as bgm_r,
                            _WavPcmReader(fx_wav) as fx_r,
                            _WavPcmReader(des_wav) as des_r,
                        ):
                            srs = {bgm_r.sample_rate, fx_r.sample_rate, des_r.sample_rate}
                            if len(srs) != 1:
                                gaps.append(
                                    f"G10: stem sample rates mismatch "
                                    f"(bgm={bgm_r.sample_rate}, fx={fx_r.sample_rate}, des={des_r.sample_rate})"
                                )
                            elif fx_r.channels != des_r.channels:
                                gaps.append(
                                    f"G10: FX/DES stem channel count mismatch "
                                    f"(fx={fx_r.channels}, des={des_r.channels})"
                                )
                            else:
                                durs = [bgm_r.duration_sec, fx_r.duration_sec, des_r.duration_sec]
                                if max(durs) - min(durs) > DEFAULT_STEM_DUR_TOL_SEC:
                                    gaps.append(
                                        f"G10: stem durations mismatch (> {DEFAULT_STEM_DUR_TOL_SEC}s): "
                                        f"bgm={durs[0]:.3f}s, fx={durs[1]:.3f}s, des={durs[2]:.3f}s"
                                    )
                                else:
                                    pcm_checked = True
                                    pcm_total = len(pcm_targets)
                                    for tgt in pcm_targets:
                                        pid = tgt["id"]
                                        m_pcm = _measure_pcm_sync_point(bgm_r, fx_r, des_r, float(tgt["target_sec"]))
                                        p_present = m_pcm["present"]
                                        p_dt = m_pcm["dt_sec"]
                                        p_snr = m_pcm["sfx_over_bgm_db"]

                                        if not p_present:
                                            pcm_silent.append(pid)
                                        if p_dt is not None:
                                            pcm_max_dt = p_dt if pcm_max_dt is None else max(pcm_max_dt, p_dt)
                                        if p_dt is None or p_dt > max_sfx_dt_sec + 1e-9:
                                            pcm_dt_violations.append({"id": pid, "dt_sec": p_dt, "peak_dbfs": m_pcm["sfx_peak_dbfs"]})
                                        if p_snr < min_sfx_over_bgm_db - 1e-9:
                                            pcm_aud_violations.append({"id": pid, "sfx_over_bgm_db": p_snr})
                                        pcm_min_snr = p_snr if pcm_min_snr is None else min(pcm_min_snr, p_snr)

                                        # Detect spoofed or stale JSON claiming PASS where disk PCM fails
                                        if tgt.get("present") is True:
                                            json_claimed_ok = (
                                                tgt.get("dt_sec") is not None
                                                and abs(float(tgt["dt_sec"])) <= max_sfx_dt_sec + 1e-9
                                                and tgt.get("sfx_over_bgm_db") is not None
                                                and float(tgt["sfx_over_bgm_db"]) >= min_sfx_over_bgm_db - 1e-9
                                            )
                                            pcm_ok = (
                                                p_present
                                                and p_dt is not None
                                                and p_dt <= max_sfx_dt_sec + 1e-9
                                                and p_snr >= min_sfx_over_bgm_db - 1e-9
                                            )
                                            if json_claimed_ok and not pcm_ok:
                                                pcm_spoof_discrepancies.append(
                                                    f"{pid}(pcm_present={p_present}, dt={p_dt}, snr={p_snr}dB)"
                                                )
                    except Exception as exc:
                        gaps.append(f"G10: fail-closed WAV PCM verification error: {exc}")

        if pcm_checked:
            if pcm_silent:
                gaps.append(
                    f"G10: PCM waveform check found {len(pcm_silent)}/{pcm_total} silent SFX anchor(s): "
                    + ", ".join(pcm_silent[:8])
                )
            if pcm_dt_violations:
                detail = ", ".join(f"{v['id']}(dt={v['dt_sec']})" for v in pcm_dt_violations[:6])
                gaps.append(
                    f"G10: PCM waveform check found {len(pcm_dt_violations)}/{pcm_total} anchor(s) with dt > {max_sfx_dt_sec}s: {detail}"
                )
            if pcm_aud_violations:
                detail = ", ".join(f"{v['id']}(snr={v['sfx_over_bgm_db']}dB)" for v in pcm_aud_violations[:6])
                gaps.append(
                    f"G10: PCM waveform check found {len(pcm_aud_violations)}/{pcm_total} anchor(s) with SFX-over-BGM < {min_sfx_over_bgm_db}dB: {detail}"
                )
            if pcm_spoof_discrepancies:
                gaps.append(
                    f"G10: JSON/PCM discrepancy on {len(pcm_spoof_discrepancies)} point(s) "
                    f"(stale or spoofed audit JSON): " + ", ".join(pcm_spoof_discrepancies[:6])
                )

    status = PASS if not gaps else FAIL
    eff_silent = len(pcm_silent) if pcm_checked else len(json_silent_points)
    eff_max_dt = pcm_max_dt if pcm_checked else json_max_dt
    eff_min_snr = pcm_min_snr if pcm_checked else json_min_snr
    eff_pts = pcm_total if pcm_checked else len(points)

    return {
        "gate": "G10_av_dependency_and_sfx_sync",
        "status": status,
        "summary": (
            f"edl_sha256={actual_edl_sha256[:12] if actual_edl_sha256 else 'n/a'} matched, "
            f"pts={eff_pts}, silent=0, max_dt={eff_max_dt}s, min_snr={eff_min_snr}dB, pcm_verified={pcm_checked}"
            if status == PASS
            else f"{len(gaps)} AV-dependency/SFX-sync failure(s) "
                 f"(edl_sha_ok={edl_sha_all_ok}, silent={eff_silent}/{eff_pts}, "
                 f"max_dt={eff_max_dt}, min_snr={eff_min_snr}, pcm_verified={pcm_checked})"
        ),
        "gaps": gaps,
        "metrics": {
            "checked": True,
            "edl_path": str(edl_path) if edl_path else None,
            "actual_edl_sha256": actual_edl_sha256,
            "edl_sha256_all_matched": edl_sha_all_ok,
            "edl_sha256_checks": edl_sha_checks,
            "points_source": points_source,
            "audited_point_count": len(points),
            "json_silent_count": len(json_silent_points),
            "json_dt_violation_count": len(json_dt_violations),
            "json_audibility_violation_count": len(json_aud_violations),
            "json_max_dt_sec": json_max_dt,
            "json_min_sfx_over_bgm_db": json_min_snr,
            "missing_edl_cards": missing_edl_cards,
            "max_sfx_dt_sec": max_sfx_dt_sec,
            "min_sfx_over_bgm_db": min_sfx_over_bgm_db,
            "pcm_verified": pcm_checked,
            "pcm_anchor_source": pcm_anchor_source,
            "pcm_audited_point_count": pcm_total,
            "pcm_silent_count": len(pcm_silent),
            "pcm_silent_points": pcm_silent,
            "pcm_dt_violation_count": len(pcm_dt_violations),
            "pcm_audibility_violation_count": len(pcm_aud_violations),
            "pcm_max_dt_sec": pcm_max_dt,
            "pcm_min_sfx_over_bgm_db": pcm_min_snr,
            "pcm_spoof_discrepancy_count": len(pcm_spoof_discrepancies),
        },
    }


def inspect_mp4_moov_before_mdat(video_path: Path) -> Dict[str, Any]:
    """Parse MP4/ISOBMFF top-level boxes (32-bit & 64-bit largesize) and verify moov precedes mdat."""
    if not video_path.exists() or not video_path.is_file():
        raise FileNotFoundError(f"MP4 file does not exist: {video_path}")
    file_size = video_path.stat().st_size
    if file_size < 16:
        raise ValueError(f"MP4 file too small ({file_size}B)")

    top_boxes: List[Dict[str, Any]] = []
    moov_offset: Optional[int] = None
    moov_size: Optional[int] = None
    mdat_offset: Optional[int] = None
    mdat_size: Optional[int] = None
    has_ftyp = False

    with video_path.open("rb") as f:
        offset = 0
        box_count = 0
        while offset < file_size:
            if box_count >= 10000:
                raise ValueError("exceeded maximum top-level MP4 box count (10000)")
            f.seek(offset)
            hdr = f.read(8)
            if len(hdr) < 8:
                raise ValueError(f"truncated MP4 box header at offset {offset}")
            size32, raw_type = struct.unpack(">I4s", hdr)
            if size32 == 1:
                ext = f.read(8)
                if len(ext) < 8:
                    raise ValueError(f"truncated 64-bit MP4 box size at offset {offset}")
                box_size = struct.unpack(">Q", ext)[0]
                if box_size < 16:
                    raise ValueError(f"invalid 64-bit MP4 box size {box_size} at offset {offset}")
                is_64bit = True
            elif size32 == 0:
                box_size = file_size - offset
                is_64bit = False
            elif size32 < 8:
                raise ValueError(f"invalid 32-bit MP4 box size {size32} at offset {offset}")
            else:
                box_size = size32
                is_64bit = False

            if offset + box_size > file_size:
                raise ValueError(
                    f"MP4 box {raw_type!r} at offset {offset} extends past EOF ({offset + box_size} > {file_size})"
                )

            btype = raw_type.decode("latin1")
            if len(top_boxes) < 16:
                top_boxes.append({"type": btype, "offset": offset, "size": box_size, "is_64bit": is_64bit})
            if btype == "ftyp":
                has_ftyp = True
            elif btype == "moov" and moov_offset is None:
                moov_offset = offset
                moov_size = box_size
            elif btype == "mdat" and mdat_offset is None:
                mdat_offset = offset
                mdat_size = box_size

            offset += box_size
            box_count += 1

    moov_before_mdat = (
        moov_offset is not None
        and mdat_offset is not None
        and moov_offset < mdat_offset
    )
    return {
        "file_size": file_size,
        "has_ftyp": has_ftyp,
        "moov_offset": moov_offset,
        "moov_size": moov_size,
        "mdat_offset": mdat_offset,
        "mdat_size": mdat_size,
        "moov_before_mdat": moov_before_mdat,
        "top_boxes": top_boxes,
    }


def probe_video_gop_stats(
    video_path: Path,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Dict[str, Any]:
    """Fast packet-level keyframe interval probe via ffprobe packet=flags (no frame decode)."""
    info = _probe_video_stream_info(video_path, timeout_sec=timeout_sec)
    cmd = [
        "ffprobe", "-v", "error",
        "-select_streams", "v:0",
        "-show_entries", "packet=flags",
        "-of", "csv=p=0",
        str(video_path),
    ]
    r = subprocess.run(cmd, capture_output=True, text=True, check=False, timeout=timeout_sec)
    if r.returncode != 0:
        raise RuntimeError(f"ffprobe packet flags probe failed (rc={r.returncode}): {r.stderr.strip()}")

    lines = [ln.strip() for ln in r.stdout.splitlines() if ln.strip()]
    total_packets = len(lines)
    if total_packets == 0:
        raise RuntimeError("ffprobe reported zero video packets")

    keyframe_indices = [
        idx for idx, ln in enumerate(lines)
        if "K" in ln.split(",", 1)[0].upper()
    ]
    if not keyframe_indices:
        raise RuntimeError(f"zero keyframes detected across {total_packets} video packets")

    gops: List[int] = []
    if keyframe_indices[0] > 0:
        gops.append(keyframe_indices[0])
    for i in range(len(keyframe_indices) - 1):
        gops.append(keyframe_indices[i + 1] - keyframe_indices[i])
    tail_gop = total_packets - keyframe_indices[-1]
    if tail_gop > 0:
        gops.append(tail_gop)

    max_gop_frames = max(gops)
    min_gop_frames = min(gops)
    avg_gop_frames = round(total_packets / float(len(keyframe_indices)), 2)

    fps = info["fps"]
    if fps is None or fps <= 0.0:
        fps = round(total_packets / max(info["duration_sec"], 0.001), 4)
    max_gop_sec = round(max_gop_frames / fps, 3) if fps > 0.0 else None

    return {
        "duration_sec": round(info["duration_sec"], 3),
        "width": info["width"],
        "height": info["height"],
        "codec_name": info["codec_name"],
        "fps": round(fps, 4),
        "total_packets": total_packets,
        "keyframe_count": len(keyframe_indices),
        "first_keyframe_index": keyframe_indices[0],
        "max_gop_frames": max_gop_frames,
        "min_gop_frames": min_gop_frames,
        "avg_gop_frames": avg_gop_frames,
        "max_gop_sec": max_gop_sec,
    }


def _median_float(values: List[float]) -> float:
    n = len(values)
    if n == 0:
        return 0.0
    s = sorted(values)
    mid = n // 2
    if n % 2 == 1:
        return s[mid]
    return 0.5 * (s[mid - 1] + s[mid])


def _stream_video_frame_mads_once(
    video_path: Path,
    sync_args: List[str],
    width: int = DEFAULT_SMOOTH_STREAM_W,
    height: int = DEFAULT_SMOOTH_STREAM_H,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Tuple[List[float], int, int, str]:
    """Stream-decode 100% of video frames (top 75% crop, gray) with O(1) 2-frame memory & monotonic timeout."""
    vf = f"crop=iw:ih*0.75:0:0,scale={width}:{height}:flags=area,format=gray"
    cmd = [
        "ffmpeg", "-v", "error",
        "-i", str(video_path),
        "-vf", vf,
        *sync_args,
        "-f", "rawvideo",
        "pipe:1",
    ]
    frame_bytes = width * height
    t_start = time.monotonic()
    deadline = t_start + max(1.0, float(timeout_sec))
    mads: List[float] = []
    n_frames = 0
    prev_frame: Optional[bytes] = None
    buf = bytearray()
    proc: Optional[subprocess.Popen] = None
    sel: Optional[selectors.BaseSelector] = None
    is_win = platform.system().lower() == "windows"

    with tempfile.TemporaryFile() as err_fh:
        try:
            proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=err_fh)
            assert proc.stdout is not None
            stdout_fd = proc.stdout.fileno()
            if not is_win:
                sel = selectors.DefaultSelector()
                sel.register(proc.stdout, selectors.EVENT_READ)

            while True:
                remaining = deadline - time.monotonic()
                if remaining <= 0.0:
                    raise TimeoutError(
                        f"ffmpeg full-video streaming decode timed out after {timeout_sec}s"
                    )
                if sel is not None:
                    events = sel.select(timeout=min(1.0, remaining))
                    if not events:
                        if proc.poll() is not None:
                            # Drain any residual bytes after process exit
                            chunk = os.read(stdout_fd, 65536)
                            if not chunk:
                                break
                        else:
                            continue
                    else:
                        chunk = os.read(stdout_fd, 65536)
                        if not chunk:
                            break
                else:
                    chunk = proc.stdout.read(frame_bytes)
                    if not chunk:
                        break

                buf.extend(chunk)
                while len(buf) >= frame_bytes:
                    cur_frame = bytes(buf[:frame_bytes])
                    del buf[:frame_bytes]
                    n_frames += 1
                    if prev_frame is not None:
                        mad = sum(map(abs, map(operator.sub, prev_frame, cur_frame))) / frame_bytes
                        mads.append(mad)
                    prev_frame = cur_frame

            rem_wait = max(0.5, deadline - time.monotonic())
            try:
                rc = proc.wait(timeout=rem_wait)
            except subprocess.TimeoutExpired as exc:
                raise TimeoutError(
                    f"ffmpeg full-video streaming decode wait timed out after {timeout_sec}s"
                ) from exc

            err_fh.seek(0)
            stderr_text = err_fh.read().decode("utf-8", errors="replace").strip()
            return mads, n_frames, int(rc), stderr_text
        finally:
            if sel is not None:
                try:
                    sel.close()
                except Exception:
                    pass
            if proc is not None:
                try:
                    if proc.stdout is not None:
                        proc.stdout.close()
                except OSError:
                    pass
                if proc.poll() is None:
                    try:
                        proc.kill()
                    except OSError:
                        pass
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        pass


def stream_video_frame_mads(
    video_path: Path,
    width: int = DEFAULT_SMOOTH_STREAM_W,
    height: int = DEFAULT_SMOOTH_STREAM_H,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Tuple[List[float], int]:
    """Decode full video frame-by-frame to adjacent-frame grayscale MADs (-fps_mode passthrough / -vsync 0)."""
    mads, n_frames, rc, err = _stream_video_frame_mads_once(
        video_path,
        sync_args=["-fps_mode", "passthrough"],
        width=width,
        height=height,
        timeout_sec=timeout_sec,
    )
    if rc != 0:
        if "fps_mode" in err.lower():
            mads, n_frames, rc_fb, err_fb = _stream_video_frame_mads_once(
                video_path,
                sync_args=["-vsync", "0"],
                width=width,
                height=height,
                timeout_sec=timeout_sec,
            )
            if rc_fb != 0:
                raise RuntimeError(
                    f"ffmpeg full-video stream decode failed (rc={rc_fb}): {err_fb}"
                )
        else:
            raise RuntimeError(
                f"ffmpeg full-video stream decode failed (rc={rc}): {err}"
            )
    if n_frames < 2:
        raise RuntimeError(f"full-video stream decoded fewer than 2 frames ({n_frames})")
    return mads, n_frames


def _classify_static_holds(
    mads: List[float],
    dup_mad_threshold: float = DEFAULT_DUP_MAD_THRESHOLD,
    static_hold_min_run: int = DEFAULT_STATIC_HOLD_MIN_RUN,
) -> List[bool]:
    pairs = len(mads)
    is_static_hold = [False] * pairs
    idx = 0
    while idx < pairs:
        if mads[idx] < dup_mad_threshold:
            end = idx
            while end < pairs and mads[end] < dup_mad_threshold:
                end += 1
            if end - idx >= static_hold_min_run:
                for k in range(idx, end):
                    is_static_hold[k] = True
            idx = end
        else:
            idx += 1
    return is_static_hold


def _analyze_dup_slice(
    mads: List[float],
    start_sec: float,
    dur_sec: float,
    source: str,
    dup_mad_threshold: float = DEFAULT_DUP_MAD_THRESHOLD,
    static_mean_mad: float = DEFAULT_STATIC_WINDOW_MEAN_MAD,
    static_hold_min_run: int = DEFAULT_STATIC_HOLD_MIN_RUN,
    label: Optional[str] = None,
) -> Dict[str, Any]:
    """Summarize mechanical dup & static-window classification on a pre-decoded MAD slice."""
    pairs = len(mads)
    if pairs == 0:
        return {
            "label": label,
            "source": source,
            "start_sec": round(start_sec, 3),
            "duration_sec": round(dur_sec, 3),
            "frames": 1,
            "pairs": 0,
            "motion_pairs": 0,
            "static_hold_pairs": 0,
            "mechanical_dup_pairs": 0,
            "raw_dup_pairs": 0,
            "dup_ratio": None,
            "raw_dup_ratio": 0.0,
            "mean_mad": 0.0,
            "trimmed_mean_mad": 0.0,
            "is_static_window": True,
        }

    is_static_hold = _classify_static_holds(mads, dup_mad_threshold, static_hold_min_run)
    static_hold_pairs = sum(1 for flag in is_static_hold if flag)
    motion_pairs = pairs - static_hold_pairs
    mech_dups = sum(1 for m, sh in zip(mads, is_static_hold) if (not sh) and m < dup_mad_threshold)
    raw_dups = sum(1 for m in mads if m < dup_mad_threshold)

    mean_mad = sum(mads) / pairs
    sorted_m = sorted(mads)
    trim_n = max(3, int(pairs * 0.05))
    trimmed = sorted_m[:-trim_n] if pairs > trim_n else sorted_m
    trimmed_mean_mad = sum(trimmed) / max(1, len(trimmed))

    is_static_window = (
        (trimmed_mean_mad < static_mean_mad and (raw_dups / pairs) >= 0.50)
        or (static_hold_pairs / pairs >= 0.50)
        or motion_pairs < 10
    )

    rec: Dict[str, Any] = {
        "source": source,
        "start_sec": round(start_sec, 3),
        "duration_sec": round(dur_sec, 3),
        "frames": pairs + 1,
        "pairs": pairs,
        "motion_pairs": motion_pairs,
        "static_hold_pairs": static_hold_pairs,
        "mechanical_dup_pairs": mech_dups,
        "raw_dup_pairs": raw_dups,
        "dup_ratio": round(mech_dups / motion_pairs, 4) if (not is_static_window and motion_pairs > 0) else None,
        "raw_dup_ratio": round(raw_dups / pairs, 4),
        "mean_mad": round(mean_mad, 3),
        "trimmed_mean_mad": round(trimmed_mean_mad, 3),
        "is_static_window": is_static_window,
    }
    if label is not None:
        rec["label"] = label
    return rec


def _compute_segment_fluency_metrics(
    seg_d: List[float],
    strip_cut_spikes: bool = False,
) -> Dict[str, Any]:
    """Compute roughness, median-normalized zigzag%, in-shot hard cuts, and freeze% on a MAD slice."""
    raw_m = len(seg_d)
    if raw_m == 0:
        return {
            "pairs": 0,
            "mean_d": 0.0,
            "med_d": 0.0,
            "rough": None,
            "zig_pct": None,
            "int_cuts": 0,
            "frz_pct": 0.0,
            "skipped_static_motion": True,
        }

    raw_mean = sum(seg_d) / raw_m
    raw_med = _median_float(seg_d)
    cut_thr = max(14.0, 4.0 * raw_med)
    int_cuts = sum(1 for v in seg_d if v > cut_thr)
    frz_pct = (100.0 * sum(1 for v in seg_d if v < DEFAULT_FREEZE_MAD_THRESHOLD)) / raw_m

    eval_d = seg_d
    # In EDL-free sliding-window mode, strip 1-2 isolated edit-cut spikes without erasing periodic judder
    if strip_cut_spikes and 0 < int_cuts <= 2:
        stripped = [v for v in seg_d if v <= cut_thr]
        if len(stripped) >= 6:
            eval_d = stripped

    m = len(eval_d)
    eval_mean = sum(eval_d) / m
    eval_med = _median_float(eval_d)

    if m < 6 or eval_mean < DEFAULT_STATIC_WINDOW_MEAN_MAD:
        return {
            "pairs": raw_m,
            "mean_d": round(raw_mean, 4),
            "med_d": round(raw_med, 4),
            "rough": None,
            "zig_pct": None,
            "int_cuts": int_cuts,
            "frz_pct": round(frz_pct, 2),
            "skipped_static_motion": True,
        }

    avg_step_diff = sum(abs(eval_d[k] - eval_d[k - 1]) for k in range(1, m)) / (m - 1)
    rough = avg_step_diff / (eval_mean + 0.15)

    zig_cnt = 0
    if eval_med > 0.50:
        low_thr = 0.45 * eval_med
        high_thr = 1.20 * eval_med
        for k in range(1, m - 1):
            if eval_d[k] < low_thr and eval_d[k - 1] > high_thr and eval_d[k + 1] > high_thr:
                zig_cnt += 1
    zig_pct = (100.0 * zig_cnt) / m

    return {
        "pairs": raw_m,
        "mean_d": round(raw_mean, 4),
        "med_d": round(raw_med, 4),
        "rough": round(rough, 4),
        "zig_pct": round(zig_pct, 2),
        "int_cuts": int_cuts,
        "frz_pct": round(frz_pct, 2),
        "skipped_static_motion": False,
    }


def _transition_left_pad(trans_in: str) -> int:
    low = trans_in.lower()
    if any(tok in low for tok in ("flash", "light_leak", "lightleak")):
        return 16
    if any(tok in low for tok in ("blur", "soft_focus")):
        return 8
    if any(tok in low for tok in ("dip", "fade", "dissolve")):
        return 7
    return 5


def _transition_right_pad(next_trans_in: str) -> int:
    low = next_trans_in.lower()
    if any(tok in low for tok in ("blur", "soft_focus")):
        return 8
    if any(tok in low for tok in ("dip", "fade", "dissolve")):
        return 7
    return 5


def analyze_full_video_fluency(
    video_path: Path,
    duration_sec: float,
    fps: float,
    timeline_path: Optional[Path] = None,
    dup_mad_threshold: float = DEFAULT_DUP_MAD_THRESHOLD,
    static_hold_min_run: int = DEFAULT_STATIC_HOLD_MIN_RUN,
    max_roughness: float = DEFAULT_MAX_ROUGHNESS,
    max_zig_pct: float = DEFAULT_MAX_ZIG_PCT,
    max_int_cuts: int = DEFAULT_MAX_INT_CUTS,
    max_aroll_freeze_pct: float = DEFAULT_MAX_AROLL_FREEZE_PCT,
    warn_dynamic_freeze_pct: float = DEFAULT_WARN_DYNAMIC_FREEZE_PCT,
    mad_stream_provider: Optional[Callable[[Path], Tuple[List[float], int]]] = None,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
) -> Dict[str, Any]:
    """Run 100% full-video streaming frame-by-frame dup & fluency scan (EDL per-shot or sliding-window)."""
    if mad_stream_provider is not None:
        mads, n_frames = mad_stream_provider(video_path)
    else:
        mads, n_frames = stream_video_frame_mads(video_path, timeout_sec=timeout_sec)

    pairs_total = len(mads)
    eff_fps = float(fps) if (fps is not None and fps > 0.0) else (n_frames / max(duration_sec, 0.001))
    if eff_fps <= 0.0:
        eff_fps = 30.0

    # 1) Full-video mechanical duplicate frame ratio (excluding >= static_hold_min_run static holds)
    full_static_hold = _classify_static_holds(mads, dup_mad_threshold, static_hold_min_run)
    excluded_card_mask = [False] * pairs_total

    sampled_windows: List[Dict[str, Any]] = []
    skipped_static_windows: List[Dict[str, Any]] = []
    skipped_card_shots: List[Dict[str, Any]] = []
    exempted_motion_shots: List[Dict[str, Any]] = []
    shot_metrics: List[Dict[str, Any]] = []

    rough_violations: List[Dict[str, Any]] = []
    zig_violations: List[Dict[str, Any]] = []
    int_cut_violations: List[Dict[str, Any]] = []
    aroll_freeze_violations: List[Dict[str, Any]] = []
    dynamic_freeze_warnings: List[Dict[str, Any]] = []

    mode = "sliding_window"
    max_rough_obs: Optional[float] = None
    max_zig_obs: Optional[float] = None
    max_int_cuts_obs = 0
    max_aroll_frz_obs: Optional[float] = None

    edl_shots: List[Dict[str, Any]] = []
    if timeline_path is not None:
        raw_tl = _load_json(timeline_path)
        entries, tl_fps = _extract_timeline_entries(raw_tl)
        if not entries:
            raise ValueError(f"timeline/EDL JSON contains zero shots/clips: {timeline_path}")
        if fps is None or fps <= 0.0:
            eff_fps = tl_fps
        has_any_cat = any(
            any(r.get(k) is not None for k in ("cat", "category", "type", "kind", "shot_type", "track", "is_live_action", "live_action"))
            for r in entries
        )
        for idx, row in enumerate(entries):
            times = _extract_shot_times(row, eff_fps)
            if times is None:
                continue
            t0, t1 = times
            role = _classify_shot_role(row, has_any_cat)
            sid = str(row.get("shot_id") or row.get("id") or row.get("name") or f"shot_{idx + 1}")
            edl_shots.append(
                {
                    "idx": idx,
                    "shot_id": sid,
                    "role": role,
                    "t0": round(t0, 4),
                    "t1": round(t1, 4),
                    "dur_sec": round(t1 - t0, 4),
                    "trans_in": _extract_shot_trans_in(row),
                    "motion_exempt_note": _extract_valid_exempt_note(
                        row, ("motion_exempt_note", "freeze_exempt_note", "slowmo_exempt_note")
                    ),
                }
            )
        edl_shots.sort(key=lambda x: (x["t0"], x["idx"]))

    if edl_shots:
        mode = "edl_per_shot"
        for i, shot in enumerate(edl_shots):
            f0 = max(0, min(pairs_total, int(round(shot["t0"] * eff_fps))))
            f1 = max(f0, min(pairs_total, int(round(shot["t1"] * eff_fps)) - 1))
            if f1 <= f0:
                continue
            win_rec = _analyze_dup_slice(
                mads[f0:f1],
                start_sec=shot["t0"],
                dur_sec=shot["dur_sec"],
                source="edl_shot",
                dup_mad_threshold=dup_mad_threshold,
                static_hold_min_run=static_hold_min_run,
                label=shot["shot_id"],
            )
            if shot["role"] == "card":
                win_rec["is_static_window"] = True
                for k in range(f0, f1):
                    excluded_card_mask[k] = True
                skipped_card_shots.append({"shot_id": shot["shot_id"], "t0": shot["t0"], "t1": shot["t1"]})
                sampled_windows.append(win_rec)
                skipped_static_windows.append(win_rec)
                continue

            sampled_windows.append(win_rec)
            if win_rec["is_static_window"]:
                skipped_static_windows.append(win_rec)

            note = shot["motion_exempt_note"]
            if note is not None:
                exempted_motion_shots.append(
                    {"shot_id": shot["shot_id"], "role": shot["role"], "t0": shot["t0"], "t1": shot["t1"], "note": note}
                )
                continue

            l_pad = _transition_left_pad(shot["trans_in"])
            next_trans = edl_shots[i + 1]["trans_in"] if (i + 1 < len(edl_shots)) else ""
            r_pad = _transition_right_pad(next_trans)
            if (f1 - f0) - l_pad - r_pad < 6:
                l_pad = min(l_pad, 2)
                r_pad = min(r_pad, 2)
            s0 = f0 + l_pad
            s1 = f1 - r_pad
            if s1 - s0 < 6:
                continue

            fm = _compute_segment_fluency_metrics(mads[s0:s1], strip_cut_spikes=False)
            fm_rec = {
                "shot_id": shot["shot_id"],
                "role": shot["role"],
                "t0": shot["t0"],
                "t1": shot["t1"],
                "l_pad": l_pad,
                "r_pad": r_pad,
                **fm,
            }
            shot_metrics.append(fm_rec)

            if fm["rough"] is not None:
                max_rough_obs = fm["rough"] if max_rough_obs is None else max(max_rough_obs, fm["rough"])
                if fm["rough"] > max_roughness + 1e-9:
                    rough_violations.append({"label": shot["shot_id"], "rough": fm["rough"], "max_allowed": max_roughness})
            if fm["zig_pct"] is not None:
                max_zig_obs = fm["zig_pct"] if max_zig_obs is None else max(max_zig_obs, fm["zig_pct"])
                if fm["zig_pct"] > max_zig_pct + 1e-9:
                    zig_violations.append({"label": shot["shot_id"], "zig_pct": fm["zig_pct"], "max_allowed": max_zig_pct})
            max_int_cuts_obs = max(max_int_cuts_obs, fm["int_cuts"])
            if fm["int_cuts"] > max_int_cuts:
                int_cut_violations.append(
                    {"shot_id": shot["shot_id"], "int_cuts": fm["int_cuts"], "max_allowed": max_int_cuts}
                )
            if shot["role"] == "aroll":
                max_aroll_frz_obs = fm["frz_pct"] if max_aroll_frz_obs is None else max(max_aroll_frz_obs, fm["frz_pct"])
                if fm["frz_pct"] > max_aroll_freeze_pct + 1e-9:
                    aroll_freeze_violations.append(
                        {"shot_id": shot["shot_id"], "frz_pct": fm["frz_pct"], "max_allowed": max_aroll_freeze_pct}
                    )
            elif shot["role"] in ("live", "generated_video") and not fm["skipped_static_motion"]:
                if fm["frz_pct"] > warn_dynamic_freeze_pct + 1e-9:
                    dynamic_freeze_warnings.append(
                        {"shot_id": shot["shot_id"], "frz_pct": fm["frz_pct"], "warn_threshold": warn_dynamic_freeze_pct}
                    )
    else:
        # Full-video sliding window fallback (3.0s window / 1.5s step)
        win_frames = max(6, int(round(DEFAULT_SMOOTH_WINDOW_SEC * eff_fps)))
        step_frames = max(3, int(round(DEFAULT_SMOOTH_SLIDE_STEP_SEC * eff_fps)))
        win_ranges: List[Tuple[int, int]] = []
        if pairs_total <= win_frames:
            win_ranges.append((0, pairs_total))
        else:
            pos = 0
            while pos < pairs_total:
                end = min(pairs_total, pos + win_frames)
                if end - pos >= 6:
                    win_ranges.append((pos, end))
                if end >= pairs_total:
                    break
                pos += step_frames
            if win_ranges and win_ranges[-1][1] < pairs_total:
                tail_start = max(0, pairs_total - win_frames)
                if tail_start > win_ranges[-1][0]:
                    win_ranges.append((tail_start, pairs_total))

        for w_idx, (s0, s1) in enumerate(win_ranges):
            st_sec = s0 / eff_fps
            dur_s = (s1 - s0) / eff_fps
            lbl = f"win_{w_idx + 1}({st_sec:.1f}s-{st_sec + dur_s:.1f}s)"
            seg = mads[s0:s1]
            win_rec = _analyze_dup_slice(
                seg,
                start_sec=st_sec,
                dur_sec=dur_s,
                source="sliding_window",
                dup_mad_threshold=dup_mad_threshold,
                static_hold_min_run=static_hold_min_run,
                label=lbl,
            )
            sampled_windows.append(win_rec)
            if win_rec["is_static_window"]:
                skipped_static_windows.append(win_rec)
                continue

            fm = _compute_segment_fluency_metrics(seg, strip_cut_spikes=True)
            fm_rec = {"label": lbl, "start_sec": round(st_sec, 3), "duration_sec": round(dur_s, 3), **fm}
            shot_metrics.append(fm_rec)
            if fm["rough"] is not None:
                max_rough_obs = fm["rough"] if max_rough_obs is None else max(max_rough_obs, fm["rough"])
                if fm["rough"] > max_roughness + 1e-9:
                    rough_violations.append({"label": lbl, "rough": fm["rough"], "max_allowed": max_roughness})
            if fm["zig_pct"] is not None:
                max_zig_obs = fm["zig_pct"] if max_zig_obs is None else max(max_zig_obs, fm["zig_pct"])
                if fm["zig_pct"] > max_zig_pct + 1e-9:
                    zig_violations.append({"label": lbl, "zig_pct": fm["zig_pct"], "max_allowed": max_zig_pct})

    active_windows = [w for w in sampled_windows if not w["is_static_window"]]
    all_windows_static = len(active_windows) == 0

    total_motion_pairs = 0
    total_mech_dups = 0
    total_raw_dups = 0
    total_non_card_pairs = 0
    for idx_m, m_val in enumerate(mads):
        if excluded_card_mask[idx_m]:
            continue
        total_non_card_pairs += 1
        if m_val < dup_mad_threshold:
            total_raw_dups += 1
        if not full_static_hold[idx_m]:
            total_motion_pairs += 1
            if m_val < dup_mad_threshold:
                total_mech_dups += 1

    dup_ratio = (
        round(total_mech_dups / float(total_motion_pairs), 4)
        if (not all_windows_static and total_motion_pairs > 0)
        else None
    )
    raw_dup_ratio = (
        round(total_raw_dups / float(total_non_card_pairs), 4)
        if total_non_card_pairs > 0
        else None
    )

    return {
        "scan_mode": mode,
        "decoded_frames": n_frames,
        "decoded_pairs": pairs_total,
        "dup_mad_threshold": dup_mad_threshold,
        "active_window_count": len(active_windows),
        "skipped_static_window_count": len(skipped_static_windows),
        "mechanical_dup_pairs": total_mech_dups,
        "motion_pairs": total_motion_pairs,
        "dup_ratio": dup_ratio,
        "raw_dup_ratio": raw_dup_ratio,
        "all_windows_static": all_windows_static,
        "sampled_windows": sampled_windows,
        "skipped_static_windows": skipped_static_windows,
        "skipped_card_shots": skipped_card_shots,
        "exempted_motion_shots": exempted_motion_shots,
        "observed_max_rough": max_rough_obs,
        "observed_max_zig_pct": max_zig_obs,
        "observed_max_int_cuts": max_int_cuts_obs,
        "observed_max_aroll_freeze_pct": max_aroll_frz_obs,
        "rough_violations": rough_violations,
        "zig_violations": zig_violations,
        "int_cut_violations": int_cut_violations,
        "aroll_freeze_violations": aroll_freeze_violations,
        "dynamic_freeze_warnings": dynamic_freeze_warnings,
        "evaluated_segment_count": len(shot_metrics),
        "segment_metrics": shot_metrics,
    }


def check_g11_playback_smoothness(
    video_path: Optional[Path] = None,
    require_smooth: bool = False,
    max_gop_frames: int = DEFAULT_MAX_GOP_FRAMES,
    max_dup_ratio: float = DEFAULT_MAX_DUP_RATIO,
    dup_mad_threshold: float = DEFAULT_DUP_MAD_THRESHOLD,
    timeout_sec: int = DEFAULT_FFMPEG_TIMEOUT_SEC,
    timeline_path: Optional[Path] = None,
    max_roughness: float = DEFAULT_MAX_ROUGHNESS,
    max_zig_pct: float = DEFAULT_MAX_ZIG_PCT,
    max_int_cuts: int = DEFAULT_MAX_INT_CUTS,
    max_aroll_freeze_pct: float = DEFAULT_MAX_AROLL_FREEZE_PCT,
    mad_stream_provider: Optional[Callable[[Path], Tuple[List[float], int]]] = None,
) -> Dict[str, Any]:
    """G11: Verify MP4 moov+faststart, packet-level max GOP, and 100% full-video streaming fluency."""
    if not require_smooth:
        return {
            "gate": "G11_playback_smoothness",
            "status": SKIP,
            "summary": "skipped (--require-smooth not set)",
            "gaps": [],
            "warnings": [],
            "metrics": {"checked": False},
        }

    gaps: List[str] = []
    warnings: List[str] = []
    if max_gop_frames <= 0:
        gaps.append(f"G11: --max-gop-frames must be positive (got {max_gop_frames})")
    if not (0.0 < max_dup_ratio <= 1.0):
        gaps.append(f"G11: --max-dup-ratio must be in (0, 1] (got {max_dup_ratio})")
    if max_roughness <= 0.0:
        gaps.append(f"G11: --max-roughness must be positive (got {max_roughness})")
    if max_zig_pct < 0.0 or max_zig_pct > 100.0:
        gaps.append(f"G11: --max-zig-pct must be in [0, 100] (got {max_zig_pct})")
    if max_int_cuts < 0:
        gaps.append(f"G11: --max-int-cuts must be >= 0 (got {max_int_cuts})")
    if max_aroll_freeze_pct < 0.0 or max_aroll_freeze_pct > 100.0:
        gaps.append(f"G11: --max-aroll-freeze-pct must be in [0, 100] (got {max_aroll_freeze_pct})")

    if video_path is None:
        gaps.append("G11: --require-smooth requires --video MP4 (fail-closed)")
        return {
            "gate": "G11_playback_smoothness",
            "status": FAIL,
            "summary": "missing --video for playback smoothness verification",
            "gaps": gaps,
            "warnings": warnings,
            "metrics": {"checked": True, "max_gop_limit": max_gop_frames, "max_dup_ratio": max_dup_ratio},
        }
    if not video_path.exists() or not video_path.is_file():
        gaps.append(f"G11: --video file does not exist: {video_path}")
        return {
            "gate": "G11_playback_smoothness",
            "status": FAIL,
            "summary": f"video not found: {video_path}",
            "gaps": gaps,
            "warnings": warnings,
            "metrics": {
                "checked": True,
                "video": str(video_path),
                "max_gop_limit": max_gop_frames,
                "max_dup_ratio": max_dup_ratio,
            },
        }
    if timeline_path is not None and (not timeline_path.exists() or not timeline_path.is_file()):
        gaps.append(f"G11: timeline/EDL file does not exist: {timeline_path}")

    # 1) MP4 moov before mdat (+faststart)
    moov_info: Dict[str, Any] = {}
    try:
        moov_info = inspect_mp4_moov_before_mdat(video_path)
    except Exception as exc:
        gaps.append(f"G11: MP4 box inspection failed: {exc}")
    else:
        if moov_info["moov_offset"] is None or moov_info["mdat_offset"] is None:
            gaps.append(
                f"G11: MP4 missing required top-level box "
                f"(moov_offset={moov_info['moov_offset']}, mdat_offset={moov_info['mdat_offset']})"
            )
        elif not moov_info["moov_before_mdat"]:
            gaps.append(
                f"G11: MP4 moov box is NOT before mdat "
                f"(moov_offset={moov_info['moov_offset']} >= mdat_offset={moov_info['mdat_offset']}; "
                "missing -movflags +faststart)"
            )

    # 2) Full-video packet-level GOP interval check
    gop_info: Dict[str, Any] = {}
    try:
        gop_info = probe_video_gop_stats(video_path, timeout_sec=timeout_sec)
    except Exception as exc:
        gaps.append(f"G11: keyframe GOP probe failed: {exc}")
    else:
        if gop_info["max_gop_frames"] > max_gop_frames:
            gaps.append(
                f"G11: max keyframe interval {gop_info['max_gop_frames']} frames "
                f"({gop_info['max_gop_sec']}s) exceeds --max-gop-frames={max_gop_frames}"
            )

    # 3) 100% full-video streaming frame-by-frame dup & fluency scan
    fluency_info: Dict[str, Any] = {}
    dur_for_scan = gop_info.get("duration_sec")
    fps_for_scan = gop_info.get("fps") or 30.0
    eff_tl_valid = timeline_path if (timeline_path is not None and timeline_path.exists() and timeline_path.is_file()) else None
    if dur_for_scan is not None and dur_for_scan > 0.0:
        try:
            fluency_info = analyze_full_video_fluency(
                video_path,
                duration_sec=dur_for_scan,
                fps=fps_for_scan,
                timeline_path=eff_tl_valid,
                dup_mad_threshold=dup_mad_threshold,
                max_roughness=max_roughness,
                max_zig_pct=max_zig_pct,
                max_int_cuts=max_int_cuts,
                max_aroll_freeze_pct=max_aroll_freeze_pct,
                mad_stream_provider=mad_stream_provider,
                timeout_sec=timeout_sec,
            )
        except Exception as exc:
            gaps.append(f"G11: full-video streaming fluency scan failed: {exc}")
        else:
            dup_ratio = fluency_info.get("dup_ratio")
            if dup_ratio is not None and dup_ratio >= max_dup_ratio - 1e-9:
                gaps.append(
                    f"G11: mechanical duplicate frame ratio {dup_ratio:.4f} ({dup_ratio * 100.0:.2f}%) "
                    f">= max_dup_ratio {max_dup_ratio:.4f} ({max_dup_ratio * 100.0:.2f}%) "
                    f"[{fluency_info['mechanical_dup_pairs']}/{fluency_info['motion_pairs']} motion pairs across "
                    f"full-video {fluency_info['decoded_frames']} frames]"
                )
            rough_v = fluency_info.get("rough_violations", [])
            if rough_v:
                detail = ", ".join(f"{v['label']}(rough={v['rough']:.3f})" for v in rough_v[:6])
                gaps.append(
                    f"G11: {len(rough_v)} segment(s) exceed max_roughness={max_roughness:.2f}: {detail}"
                )
            zig_v = fluency_info.get("zig_violations", [])
            if zig_v:
                detail = ", ".join(f"{v['label']}(zig={v['zig_pct']:.2f}%)" for v in zig_v[:6])
                gaps.append(
                    f"G11: {len(zig_v)} segment(s) exceed max_zig_pct={max_zig_pct:.1f}%: {detail}"
                )
            int_v = fluency_info.get("int_cut_violations", [])
            if int_v:
                detail = ", ".join(f"{v['shot_id']}(int_cuts={v['int_cuts']})" for v in int_v[:6])
                gaps.append(
                    f"G11: {len(int_v)} shot(s) exceed max_int_cuts={max_int_cuts}: {detail}"
                )
            frz_v = fluency_info.get("aroll_freeze_violations", [])
            if frz_v:
                detail = ", ".join(f"{v['shot_id']}(frz={v['frz_pct']:.1f}%)" for v in frz_v[:6])
                gaps.append(
                    f"G11: {len(frz_v)} non-exempt A-roll shot(s) exceed max_aroll_freeze_pct={max_aroll_freeze_pct:.1f}%: {detail}"
                )
            for w_frz in fluency_info.get("dynamic_freeze_warnings", []):
                warnings.append(
                    f"G11: dynamic shot {w_frz['shot_id']} local freeze {w_frz['frz_pct']:.1f}% "
                    f"> {w_frz['warn_threshold']:.1f}% (advisory)"
                )

    status = PASS if not gaps else FAIL
    dup_ratio_val = fluency_info.get("dup_ratio")
    dup_str = f"{dup_ratio_val * 100.0:.2f}%" if isinstance(dup_ratio_val, (int, float)) else "n/a(static)"
    summary = (
        f"moov_faststart={moov_info.get('moov_before_mdat')}, "
        f"max_gop={gop_info.get('max_gop_frames')}f/{gop_info.get('max_gop_sec')}s (<={max_gop_frames}f), "
        f"dup_ratio={dup_str} (<{max_dup_ratio * 100.0:.2f}%), "
        f"mode={fluency_info.get('scan_mode', 'n/a')}, "
        f"max_rough={fluency_info.get('observed_max_rough')}, "
        f"max_zig={fluency_info.get('observed_max_zig_pct')}%, "
        f"int_cuts={fluency_info.get('observed_max_int_cuts', 0)}, "
        f"active_win={fluency_info.get('active_window_count', 0)}, "
        f"skipped_static={fluency_info.get('skipped_static_window_count', 0)}"
        if status == PASS
        else f"{len(gaps)} playback-smoothness failure(s) "
             f"(moov_ok={moov_info.get('moov_before_mdat')}, "
             f"max_gop={gop_info.get('max_gop_frames')}, dup_ratio={dup_str}, "
             f"max_rough={fluency_info.get('observed_max_rough')}, "
             f"max_zig={fluency_info.get('observed_max_zig_pct')}%)"
    )

    return {
        "gate": "G11_playback_smoothness",
        "status": status,
        "summary": summary,
        "gaps": gaps,
        "warnings": warnings,
        "metrics": {
            "checked": True,
            "video": str(video_path),
            "timeline": str(timeline_path) if timeline_path else None,
            "moov_before_mdat": moov_info.get("moov_before_mdat"),
            "moov_offset": moov_info.get("moov_offset"),
            "mdat_offset": moov_info.get("mdat_offset"),
            "has_ftyp": moov_info.get("has_ftyp"),
            "top_boxes": moov_info.get("top_boxes", []),
            "duration_sec": gop_info.get("duration_sec"),
            "fps": gop_info.get("fps"),
            "codec_name": gop_info.get("codec_name"),
            "total_packets": gop_info.get("total_packets"),
            "keyframe_count": gop_info.get("keyframe_count"),
            "max_gop_frames": gop_info.get("max_gop_frames"),
            "min_gop_frames": gop_info.get("min_gop_frames"),
            "avg_gop_frames": gop_info.get("avg_gop_frames"),
            "max_gop_sec": gop_info.get("max_gop_sec"),
            "max_gop_limit": max_gop_frames,
            "max_dup_ratio": max_dup_ratio,
            "dup_mad_threshold": dup_mad_threshold,
            "scan_mode": fluency_info.get("scan_mode"),
            "decoded_frames": fluency_info.get("decoded_frames"),
            "decoded_pairs": fluency_info.get("decoded_pairs"),
            "dup_ratio": dup_ratio_val,
            "raw_dup_ratio": fluency_info.get("raw_dup_ratio"),
            "mechanical_dup_pairs": fluency_info.get("mechanical_dup_pairs"),
            "motion_pairs": fluency_info.get("motion_pairs"),
            "active_window_count": fluency_info.get("active_window_count", 0),
            "skipped_static_window_count": fluency_info.get("skipped_static_window_count", 0),
            "all_windows_static": fluency_info.get("all_windows_static", False),
            "sampled_windows": fluency_info.get("sampled_windows", []),
            "skipped_static_windows": fluency_info.get("skipped_static_windows", []),
            "max_roughness": max_roughness,
            "max_zig_pct": max_zig_pct,
            "max_int_cuts": max_int_cuts,
            "max_aroll_freeze_pct": max_aroll_freeze_pct,
            "observed_max_rough": fluency_info.get("observed_max_rough"),
            "observed_max_zig_pct": fluency_info.get("observed_max_zig_pct"),
            "observed_max_int_cuts": fluency_info.get("observed_max_int_cuts", 0),
            "observed_max_aroll_freeze_pct": fluency_info.get("observed_max_aroll_freeze_pct"),
            "rough_violations": fluency_info.get("rough_violations", []),
            "zig_violations": fluency_info.get("zig_violations", []),
            "int_cut_violations": fluency_info.get("int_cut_violations", []),
            "aroll_freeze_violations": fluency_info.get("aroll_freeze_violations", []),
            "dynamic_freeze_warnings": fluency_info.get("dynamic_freeze_warnings", []),
            "skipped_card_shots": fluency_info.get("skipped_card_shots", []),
            "exempted_motion_shots": fluency_info.get("exempted_motion_shots", []),
            "evaluated_segment_count": fluency_info.get("evaluated_segment_count", 0),
        },
    }


def evaluate_gates(
    resolve_log: Optional[Path] = None,
    compare_grids: Optional[List[Path]] = None,
    focus_report: Optional[Path] = None,
    bridges_path: Optional[Path] = None,
    continuity_report: Optional[Path] = None,
    min_nodes: int = DEFAULT_MIN_NODES,
    max_flashes: int = DEFAULT_MAX_FLASHES,
    allow_no_bridges: bool = False,
    max_dl25_ratio: float = DEFAULT_MAX_DL25_RATIO,
    max_cut_dwb: float = DEFAULT_MAX_CUT_DWB,
    max_cut_dtint: float = DEFAULT_MAX_CUT_DTINT,
    max_cut_dsat: float = DEFAULT_MAX_CUT_DSAT,
    include_aroll_color: bool = False,
    require_cut_color: bool = False,
    rgb_frame_sampler: Optional[Callable[[Path, float], bytes]] = None,
    max_focus_dist: float = DEFAULT_MAX_FOCUS_DIST,
    max_focus_jump_ratio: float = DEFAULT_MAX_FOCUS_JUMP_RATIO,
    strict_focus: bool = False,
    check_resolve_exit: bool = False,
    process_lister: Callable[[], List[Tuple[int, str]]] = list_host_processes,
    ae_dir: Optional[Path] = None,
    stitch_manifest: Optional[Path] = None,
    require_ae: bool = False,
    timeline_path: Optional[Path] = None,
    video_path: Optional[Path] = None,
    max_source_reuse: int = DEFAULT_MAX_SOURCE_REUSE,
    min_reuse_gap_sec: float = DEFAULT_MIN_REUSE_GAP_SEC,
    min_live_mad: float = DEFAULT_MIN_LIVE_MAD,
    frame_sampler: Optional[Callable[[Path, float], bytes]] = None,
    contact_sheet_out: Optional[Path] = None,
    sheet_min_width: int = DEFAULT_SHEET_MIN_W,
    edl_path: Optional[Path] = None,
    sfx_audit_path: Optional[Path] = None,
    mix_qa_path: Optional[Path] = None,
    stems_dir: Optional[Path] = None,
    require_av_sync: bool = False,
    max_sfx_dt_sec: float = DEFAULT_MAX_SFX_DT_SEC,
    min_sfx_over_bgm_db: float = DEFAULT_MIN_SFX_OVER_BGM_DB,
    audit_version_key: Optional[str] = None,
    corner_zoom_times: Optional[Union[str, List[float], Tuple[float, ...]]] = None,
    corner_zoom_out: Optional[Path] = None,
    require_smooth: bool = False,
    max_gop_frames: int = DEFAULT_MAX_GOP_FRAMES,
    max_dup_ratio: float = DEFAULT_MAX_DUP_RATIO,
    max_roughness: float = DEFAULT_MAX_ROUGHNESS,
    max_zig_pct: float = DEFAULT_MAX_ZIG_PCT,
    max_int_cuts: int = DEFAULT_MAX_INT_CUTS,
    max_aroll_freeze_pct: float = DEFAULT_MAX_AROLL_FREEZE_PCT,
    mad_stream_provider: Optional[Callable[[Path], Tuple[List[float], int]]] = None,
) -> Dict[str, Any]:
    """Run G1-G11 and return structured report dictionary."""
    eff_tl = edl_path if edl_path is not None else timeline_path

    g1 = check_g1_resolve_run(resolve_log, min_nodes=min_nodes)
    parsed_log = g1.pop("_parsed_log", None)
    g2 = check_g2_compare_grid(compare_grids or [])
    g3 = check_g3_flash_cap(bridges_path, max_flashes=max_flashes, allow_no_bridges=allow_no_bridges)
    g4 = check_g4_luma_jump_ratio(
        continuity_report,
        parsed_log,
        max_dl25_ratio=max_dl25_ratio,
        video_path=video_path,
        timeline_path=eff_tl,
        bridges_path=bridges_path,
        max_cut_dwb=max_cut_dwb,
        max_cut_dtint=max_cut_dtint,
        max_cut_dsat=max_cut_dsat,
        include_aroll_color=include_aroll_color,
        require_cut_color=require_cut_color,
        rgb_frame_sampler=rgb_frame_sampler,
    )
    g5 = check_g5_focus_trace(
        focus_report,
        max_focus_dist=max_focus_dist,
        max_focus_jump_ratio=max_focus_jump_ratio,
        strict_focus=strict_focus,
    )
    g6 = check_g6_resolve_exit(check_resolve_exit, process_lister=process_lister)
    g7 = check_g7_ae_project(ae_dir=ae_dir, stitch_manifest=stitch_manifest, require_ae=require_ae)
    g8 = check_g8_live_motion_dedup(
        timeline_path=timeline_path,
        video_path=video_path,
        max_source_reuse=max_source_reuse,
        min_reuse_gap_sec=min_reuse_gap_sec,
        min_live_mad=min_live_mad,
        frame_sampler=frame_sampler,
    )
    g9 = check_g9_contact_sheets(
        video_path=video_path,
        contact_sheet_out=contact_sheet_out,
        min_width=sheet_min_width,
        corner_zoom_times=corner_zoom_times,
        corner_zoom_out=corner_zoom_out,
    )
    g10 = check_g10_av_dependency_and_sfx_sync(
        edl_path=eff_tl,
        sfx_audit_path=sfx_audit_path,
        mix_qa_path=mix_qa_path,
        stems_dir=stems_dir,
        require_av_sync=require_av_sync,
        max_sfx_dt_sec=max_sfx_dt_sec,
        min_sfx_over_bgm_db=min_sfx_over_bgm_db,
        audit_version_key=audit_version_key,
    )
    g11 = check_g11_playback_smoothness(
        video_path=video_path,
        require_smooth=require_smooth,
        max_gop_frames=max_gop_frames,
        max_dup_ratio=max_dup_ratio,
        timeline_path=eff_tl,
        max_roughness=max_roughness,
        max_zig_pct=max_zig_pct,
        max_int_cuts=max_int_cuts,
        max_aroll_freeze_pct=max_aroll_freeze_pct,
        mad_stream_provider=mad_stream_provider,
    )

    gates = [g1, g2, g3, g4, g5, g6, g7, g8, g9, g10, g11]
    all_gaps: List[str] = []
    all_warnings: List[str] = []
    for g in gates:
        all_gaps.extend(g.get("gaps", []))
        all_warnings.extend(g.get("warnings", []))

    passed = all(g["status"] in (PASS, WARN, SKIP) for g in gates)
    return {
        "tool": "cinematic_gate",
        "schema_version": "1.5.0",
        "timestamp": datetime.datetime.now().isoformat(timespec="seconds"),
        "verdict": PASS if passed else FAIL,
        "exit_code": 0 if passed else 1,
        "failed_gates": [g["gate"] for g in gates if g["status"] == FAIL],
        "warn_gates": [g["gate"] for g in gates if g["status"] == WARN],
        "gaps": all_gaps,
        "warnings": all_warnings,
        "gates": {g["gate"]: g for g in gates},
    }


def format_human_report(report: Dict[str, Any]) -> str:
    lines = [f"[cinematic_gate] VERDICT={report['verdict']} (exit_code={report['exit_code']})"]
    for name, g in report["gates"].items():
        lines.append(f"  - {name:32s} [{g['status']:4s}] {g['summary']}")
    if report["gaps"]:
        lines.append("GAPS (blocking):")
        for gap in report["gaps"]:
            lines.append(f"  * {gap}")
    if report["warnings"]:
        lines.append("WARNINGS (advisory):")
        for w in report["warnings"]:
            lines.append(f"  ! {w}")
    return "\n".join(lines)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        description="Deterministic 0-token cinematic gate for Resolve 4-node grading, cut color & full-video smoothness."
    )
    p.add_argument("--resolve-log", type=Path, default=None, help="Path to Resolve real-run JSON log (G1 & G4)")
    p.add_argument(
        "--compare-grid", type=Path, action="append", default=[],
        help="Path to before/after comparison grid PNG/JPEG >= 1280x720 (G2; repeatable)",
    )
    p.add_argument("--focus-report", type=Path, default=None, help="Path to focus_trace JSON report (G5)")
    p.add_argument("--bridges", type=Path, default=None, help="Path to bridges JSON (G3 & G4 flash exclusion; fails closed if omitted unless --allow-no-bridges)")
    p.add_argument("--allow-no-bridges", action="store_true", help="Explicitly opt-in to 0 flashes when no bridges file exists")
    p.add_argument("--continuity-report", type=Path, default=None, help="Optional continuity JSON report (G4)")
    p.add_argument("--min-nodes", type=int, default=DEFAULT_MIN_NODES, help="Minimum node count per clip (default 4)")
    p.add_argument("--max-flashes", type=int, default=DEFAULT_MAX_FLASHES, help="Max allowed flash/light-leak count (default 6)")
    p.add_argument("--max-dl25-ratio", type=float, default=DEFAULT_MAX_DL25_RATIO, help="Max ratio of cuts with |dL|>25/100 (default 0.15)")
    p.add_argument("--max-cut-dwb", type=float, default=DEFAULT_MAX_CUT_DWB, help="Max allowed adjacent live cut dWB=|WB_B-WB_A| (G4, default 22.0)")
    p.add_argument("--max-cut-dtint", type=float, default=DEFAULT_MAX_CUT_DTINT, help="Max allowed adjacent live cut dTint (G4, default 10.0)")
    p.add_argument("--max-cut-dsat", type=float, default=DEFAULT_MAX_CUT_DSAT, help="Max allowed adjacent live cut dSat%% (G4, default 30.0; >22.0%% WARN)")
    p.add_argument("--include-aroll-color", action="store_true", help="Include presenter A-roll cuts in G4 color jump check")
    p.add_argument("--require-cut-color", action="store_true", help="Fail closed in G4 if neither precomputed dWB/dTint/dSat nor --video+--edl/--timeline is provided")
    p.add_argument("--max-focus-dist", type=float, default=DEFAULT_MAX_FOCUS_DIST, help="Focus jump distance threshold (default 0.35)")
    p.add_argument("--max-focus-jump-ratio", type=float, default=DEFAULT_MAX_FOCUS_JUMP_RATIO, help="Advisory/strict ratio for focus jumps > threshold (default 0.15)")
    p.add_argument("--strict-focus", action="store_true", help="Make G5 focus jump violations hard-fail")
    p.add_argument("--check-resolve-exit", action="store_true", help="Enable G6 check for lingering Resolve processes")
    p.add_argument("--ae-dir", type=Path, default=None, help="After Effects project directory containing .aep/.jsx (G7)")
    p.add_argument("--stitch-manifest", type=Path, default=None, help="AE/stitch manifest JSON declaring .aep/master_jsx/renders (G7)")
    p.add_argument("--require-ae", action="store_true", help="Force G7 fail-closed even if --ae-dir/--stitch-manifest omitted")
    p.add_argument("--timeline", type=Path, default=None, help="Timeline/EDL JSON for G4 cut color, G8 dedup/motion, G10 & G11 per-shot fluency")
    p.add_argument("--video", type=Path, default=None, help="Final delivered video MP4 for G4 cut color, G8 motion, G9 sheets/corner-zoom & G11 smoothness")
    p.add_argument("--max-source-reuse", type=int, default=DEFAULT_MAX_SOURCE_REUSE, help="Max allowed uses per live-action source (G8, default 2)")
    p.add_argument("--min-reuse-gap-sec", type=float, default=DEFAULT_MIN_REUSE_GAP_SEC, help="Min gap in seconds between same-source reuses (G8, default 30.0)")
    p.add_argument("--min-live-mad", type=float, default=DEFAULT_MIN_LIVE_MAD, help="Min compensated pixel MAD for live-action shots (G8, default 3.0)")
    p.add_argument("--contact-sheet-out", type=Path, default=None, help="Output directory for mandatory 30-frame (5x6) & first-12s (4x3) review sheets (G9)")
    p.add_argument("--sheet-min-width", type=int, default=DEFAULT_SHEET_MIN_W, help="Minimum width in pixels for generated G9 contact sheets (default 1280)")
    p.add_argument("--corner-zoom-times", type=str, default=None, help="Comma-separated timestamps in seconds for 1:1 native-pixel 240x180 four-corner zoom inspection (G9)")
    p.add_argument("--corner-zoom-out", type=Path, default=None, help="Output image path (.jpg/.png) for 1:1 four-corner zoom inspection mosaic (G9)")
    p.add_argument("--edl", type=Path, default=None, help="EDL JSON path for G4 cut color, G10 edl_sha256 & G11 per-shot fluency (falls back to --timeline)")
    p.add_argument("--sfx-audit", type=Path, default=None, help="SFX sync audit JSON (sfx_sync_audit_*.json) for G10")
    p.add_argument("--mix-qa", type=Path, default=None, help="Mix QA JSON (mix_*_qa.json) for G10")
    p.add_argument("--stems-dir", type=Path, default=None, help="Stems directory (stem2_music/stem3_fx/stem5_des WAVs) for independent PCM waveform verification (G10)")
    p.add_argument("--require-av-sync", action="store_true", help="Force G10 fail-closed even if --sfx-audit/--mix-qa/--stems-dir omitted")
    p.add_argument("--max-sfx-dt-sec", type=float, default=DEFAULT_MAX_SFX_DT_SEC, help="Max allowed SFX sync offset in seconds (G10, default 0.05)")
    p.add_argument("--min-sfx-over-bgm-db", type=float, default=DEFAULT_MIN_SFX_OVER_BGM_DB, help="Min required SFX RMS20 over BGM RMS in dB (G10, default 4.0)")
    p.add_argument("--audit-version-key", type=str, default=None, help="Optional version selector (e.g. v2/v3) for dual-version SFX audit JSONs (G10)")
    p.add_argument("--require-smooth", action="store_true", help="Enable G11 playback smoothness gate (moov faststart, max GOP, full-video streaming fluency)")
    p.add_argument("--max-gop-frames", type=int, default=DEFAULT_MAX_GOP_FRAMES, help="Max allowed keyframe interval in frames (G11, default 60)")
    p.add_argument("--max-dup-ratio", type=float, default=DEFAULT_MAX_DUP_RATIO, help="Max allowed mechanical duplicate frame ratio (G11, default 0.02)")
    p.add_argument("--max-roughness", type=float, default=DEFAULT_MAX_ROUGHNESS, help="Max allowed frame-velocity roughness (G11, default 0.65)")
    p.add_argument("--max-zig-pct", type=float, default=DEFAULT_MAX_ZIG_PCT, help="Max allowed periodic zigzag stutter pct (G11, default 3.0)")
    p.add_argument("--max-int-cuts", type=int, default=DEFAULT_MAX_INT_CUTS, help="Max allowed unintended in-shot hard cuts in EDL mode (G11, default 0)")
    p.add_argument("--max-aroll-freeze-pct", type=float, default=DEFAULT_MAX_AROLL_FREEZE_PCT, help="Max allowed non-exempt A-roll local freeze pct (G11, default 12.0)")
    p.add_argument("--out", type=Path, default=None, help="Write structured JSON report to this path")
    p.add_argument("--json", action="store_true", dest="print_json", help="Print JSON report to stdout instead of summary")
    return p


def main(argv: Optional[List[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    report = evaluate_gates(
        resolve_log=args.resolve_log,
        compare_grids=args.compare_grid,
        focus_report=args.focus_report,
        bridges_path=args.bridges,
        continuity_report=args.continuity_report,
        min_nodes=args.min_nodes,
        max_flashes=args.max_flashes,
        allow_no_bridges=args.allow_no_bridges,
        max_dl25_ratio=args.max_dl25_ratio,
        max_cut_dwb=args.max_cut_dwb,
        max_cut_dtint=args.max_cut_dtint,
        max_cut_dsat=args.max_cut_dsat,
        include_aroll_color=args.include_aroll_color,
        require_cut_color=args.require_cut_color,
        max_focus_dist=args.max_focus_dist,
        max_focus_jump_ratio=args.max_focus_jump_ratio,
        strict_focus=args.strict_focus,
        check_resolve_exit=args.check_resolve_exit,
        ae_dir=args.ae_dir,
        stitch_manifest=args.stitch_manifest,
        require_ae=args.require_ae,
        timeline_path=args.timeline,
        video_path=args.video,
        max_source_reuse=args.max_source_reuse,
        min_reuse_gap_sec=args.min_reuse_gap_sec,
        min_live_mad=args.min_live_mad,
        contact_sheet_out=args.contact_sheet_out,
        sheet_min_width=args.sheet_min_width,
        edl_path=args.edl,
        sfx_audit_path=args.sfx_audit,
        mix_qa_path=args.mix_qa,
        stems_dir=args.stems_dir,
        require_av_sync=args.require_av_sync,
        max_sfx_dt_sec=args.max_sfx_dt_sec,
        min_sfx_over_bgm_db=args.min_sfx_over_bgm_db,
        audit_version_key=args.audit_version_key,
        corner_zoom_times=args.corner_zoom_times,
        corner_zoom_out=args.corner_zoom_out,
        require_smooth=args.require_smooth,
        max_gop_frames=args.max_gop_frames,
        max_dup_ratio=args.max_dup_ratio,
        max_roughness=args.max_roughness,
        max_zig_pct=args.max_zig_pct,
        max_int_cuts=args.max_int_cuts,
        max_aroll_freeze_pct=args.max_aroll_freeze_pct,
    )
    if args.out is not None:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")

    if args.print_json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        print(format_human_report(report))
    return int(report["exit_code"])


if __name__ == "__main__":
    sys.exit(main())
