#!/usr/bin/env python3
"""Pure-stdlib local pure-white frame & pixel review desk server.

Features:
- Default 127.0.0.1:0 loopback binding; optional --lan RFC1918 short-lived preview.
- Strict os.path.realpath prefix confinement (HTTP 403 on path traversal / symlink escape).
- Mandatory per-session CSPRNG token guard on all mutating/control routes under --lan (HTTP 401).
- RFC 7233 HTTP Range streaming for smooth frame-accurate HTML5 video scrubbing.
- On-demand lightweight filmstrip thumbnails and audio peak waveform strip.
- Atomic persistence to review_annotations.json and state.json with monotonic revision++.
- In-place video swap preserving all existing annotations and recording video_history[].
- Zero-byte cache cleanup (--cleanup-cache) removing thumbs/ and crops/ to 0 B.
"""
from __future__ import annotations

import argparse
import array
import hmac
import http.server
import ipaddress
import json
import math
import mimetypes
import os
import re
import secrets
import shutil
import socket
import socketserver
import subprocess
import sys
import threading
import urllib.parse
from datetime import datetime, timezone
from typing import Any, Dict, List, Optional, Sequence, Tuple

THIS_DIR = os.path.dirname(os.path.abspath(__file__))
if THIS_DIR not in sys.path:
    sys.path.insert(0, THIS_DIR)

from export_manifest import atomic_write_json, export_fix_manifest  # noqa: E402


SCHEMA_VERSION = "vf-review-desk/1"
VALID_KINDS = frozenset({"bbox", "pin", "span"})
VALID_CATEGORIES = frozenset(
    {"content", "visual", "editing", "text", "audio", "sync", "technical"}
)
VALID_SEVERITIES = frozenset({"P0", "P1", "P2"})
VALID_STATUSES = frozenset({"open", "addressed", "verified", "reopened"})
MAX_BODY_BYTES = 2 * 1024 * 1024
RANGE_RE = re.compile(r"^bytes=(\d*)-(\d*)$")


def utc_now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def format_timecode(frame_index: int, fps: float) -> str:
    safe_fps = max(1, int(round(fps if fps and fps > 0 else 30.0)))
    total_frames = max(0, int(frame_index))
    ff = total_frames % safe_fps
    total_sec = total_frames // safe_fps
    ss = total_sec % 60
    mm = (total_sec // 60) % 60
    hh = total_sec // 3600
    return f"{hh:02d}:{mm:02d}:{ss:02d}:{ff:02d}"


def _has_traversal_segment(raw_path: str) -> bool:
    if "\x00" in raw_path:
        return True
    normalized = raw_path.replace("\\", "/")
    parts = normalized.split("/")
    return any(part == ".." for part in parts)


def is_confined_path(candidate: str, allowed_roots: Sequence[str], allow_relative_dots: bool = False) -> Tuple[bool, str]:
    """Verify candidate resolves via realpath strictly within at least one allowed root."""
    if not candidate or "\x00" in candidate:
        return False, ""
    if not allow_relative_dots and _has_traversal_segment(candidate):
        return False, ""
    real_target = os.path.realpath(candidate)
    for root in allowed_roots:
        real_root = os.path.realpath(root)
        try:
            common = os.path.commonpath([real_root, real_target])
        except ValueError:
            continue
        if common == real_root:
            return True, real_target
    return False, real_target


def probe_video_metadata(video_path: str, fallback_fps: float = 30.0) -> Dict[str, Any]:
    """Probe width, height, fps, duration, and audio presence using ffprobe."""
    meta: Dict[str, Any] = {
        "path": video_path,
        "width": 1920,
        "height": 1080,
        "fps": float(fallback_fps if fallback_fps > 0 else 30.0),
        "duration_sec": 0.0,
        "has_audio": False,
    }
    ffprobe = shutil.which("ffprobe")
    if not ffprobe or not os.path.isfile(video_path):
        return meta
    cmd = [
        ffprobe,
        "-v",
        "error",
        "-print_format",
        "json",
        "-show_format",
        "-show_streams",
        video_path,
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        return meta
    try:
        info = json.loads(proc.stdout)
    except json.JSONDecodeError:
        return meta

    streams = info.get("streams") or []
    for st in streams:
        codec_type = st.get("codec_type")
        if codec_type == "video":
            if st.get("width"):
                meta["width"] = int(st["width"])
            if st.get("height"):
                meta["height"] = int(st["height"])
            rate_str = st.get("avg_frame_rate") or st.get("r_frame_rate") or ""
            if "/" in rate_str:
                num_s, den_s = rate_str.split("/", 1)
                try:
                    num, den = float(num_s), float(den_s)
                    if num > 0 and den > 0:
                        meta["fps"] = round(num / den, 4)
                except ValueError:
                    pass
            if st.get("duration"):
                try:
                    meta["duration_sec"] = round(float(st["duration"]), 4)
                except ValueError:
                    pass
        elif codec_type == "audio":
            meta["has_audio"] = True

    fmt = info.get("format") or {}
    if meta["duration_sec"] <= 0.0 and fmt.get("duration"):
        try:
            meta["duration_sec"] = round(float(fmt["duration"]), 4)
        except ValueError:
            pass
    return meta


def dir_size_bytes(path: str) -> int:
    if not os.path.exists(path):
        return 0
    total = 0
    for root, _, files in os.walk(path):
        for fn in files:
            fp = os.path.join(root, fn)
            try:
                total += os.path.getsize(fp)
            except OSError:
                pass
    return total


def cleanup_cache(state_dir: str) -> Dict[str, Any]:
    """Delete thumbs/ and crops/ directories down to 0 B while keeping annotations JSON."""
    abs_state = os.path.realpath(state_dir)
    removed: List[str] = []
    for sub in ("thumbs", "crops"):
        target = os.path.join(abs_state, sub)
        if os.path.isdir(target):
            shutil.rmtree(target)
            removed.append(sub)
        elif os.path.exists(target):
            os.unlink(target)
            removed.append(sub)
    return {
        "ok": True,
        "state_dir": abs_state,
        "removed": removed,
        "thumbs_bytes": dir_size_bytes(os.path.join(abs_state, "thumbs")),
        "crops_bytes": dir_size_bytes(os.path.join(abs_state, "crops")),
    }


def detect_lan_ip() -> str:
    """Best-effort private LAN IPv4 detection without external traffic or hardcoded IP literals."""
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            addr = str(info[4][0])
            ip_obj = ipaddress.ip_address(addr)
            if ip_obj.is_private and not ip_obj.is_loopback and not ip_obj.is_link_local:
                return addr
    except OSError:
        pass
    return "127.0.0.1"


def _is_finite(val: Any) -> bool:
    return isinstance(val, (int, float)) and not isinstance(val, bool) and math.isfinite(float(val))


class ReviewDeskStore:
    """Thread-safe state store backed by review_annotations.json and state.json."""

    def __init__(
        self,
        state_dir: str,
        video_path: str,
        allowed_roots: Sequence[str],
        fps_override: Optional[float] = None,
        project_id: Optional[str] = None,
    ) -> None:
        self.state_dir = os.path.realpath(state_dir)
        os.makedirs(self.state_dir, exist_ok=True)
        self.allowed_roots = list(dict.fromkeys(os.path.realpath(r) for r in allowed_roots))
        self.ann_path = os.path.join(self.state_dir, "review_annotations.json")
        self.state_path = os.path.join(self.state_dir, "state.json")
        self._lock = threading.Lock()
        self._state: Dict[str, Any] = {}
        self._load_or_init(video_path=video_path, fps_override=fps_override, project_id=project_id)

    def _persist_locked(self) -> None:
        atomic_write_json(self.ann_path, self._state)
        atomic_write_json(self.state_path, self._state)

    def _load_or_init(
        self,
        video_path: str,
        fps_override: Optional[float],
        project_id: Optional[str],
    ) -> None:
        with self._lock:
            if os.path.isfile(self.ann_path):
                with open(self.ann_path, "r", encoding="utf-8") as f:
                    loaded = json.load(f)
                self._state = loaded
                if video_path:
                    ok, real_v = is_confined_path(video_path, self.allowed_roots)
                    if not ok or not os.path.isfile(real_v):
                        raise PermissionError(f"video path outside allowed media roots: {video_path}")
                    cur_path = (self._state.get("video") or {}).get("path", "")
                    if os.path.realpath(cur_path) != real_v:
                        self._swap_video_locked(real_v, fps_override=fps_override)
                        return
                self._persist_locked()
                return

            ok, real_v = is_confined_path(video_path, self.allowed_roots)
            if not ok or not os.path.isfile(real_v):
                raise PermissionError(f"video path outside allowed media roots: {video_path}")
            meta = probe_video_metadata(real_v, fallback_fps=fps_override or 30.0)
            if fps_override is not None and fps_override > 0:
                meta["fps"] = float(fps_override)
            stem = os.path.splitext(os.path.basename(real_v))[0]
            self._state = {
                "schema_version": SCHEMA_VERSION,
                "project_id": project_id or stem,
                "revision": 1,
                "video": meta,
                "video_history": [],
                "annotations": [],
            }
            self._persist_locked()

    def get_state(self) -> Dict[str, Any]:
        with self._lock:
            return json.loads(json.dumps(self._state))

    def get_video_path(self) -> Tuple[bool, str]:
        with self._lock:
            raw = str((self._state.get("video") or {}).get("path") or "")
        ok, real_v = is_confined_path(raw, self.allowed_roots)
        if not ok or not os.path.isfile(real_v):
            return False, ""
        return True, real_v

    def _next_ann_id_locked(self) -> str:
        highest = 0
        for ann in self._state.get("annotations") or []:
            aid = str(ann.get("id") or "")
            if aid.startswith("ANN-") and aid[4:].isdigit():
                highest = max(highest, int(aid[4:]))
        return f"ANN-{highest + 1:03d}"

    def _validate_and_normalize_annotation(self, payload: Dict[str, Any], existing: Optional[Dict[str, Any]] = None) -> Dict[str, Any]:
        video = self._state.get("video") or {}
        frame_w = int(video.get("width") or 1920)
        frame_h = int(video.get("height") or 1080)
        fps = float(video.get("fps") or 30.0)

        merged = dict(existing or {})
        merged.update(payload)

        kind = str(merged.get("kind") or "bbox")
        if kind not in VALID_KINDS:
            raise ValueError(f"invalid kind: {kind}")

        category = str(merged.get("category") or "visual")
        if category not in VALID_CATEGORIES:
            raise ValueError(f"invalid category: {category}")

        severity = str(merged.get("severity") or "P1")
        if severity not in VALID_SEVERITIES:
            raise ValueError(f"invalid severity: {severity}")

        status = str(merged.get("status") or "open")
        if status not in VALID_STATUSES:
            raise ValueError(f"invalid status: {status}")

        if "frame" in merged and merged["frame"] is not None:
            if not _is_finite(merged["frame"]) or int(merged["frame"]) < 0:
                raise ValueError("invalid frame index")
            frame_idx = int(round(float(merged["frame"])))
            t_sec = round(frame_idx / fps, 4) if fps > 0 else 0.0
        elif "t_sec" in merged and merged["t_sec"] is not None:
            if not _is_finite(merged["t_sec"]) or float(merged["t_sec"]) < 0:
                raise ValueError("invalid t_sec")
            t_sec = round(float(merged["t_sec"]), 4)
            frame_idx = max(0, int(round(t_sec * fps)))
        else:
            frame_idx = 0
            t_sec = 0.0

        t_end_sec = merged.get("t_end_sec")
        if kind == "span":
            if t_end_sec is None or not _is_finite(t_end_sec) or float(t_end_sec) <= t_sec:
                raise ValueError("span requires t_end_sec > t_sec")
            t_end_sec = round(float(t_end_sec), 4)
        elif t_end_sec is not None:
            if not _is_finite(t_end_sec) or float(t_end_sec) < t_sec:
                raise ValueError("invalid t_end_sec")
            t_end_sec = round(float(t_end_sec), 4)

        bbox_norm: Optional[List[float]] = None
        bbox_px: Optional[List[int]] = None
        point_norm: Optional[List[float]] = None
        point_px: Optional[List[int]] = None

        if kind == "bbox":
            raw_box = merged.get("bbox_norm")
            if not isinstance(raw_box, list) or len(raw_box) != 4 or not all(_is_finite(v) for v in raw_box):
                raise ValueError("bbox_out_of_bounds: bbox_norm must be [x, y, w, h]")
            x, y, w, h = [float(v) for v in raw_box]
            eps = 1e-6
            if x < -eps or y < -eps or w <= 0.0 or h <= 0.0 or (x + w) > 1.0 + eps or (y + h) > 1.0 + eps:
                raise ValueError("bbox_out_of_bounds: coordinates must lie within [0, 1]")
            x = max(0.0, min(1.0, x))
            y = max(0.0, min(1.0, y))
            w = max(1e-6, min(1.0 - x, w))
            h = max(1e-6, min(1.0 - y, h))
            bbox_norm = [round(x, 6), round(y, 6), round(w, 6), round(h, 6)]
            px_x = max(0, min(frame_w - 1, int(round(x * frame_w))))
            px_y = max(0, min(frame_h - 1, int(round(y * frame_h))))
            px_w = max(1, min(frame_w - px_x, int(round(w * frame_w))))
            px_h = max(1, min(frame_h - px_y, int(round(h * frame_h))))
            bbox_px = [px_x, px_y, px_w, px_h]
        elif kind == "pin":
            raw_pt = merged.get("point_norm")
            if raw_pt is None and isinstance(merged.get("bbox_norm"), list) and len(merged["bbox_norm"]) >= 2:
                raw_pt = merged["bbox_norm"][:2]
            if not isinstance(raw_pt, list) or len(raw_pt) != 2 or not all(_is_finite(v) for v in raw_pt):
                raise ValueError("pin_out_of_bounds: point_norm must be [x, y]")
            px_n, py_n = float(raw_pt[0]), float(raw_pt[1])
            eps = 1e-6
            if px_n < -eps or py_n < -eps or px_n > 1.0 + eps or py_n > 1.0 + eps:
                raise ValueError("pin_out_of_bounds: point must lie within [0, 1]")
            px_n = max(0.0, min(1.0, px_n))
            py_n = max(0.0, min(1.0, py_n))
            point_norm = [round(px_n, 6), round(py_n, 6)]
            point_px = [
                max(0, min(frame_w - 1, int(round(px_n * frame_w)))),
                max(0, min(frame_h - 1, int(round(py_n * frame_h)))),
            ]

        instruction = str(merged.get("instruction") or "").strip()
        if not instruction:
            raise ValueError("instruction is required")

        ann_id = str(merged.get("id") or (existing["id"] if existing else self._next_ann_id_locked()))
        record: Dict[str, Any] = {
            "id": ann_id,
            "frame": frame_idx,
            "timecode": format_timecode(frame_idx, fps),
            "t_sec": t_sec,
            "t_end_sec": t_end_sec,
            "kind": kind,
            "bbox_norm": bbox_norm,
            "bbox_px": bbox_px,
            "point_norm": point_norm,
            "point_px": point_px,
            "category": category,
            "severity": severity,
            "status": status,
            "author": str(merged.get("author") or "reviewer"),
            "instruction": instruction,
            "crop_png": merged.get("crop_png"),
            "updated_at": utc_now_iso(),
        }
        return record

    def upsert_annotation(self, payload: Dict[str, Any], target_id: Optional[str] = None) -> Dict[str, Any]:
        with self._lock:
            annotations = self._state.setdefault("annotations", [])
            lookup_id = target_id or payload.get("id")
            existing_idx: Optional[int] = None
            existing_rec: Optional[Dict[str, Any]] = None
            if lookup_id:
                for i, item in enumerate(annotations):
                    if item.get("id") == lookup_id:
                        existing_idx = i
                        existing_rec = item
                        break
            if target_id and existing_rec is None:
                raise KeyError(f"annotation not found: {target_id}")
            record = self._validate_and_normalize_annotation(payload, existing=existing_rec)
            if existing_idx is not None:
                annotations[existing_idx] = record
            else:
                annotations.append(record)
            annotations.sort(key=lambda a: (int(a.get("frame", 0)), str(a.get("id", ""))))
            self._state["revision"] = int(self._state.get("revision", 1)) + 1
            self._persist_locked()
            return {"ok": True, "revision": self._state["revision"], "annotation": record}

    def delete_annotation(self, ann_id: str) -> Dict[str, Any]:
        with self._lock:
            annotations = self._state.setdefault("annotations", [])
            before = len(annotations)
            annotations[:] = [a for a in annotations if a.get("id") != ann_id]
            if len(annotations) == before:
                raise KeyError(f"annotation not found: {ann_id}")
            self._state["revision"] = int(self._state.get("revision", 1)) + 1
            self._persist_locked()
            return {"ok": True, "revision": self._state["revision"], "deleted_id": ann_id}

    def _swap_video_locked(self, real_new_video: str, fps_override: Optional[float] = None) -> Dict[str, Any]:
        old_video = self._state.get("video") or {}
        if old_video.get("path"):
            history = self._state.setdefault("video_history", [])
            history.append(
                {
                    "rev": int(self._state.get("revision", 1)),
                    "path": old_video.get("path"),
                    "swapped_at": utc_now_iso(),
                }
            )
        new_meta = probe_video_metadata(real_new_video, fallback_fps=fps_override or 30.0)
        if fps_override is not None and fps_override > 0:
            new_meta["fps"] = float(fps_override)
        self._state["video"] = new_meta
        self._state["revision"] = int(self._state.get("revision", 1)) + 1
        # Invalidate cached thumbnails & waveform for old video
        thumbs_dir = os.path.join(self.state_dir, "thumbs")
        if os.path.isdir(thumbs_dir):
            shutil.rmtree(thumbs_dir)
        self._persist_locked()
        return {
            "ok": True,
            "revision": self._state["revision"],
            "video": new_meta,
            "annotations_preserved": len(self._state.get("annotations") or []),
            "video_history": self._state.get("video_history") or [],
        }

    def swap_video(self, requested_path: str, fps_override: Optional[float] = None) -> Dict[str, Any]:
        if not requested_path or _has_traversal_segment(requested_path):
            raise PermissionError("forbidden_path: path traversal rejected")
        ok, real_new = is_confined_path(requested_path, self.allowed_roots)
        if not ok:
            raise PermissionError("forbidden_path: target outside allowed media roots")
        if not os.path.isfile(real_new):
            raise FileNotFoundError(f"video not found: {requested_path}")
        with self._lock:
            return self._swap_video_locked(real_new, fps_override=fps_override)

    def ensure_thumbs(self, max_thumbs: int = 16) -> Dict[str, Any]:
        ok, video_path = self.get_video_path()
        if not ok:
            raise PermissionError("forbidden_path")
        state = self.get_state()
        duration = float((state.get("video") or {}).get("duration_sec") or 0.0)
        thumbs_dir = os.path.join(self.state_dir, "thumbs")
        meta_file = os.path.join(thumbs_dir, "thumbs_meta.json")
        if os.path.isfile(meta_file):
            try:
                with open(meta_file, "r", encoding="utf-8") as f:
                    cached = json.load(f)
                if cached.get("video_path") == video_path:
                    return cached
            except (OSError, json.JSONDecodeError):
                pass

        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg or duration <= 0.0:
            return {"ok": True, "video_path": video_path, "thumbs": []}

        os.makedirs(thumbs_dir, exist_ok=True)
        count = max(4, min(max_thumbs, max(4, int(round(duration * 2)))))
        thumbs: List[Dict[str, Any]] = []
        for idx in range(count):
            t = (duration * idx) / max(1, count)
            fname = f"thumb_{idx:03d}.jpg"
            out_jpg = os.path.join(thumbs_dir, fname)
            cmd = [
                ffmpeg,
                "-hide_banner",
                "-loglevel",
                "error",
                "-y",
                "-ss",
                f"{t:.4f}",
                "-i",
                video_path,
                "-frames:v",
                "1",
                "-vf",
                "scale=160:-2",
                "-q:v",
                "6",
                out_jpg,
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
            if proc.returncode == 0 and os.path.isfile(out_jpg):
                thumbs.append({"index": idx, "t_sec": round(t, 3), "url": f"/thumbs/{fname}"})

        payload = {"ok": True, "video_path": video_path, "thumbs": thumbs}
        atomic_write_json(meta_file, payload)
        return payload

    def ensure_waveform(self, buckets: int = 240) -> Dict[str, Any]:
        ok, video_path = self.get_video_path()
        if not ok:
            raise PermissionError("forbidden_path")
        state = self.get_state()
        video = state.get("video") or {}
        duration = float(video.get("duration_sec") or 0.0)
        has_audio = bool(video.get("has_audio", False))
        thumbs_dir = os.path.join(self.state_dir, "thumbs")
        wf_file = os.path.join(thumbs_dir, "waveform.json")
        if os.path.isfile(wf_file):
            try:
                with open(wf_file, "r", encoding="utf-8") as f:
                    cached = json.load(f)
                if cached.get("video_path") == video_path:
                    return cached
            except (OSError, json.JSONDecodeError):
                pass

        if not has_audio:
            payload = {
                "ok": True,
                "video_path": video_path,
                "has_audio": False,
                "duration_sec": duration,
                "peaks": [],
            }
            os.makedirs(thumbs_dir, exist_ok=True)
            atomic_write_json(wf_file, payload)
            return payload

        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            return {
                "ok": True,
                "video_path": video_path,
                "has_audio": False,
                "duration_sec": duration,
                "peaks": [],
            }

        cmd = [
            ffmpeg,
            "-hide_banner",
            "-loglevel",
            "error",
            "-i",
            video_path,
            "-vn",
            "-ac",
            "1",
            "-ar",
            "4000",
            "-f",
            "s16le",
            "pipe:1",
        ]
        proc = subprocess.run(cmd, capture_output=True, check=False)
        raw = proc.stdout or b""
        if proc.returncode != 0 or len(raw) < 4:
            payload = {
                "ok": True,
                "video_path": video_path,
                "has_audio": False,
                "duration_sec": duration,
                "peaks": [],
            }
            os.makedirs(thumbs_dir, exist_ok=True)
            atomic_write_json(wf_file, payload)
            return payload

        samples = array.array("h")
        samples.frombytes(raw[: len(raw) - (len(raw) % 2)])
        if sys.byteorder != "little":
            samples.byteswap()

        n_samples = len(samples)
        n_buckets = max(32, min(buckets, n_samples))
        peaks: List[float] = []
        for i in range(n_buckets):
            start = (i * n_samples) // n_buckets
            end = max(start + 1, ((i + 1) * n_samples) // n_buckets)
            peak = 0
            for s in samples[start:end]:
                a = abs(s)
                if a > peak:
                    peak = a
            peaks.append(round(min(1.0, peak / 32768.0), 4))

        payload = {
            "ok": True,
            "video_path": video_path,
            "has_audio": True,
            "duration_sec": duration,
            "peaks": peaks,
        }
        os.makedirs(thumbs_dir, exist_ok=True)
        atomic_write_json(wf_file, payload)
        return payload


class ThreadingReviewServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(
        self,
        server_address: Tuple[str, int],
        handler_cls: Any,
        store: ReviewDeskStore,
        lan_mode: bool,
        auth_token: Optional[str],
        static_dir: str,
    ) -> None:
        self.store = store
        self.lan_mode = lan_mode
        self.auth_token = auth_token
        self.static_dir = os.path.realpath(static_dir)
        super().__init__(server_address, handler_cls)


class ReviewDeskHandler(http.server.BaseHTTPRequestHandler):
    server: ThreadingReviewServer  # type: ignore[assignment]
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt: str, *args: Any) -> None:  # quiet by default
        return

    def _send_json(self, code: int, payload: Dict[str, Any]) -> None:
        raw = (json.dumps(payload, ensure_ascii=False) + "\n").encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(raw)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(raw)

    def _check_mutation_auth(self, parsed: urllib.parse.ParseResult) -> bool:
        if not self.server.lan_mode:
            client_ip = self.client_address[0]
            if client_ip not in ("127.0.0.1", "::1", "::ffff:127.0.0.1"):
                self._send_json(403, {"error": "loopback_only"})
                return False
            return True

        expected = self.server.auth_token or ""
        provided = self.headers.get("X-Review-Token") or ""
        if not provided:
            qs = urllib.parse.parse_qs(parsed.query)
            provided = (qs.get("token") or [""])[0]
        if not expected or not provided or not hmac.compare_digest(provided, expected):
            self._send_json(401, {"error": "unauthorized", "detail": "valid review token required in --lan mode"})
            return False
        return True

    def _read_json_body(self) -> Dict[str, Any]:
        length = int(self.headers.get("Content-Length") or "0")
        if length <= 0:
            return {}
        if length > MAX_BODY_BYTES:
            raise ValueError("request body too large")
        raw = self.rfile.read(length)
        data = json.loads(raw.decode("utf-8"))
        if not isinstance(data, dict):
            raise ValueError("JSON object expected")
        return data

    def _serve_confined_file(self, root_dir: str, rel_subpath: str, default_mime: str = "application/octet-stream", support_range: bool = False) -> None:
        unquoted = urllib.parse.unquote(rel_subpath).lstrip("/")
        if not unquoted or _has_traversal_segment(unquoted):
            self._send_json(403, {"error": "forbidden_path"})
            return
        candidate = os.path.join(root_dir, unquoted)
        ok, real_path = is_confined_path(candidate, [root_dir])
        if not ok:
            self._send_json(403, {"error": "forbidden_path"})
            return
        if not os.path.isfile(real_path):
            self._send_json(404, {"error": "not_found"})
            return
        self._stream_file(real_path, default_mime=default_mime, support_range=support_range)

    def _stream_file(self, real_path: str, default_mime: str = "application/octet-stream", support_range: bool = False, head_only: bool = False) -> None:
        size = os.path.getsize(real_path)
        mime, _ = mimetypes.guess_type(real_path)
        content_type = mime or default_mime
        range_hdr = self.headers.get("Range") if support_range else None

        if range_hdr and size > 0:
            m = RANGE_RE.match(range_hdr.strip())
            if not m:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            start_s, end_s = m.group(1), m.group(2)
            if start_s == "" and end_s == "":
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            if start_s == "":
                suffix = int(end_s)
                start = max(0, size - suffix)
                end = size - 1
            else:
                start = int(start_s)
                end = int(end_s) if end_s else size - 1
            if start >= size or end < start:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{size}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            end = min(end, size - 1)
            length = end - start + 1
            self.send_response(206)
            self.send_header("Content-Type", content_type)
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Range", f"bytes {start}-{end}/{size}")
            self.send_header("Content-Length", str(length))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            if head_only:
                return
            with open(real_path, "rb") as f:
                f.seek(start)
                remaining = length
                while remaining > 0:
                    chunk = f.read(min(65536, remaining))
                    if not chunk:
                        break
                    try:
                        self.wfile.write(chunk)
                    except (BrokenPipeError, ConnectionResetError):
                        break
                    remaining -= len(chunk)
            return

        self.send_response(200)
        self.send_header("Content-Type", content_type)
        if support_range:
            self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(size))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if head_only:
            return
        with open(real_path, "rb") as f:
            while True:
                chunk = f.read(65536)
                if not chunk:
                    break
                try:
                    self.wfile.write(chunk)
                except (BrokenPipeError, ConnectionResetError):
                    break

    def do_HEAD(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/video":
            ok, real_v = self.server.store.get_video_path()
            if not ok:
                self._send_json(403, {"error": "forbidden_path"})
                return
            self._stream_file(real_v, default_mime="video/mp4", support_range=True, head_only=True)
            return
        self.send_response(404)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path

        if path in ("/", "/index.html"):
            self._serve_confined_file(self.server.static_dir, "index.html", default_mime="text/html; charset=utf-8")
            return
        if path == "/video":
            ok, real_v = self.server.store.get_video_path()
            if not ok:
                self._send_json(403, {"error": "forbidden_path"})
                return
            self._stream_file(real_v, default_mime="video/mp4", support_range=True)
            return
        if path == "/api/state":
            state = self.server.store.get_state()
            state["lan_mode"] = self.server.lan_mode
            self._send_json(200, state)
            return
        if path == "/api/thumbs":
            try:
                res = self.server.store.ensure_thumbs()
                self._send_json(200, res)
            except PermissionError:
                self._send_json(403, {"error": "forbidden_path"})
            return
        if path == "/api/waveform":
            try:
                res = self.server.store.ensure_waveform()
                self._send_json(200, res)
            except PermissionError:
                self._send_json(403, {"error": "forbidden_path"})
            return
        if path == "/api/export-manifest":
            if not self._check_mutation_auth(parsed):
                return
            try:
                res = export_fix_manifest(state_dir=self.server.store.state_dir)
                self._send_json(200, res)
            except Exception as exc:
                self._send_json(500, {"error": "export_failed", "detail": str(exc)})
            return
        if path.startswith("/thumbs/"):
            thumbs_root = os.path.join(self.server.store.state_dir, "thumbs")
            self._serve_confined_file(thumbs_root, path[len("/thumbs/") :], default_mime="image/jpeg")
            return
        if path.startswith("/crops/"):
            crops_root = os.path.join(self.server.store.state_dir, "crops")
            self._serve_confined_file(crops_root, path[len("/crops/") :], default_mime="image/png")
            return

        self._send_json(404, {"error": "not_found"})

    def do_POST(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        if not self._check_mutation_auth(parsed):
            return

        if path == "/api/annotations":
            try:
                body = self._read_json_body()
                res = self.server.store.upsert_annotation(body)
                self._send_json(200, res)
            except (ValueError, json.JSONDecodeError) as exc:
                self._send_json(400, {"error": "validation_error", "detail": str(exc)})
            except KeyError as exc:
                self._send_json(404, {"error": "not_found", "detail": str(exc)})
            return

        if path == "/api/swap-video":
            try:
                body = self._read_json_body()
                req_path = str(body.get("path") or "")
                fps_ov = body.get("fps")
                res = self.server.store.swap_video(
                    req_path,
                    fps_override=float(fps_ov) if fps_ov is not None else None,
                )
                self._send_json(200, res)
            except PermissionError as exc:
                self._send_json(403, {"error": "forbidden_path", "detail": str(exc)})
            except FileNotFoundError as exc:
                self._send_json(404, {"error": "not_found", "detail": str(exc)})
            except (ValueError, json.JSONDecodeError) as exc:
                self._send_json(400, {"error": "validation_error", "detail": str(exc)})
            return

        if path == "/api/export-manifest":
            try:
                body = self._read_json_body()
                res = export_fix_manifest(
                    state_dir=self.server.store.state_dir,
                    include_all=bool(body.get("include_all", False)),
                )
                self._send_json(200, res)
            except Exception as exc:
                self._send_json(500, {"error": "export_failed", "detail": str(exc)})
            return

        if path == "/api/cleanup-cache":
            res = cleanup_cache(self.server.store.state_dir)
            self._send_json(200, res)
            return

        if path == "/api/shutdown":
            self._send_json(200, {"ok": True, "shutting_down": True})
            threading.Thread(target=self.server.shutdown, daemon=True).start()
            return

        self._send_json(404, {"error": "not_found"})

    def do_PATCH(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        if not self._check_mutation_auth(parsed):
            return
        if path.startswith("/api/annotations/"):
            ann_id = urllib.parse.unquote(path[len("/api/annotations/") :]).strip("/")
            try:
                body = self._read_json_body()
                res = self.server.store.upsert_annotation(body, target_id=ann_id)
                self._send_json(200, res)
            except KeyError as exc:
                self._send_json(404, {"error": "not_found", "detail": str(exc)})
            except (ValueError, json.JSONDecodeError) as exc:
                self._send_json(400, {"error": "validation_error", "detail": str(exc)})
            return
        self._send_json(404, {"error": "not_found"})

    def do_PUT(self) -> None:
        self.do_PATCH()

    def do_DELETE(self) -> None:
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        if not self._check_mutation_auth(parsed):
            return
        if path.startswith("/api/annotations/"):
            ann_id = urllib.parse.unquote(path[len("/api/annotations/") :]).strip("/")
            try:
                res = self.server.store.delete_annotation(ann_id)
                self._send_json(200, res)
            except KeyError as exc:
                self._send_json(404, {"error": "not_found", "detail": str(exc)})
            return
        self._send_json(404, {"error": "not_found"})


def create_server(
    video_path: str,
    state_dir: str,
    media_roots: Optional[Sequence[str]] = None,
    fps_override: Optional[float] = None,
    project_id: Optional[str] = None,
    host: Optional[str] = None,
    port: int = 0,
    lan: bool = False,
    token: Optional[str] = None,
) -> Tuple[ThreadingReviewServer, Dict[str, Any]]:
    roots: List[str] = []
    if media_roots:
        roots.extend(media_roots)
    else:
        roots.append(os.path.dirname(os.path.abspath(video_path)))
    roots.append(os.path.abspath(state_dir))

    store = ReviewDeskStore(
        state_dir=state_dir,
        video_path=video_path,
        allowed_roots=roots,
        fps_override=fps_override,
        project_id=project_id,
    )
    bind_host = host if host else ("0.0.0.0" if lan else "127.0.0.1")
    auth_token = (token or secrets.token_hex(16)) if lan else None
    static_dir = os.path.join(THIS_DIR, "static")

    httpd = ThreadingReviewServer(
        (bind_host, int(port)),
        ReviewDeskHandler,
        store=store,
        lan_mode=lan,
        auth_token=auth_token,
        static_dir=static_dir,
    )
    actual_port = httpd.server_address[1]
    display_host = detect_lan_ip() if (lan and bind_host == "0.0.0.0") else bind_host
    base_url = f"http://{display_host}:{actual_port}/"
    info: Dict[str, Any] = {
        "ok": True,
        "pid": os.getpid(),
        "host": bind_host,
        "port": actual_port,
        "lan": lan,
        "url": base_url,
        "url_with_token": f"{base_url}?token={auth_token}" if auth_token else base_url,
        "state_dir": store.state_dir,
        "video": store.get_state().get("video"),
    }
    if auth_token:
        info["token"] = auth_token
    return httpd, info


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Pure-white local pixel & frame review desk HTTP server."
    )
    parser.add_argument("--video", default="", help="Path to video file (.mp4)")
    parser.add_argument("--state-dir", required=True, help="Directory for annotations JSON and transient cache")
    parser.add_argument(
        "--media-root",
        action="append",
        default=[],
        help="Whitelisted root directory for video files (repeatable)",
    )
    parser.add_argument("--fps", type=float, default=None, help="Optional override FPS")
    parser.add_argument("--project-id", default=None, help="Optional project ID")
    parser.add_argument("--host", default=None, help="Bind host (default 127.0.0.1, or 0.0.0.0 with --lan)")
    parser.add_argument("--port", type=int, default=0, help="Bind port (default 0 = ephemeral)")
    parser.add_argument("--lan", action="store_true", help="Enable short-lived LAN preview with CSPRNG token guard")
    parser.add_argument("--token", default=None, help="Optional explicit token when --lan is set")
    parser.add_argument("--swap", default=None, help="Swap video in-place in state-dir, preserve annotations, and exit")
    parser.add_argument(
        "--cleanup-cache",
        action="store_true",
        help="Delete thumbs/ and crops/ cache in state-dir down to 0 B and exit",
    )
    args = parser.parse_args(argv)

    if args.cleanup_cache:
        res = cleanup_cache(args.state_dir)
        print(json.dumps(res, ensure_ascii=False, indent=2), flush=True)
        return 0

    if args.swap:
        roots = list(args.media_root) if args.media_root else [os.path.dirname(os.path.abspath(args.swap))]
        roots.append(os.path.abspath(args.state_dir))
        store = ReviewDeskStore(
            state_dir=args.state_dir,
            video_path=args.video or args.swap,
            allowed_roots=roots,
            fps_override=args.fps,
            project_id=args.project_id,
        )
        cur = (store.get_state().get("video") or {}).get("path", "")
        if os.path.realpath(cur) != os.path.realpath(args.swap):
            res = store.swap_video(args.swap, fps_override=args.fps)
        else:
            st = store.get_state()
            res = {
                "ok": True,
                "revision": st.get("revision", 1),
                "video": st.get("video"),
                "annotations_preserved": len(st.get("annotations") or []),
            }
        print(json.dumps(res, ensure_ascii=False, indent=2), flush=True)
        return 0

    if not args.video:
        parser.error("--video is required unless --cleanup-cache or --swap is specified")

    httpd, info = create_server(
        video_path=args.video,
        state_dir=args.state_dir,
        media_roots=args.media_root or None,
        fps_override=args.fps,
        project_id=args.project_id,
        host=args.host,
        port=args.port,
        lan=args.lan,
        token=args.token,
    )
    print(json.dumps(info, ensure_ascii=False), flush=True)
    try:
        httpd.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
