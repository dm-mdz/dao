#!/usr/bin/env python3
"""Export AI-consumable fix_manifest_v<N>.json and 1:1 native-pixel crop PNGs.

Pure Python 3.9+ stdlib + ffmpeg/ffprobe. No external Python dependencies.
"""
from __future__ import annotations

import argparse
import json
import os
import secrets
import shutil
import struct
import subprocess
import sys
from datetime import datetime, timezone
from typing import Any, Dict, List, Optional, Tuple


SCHEMA_MANIFEST = "vf-review-fix-manifest/1"


def utc_now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def atomic_write_json(target_path: str, payload: Dict[str, Any]) -> None:
    parent = os.path.dirname(os.path.abspath(target_path))
    os.makedirs(parent, exist_ok=True)
    tmp_name = f".{os.path.basename(target_path)}.tmp.{os.getpid()}.{secrets.token_hex(4)}"
    tmp_path = os.path.join(parent, tmp_name)
    data = (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    try:
        with open(tmp_path, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp_path, target_path)
    finally:
        if os.path.exists(tmp_path):
            try:
                os.unlink(tmp_path)
            except OSError:
                pass


def find_binary(name: str) -> str:
    found = shutil.which(name)
    if found:
        return found
    raise RuntimeError(f"required binary not found in PATH: {name}")


def read_png_dimensions(png_path: str) -> Tuple[int, int]:
    """Read (width, height) directly from PNG IHDR chunk without Pillow."""
    with open(png_path, "rb") as f:
        header = f.read(24)
    if len(header) < 24 or header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR":
        raise ValueError(f"invalid PNG header: {png_path}")
    width, height = struct.unpack(">II", header[16:24])
    return int(width), int(height)


def _clamp_crop_box(
    x: int, y: int, w: int, h: int, frame_w: int, frame_h: int
) -> Tuple[int, int, int, int]:
    cx = max(0, min(int(x), max(0, frame_w - 1)))
    cy = max(0, min(int(y), max(0, frame_h - 1)))
    cw = max(1, min(int(w), frame_w - cx))
    ch = max(1, min(int(h), frame_h - cy))
    return cx, cy, cw, ch


def extract_frame_and_crop(
    video_path: str,
    frame_index: int,
    fps: float,
    out_png: str,
    crop_px: Optional[Tuple[int, int, int, int]] = None,
    ffmpeg_bin: Optional[str] = None,
) -> Tuple[int, int]:
    """Extract an exact frame (and optional 1:1 native pixel crop) via ffmpeg."""
    ffmpeg = ffmpeg_bin or find_binary("ffmpeg")
    os.makedirs(os.path.dirname(os.path.abspath(out_png)), exist_ok=True)
    safe_fps = fps if fps and fps > 0 else 30.0
    frame_idx = max(0, int(frame_index))
    t_sec = frame_idx / safe_fps

    filters: List[str] = []
    cmd: List[str] = [ffmpeg, "-hide_banner", "-loglevel", "error", "-y"]

    if frame_idx < 600:
        cmd.extend(["-i", video_path])
        filters.append(f"select=eq(n\\,{frame_idx})")
    else:
        pre_seek = max(0.0, t_sec - 1.5)
        fine_seek = t_sec - pre_seek
        cmd.extend(["-ss", f"{pre_seek:.6f}", "-i", video_path, "-ss", f"{fine_seek:.6f}"])

    if crop_px is not None:
        cx, cy, cw, ch = crop_px
        filters.append("format=rgb24")
        filters.append(f"crop={cw}:{ch}:{cx}:{cy}:exact=1")

    if filters:
        cmd.extend(["-vf", ",".join(filters)])

    cmd.extend(["-vsync", "0", "-frames:v", "1", out_png])
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0 or not os.path.isfile(out_png) or os.path.getsize(out_png) == 0:
        # Fallback seek to timestamp if exact frame index exceeded stream length
        fallback_t = max(0.0, t_sec - (1.0 / safe_fps))
        fb_filters: List[str] = []
        if crop_px is not None:
            cx, cy, cw, ch = crop_px
            fb_filters.append("format=rgb24")
            fb_filters.append(f"crop={cw}:{ch}:{cx}:{cy}:exact=1")
        fb_cmd = [
            ffmpeg,
            "-hide_banner",
            "-loglevel",
            "error",
            "-y",
            "-ss",
            f"{fallback_t:.6f}",
            "-i",
            video_path,
        ]
        if fb_filters:
            fb_cmd.extend(["-vf", ",".join(fb_filters)])
        fb_cmd.extend(["-frames:v", "1", out_png])
        fb_proc = subprocess.run(fb_cmd, capture_output=True, text=True, check=False)
        if fb_proc.returncode != 0 or not os.path.isfile(out_png):
            raise RuntimeError(
                f"ffmpeg frame extract failed (rc={proc.returncode}/{fb_proc.returncode}): "
                f"{proc.stderr.strip()} {fb_proc.stderr.strip()}"
            )
    return read_png_dimensions(out_png)


def next_manifest_version(state_dir: str) -> int:
    highest = 0
    if os.path.isdir(state_dir):
        for entry in os.listdir(state_dir):
            if entry.startswith("fix_manifest_v") and entry.endswith(".json"):
                middle = entry[len("fix_manifest_v") : -len(".json")]
                if middle.isdigit():
                    highest = max(highest, int(middle))
    return highest + 1


def export_fix_manifest(
    state_dir: str,
    video_override: Optional[str] = None,
    out_path: Optional[str] = None,
    include_all: bool = False,
    manifest_version: Optional[int] = None,
    ffmpeg_bin: Optional[str] = None,
) -> Dict[str, Any]:
    """Generate fix_manifest_v<N>.json and 1:1 crop PNGs for open annotations."""
    abs_state = os.path.realpath(state_dir)
    ann_path = os.path.join(abs_state, "review_annotations.json")
    if not os.path.isfile(ann_path):
        raise FileNotFoundError(f"annotations file not found: {ann_path}")

    with open(ann_path, "r", encoding="utf-8") as f:
        state = json.load(f)

    video_meta = state.get("video") or {}
    video_path = video_override or video_meta.get("path") or ""
    if not os.path.isabs(video_path):
        candidate = os.path.join(abs_state, video_path)
        if os.path.isfile(candidate):
            video_path = candidate
    if not video_path or not os.path.isfile(video_path):
        raise FileNotFoundError(f"video file not found for export: {video_path}")

    frame_w = int(video_meta.get("width") or 1920)
    frame_h = int(video_meta.get("height") or 1080)
    fps = float(video_meta.get("fps") or 30.0)

    crops_dir = os.path.join(abs_state, "crops")
    os.makedirs(crops_dir, exist_ok=True)

    ver = manifest_version if manifest_version is not None else next_manifest_version(abs_state)
    manifest_file = out_path or os.path.join(abs_state, f"fix_manifest_v{ver}.json")

    items: List[Dict[str, Any]] = []
    all_annotations = state.get("annotations") or []
    ffmpeg = ffmpeg_bin or find_binary("ffmpeg")

    for ann in all_annotations:
        status = ann.get("status", "open")
        if not include_all and status != "open":
            continue

        ann_id = str(ann.get("id", "ANN-000"))
        frame_idx = int(ann.get("frame", 0))
        kind = str(ann.get("kind", "bbox"))

        full_rel = f"crops/{ann_id}_f{frame_idx}_full.png"
        full_abs = os.path.join(abs_state, full_rel)
        extract_frame_and_crop(
            video_path=video_path,
            frame_index=frame_idx,
            fps=fps,
            out_png=full_abs,
            crop_px=None,
            ffmpeg_bin=ffmpeg,
        )

        crop_rel = f"crops/{ann_id}_f{frame_idx}.png"
        crop_abs = os.path.join(abs_state, crop_rel)
        crop_box: Optional[Tuple[int, int, int, int]] = None

        if kind == "bbox" and isinstance(ann.get("bbox_px"), list) and len(ann["bbox_px"]) == 4:
            bx, by, bw, bh = [int(round(v)) for v in ann["bbox_px"]]
            crop_box = _clamp_crop_box(bx, by, bw, bh, frame_w, frame_h)
        elif kind == "pin" and isinstance(ann.get("point_px"), list) and len(ann["point_px"]) == 2:
            px, py = int(round(ann["point_px"][0])), int(round(ann["point_px"][1]))
            patch = min(128, frame_w, frame_h)
            crop_box = _clamp_crop_box(px - patch // 2, py - patch // 2, patch, patch, frame_w, frame_h)

        crop_w, crop_h = extract_frame_and_crop(
            video_path=video_path,
            frame_index=frame_idx,
            fps=fps,
            out_png=crop_abs,
            crop_px=crop_box,
            ffmpeg_bin=ffmpeg,
        )

        item = dict(ann)
        item["crop_png"] = crop_rel
        item["full_frame_png"] = full_rel
        item["crop_dimensions_px"] = [crop_w, crop_h]
        if crop_box is not None:
            item["crop_region_px"] = list(crop_box)
        items.append(item)

        ann["crop_png"] = crop_rel

    manifest = {
        "schema_version": SCHEMA_MANIFEST,
        "manifest_version": ver,
        "generated_at": utc_now_iso(),
        "project_id": state.get("project_id", ""),
        "source_revision": int(state.get("revision", 1)),
        "video": dict(video_meta),
        "open_count": len(items),
        "items": items,
    }
    atomic_write_json(manifest_file, manifest)
    # Persist updated crop_png pointers in review_annotations.json & state.json
    atomic_write_json(ann_path, state)
    state_json_path = os.path.join(abs_state, "state.json")
    if os.path.isfile(state_json_path):
        atomic_write_json(state_json_path, state)

    return {
        "ok": True,
        "manifest_version": ver,
        "manifest_path": os.path.basename(manifest_file),
        "manifest_abs_path": os.path.abspath(manifest_file),
        "open_count": len(items),
        "items": items,
    }


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Export AI-consumable fix_manifest_v<N>.json and 1:1 pixel crop PNGs."
    )
    parser.add_argument("--state-dir", required=True, help="Directory holding review_annotations.json")
    parser.add_argument("--video", default=None, help="Optional override path to source video")
    parser.add_argument("--out", default=None, help="Optional explicit output manifest JSON path")
    parser.add_argument(
        "--manifest-version",
        type=int,
        default=None,
        help="Optional explicit manifest version number N for fix_manifest_v<N>.json",
    )
    parser.add_argument(
        "--include-all",
        action="store_true",
        help="Include non-open annotations in addition to open ones",
    )
    args = parser.parse_args(argv)
    result = export_fix_manifest(
        state_dir=args.state_dir,
        video_override=args.video,
        out_path=args.out,
        include_all=args.include_all,
        manifest_version=args.manifest_version,
    )
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
