#!/usr/bin/env python3
"""cua_batch_runner.py - Cross-project desktop batch-test evidence processor.

Designed for 100x-1000x faster GUI/E2E verification:
  1. The caller runs a full multi-step GUI script (cua-driver run_script/run_steps
     or Playwright) with ZERO intermediate LLM round-trips, saving step_01.png ..
     step_N.png locally into a scratch directory.
  2. This tool scans every step PNG in milliseconds (pixel non-black / non-blank /
     non-uniform variance check + adjacent-frame duplicate detection), scans one or
     more host log files for ERROR/timeout/leak lines, stitches all step PNGs into
     a single numbered Contact Sheet grid (contact_sheet.png), and writes a compact
     summary.json so the LLM reviews the entire journey in ONE turn.

Usage:
  python cua_batch_runner.py --shots-dir <dir> [--out-sheet <path>] \
      [--log <path> ...] [--cols 4] [--thumb-width 480] [--summary-out <json>]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import re
import sys
from pathlib import Path
from typing import Any

LOG_ERR_RE = re.compile(
    r"(\bERROR\b|\bFATAL\b|\bPANIC\b|AppHang|deadlock|timed?\s*out|leaked_bytes=[1-9])",
    re.IGNORECASE,
)


def _sha256_short(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()[:12]


def _analyze_images(shots: list[Path], out_sheet: Path | None, cols: int, thumb_w: int) -> dict[str, Any]:
    try:
        from PIL import Image, ImageDraw, ImageStat  # type: ignore
    except ImportError:
        return {
            "pil_available": False,
            "steps": [{"file": p.name, "bytes": p.stat().st_size, "sha": _sha256_short(p)} for p in shots],
            "anomalies": [],
            "contact_sheet": None,
        }

    steps: list[dict[str, Any]] = []
    anomalies: list[dict[str, Any]] = []
    thumbs: list[tuple[str, Any, bool]] = []
    prev_hash: str | None = None

    for idx, p in enumerate(shots, 1):
        img = Image.open(p).convert("RGB")
        w, h = img.size
        stat = ImageStat.Stat(img)
        mean_luma = sum(stat.mean) / 3.0
        stddev = sum(stat.stddev) / 3.0
        img_hash = hashlib.md5(img.resize((32, 32)).tobytes()).hexdigest()
        same_as_prev = (prev_hash is not None) and (img_hash == prev_hash)
        prev_hash = img_hash

        flags: list[str] = []
        if mean_luma < 8.0 and stddev < 5.0:
            flags.append("NEAR_BLACK_SCREEN")
        elif mean_luma > 247.0 and stddev < 5.0:
            flags.append("NEAR_WHITE_BLANK")
        elif stddev < 2.5:
            flags.append("UNIFORM_FLAT_FRAME")

        entry = {
            "step": idx,
            "file": p.name,
            "size": f"{w}x{h}",
            "mean_luma": round(mean_luma, 1),
            "stddev": round(stddev, 1),
            "same_as_prev": same_as_prev,
            "flags": flags,
        }
        steps.append(entry)
        if flags:
            anomalies.append(entry)

        if out_sheet is not None:
            scale = thumb_w / max(1, w)
            th = max(1, int(round(h * scale)))
            thumbs.append((f"#{idx:02d} {p.stem}", img.resize((thumb_w, th)), bool(flags)))

    sheet_path_str: str | None = None
    if out_sheet is not None and thumbs:
        cols = max(1, cols)
        rows = math.ceil(len(thumbs) / cols)
        cell_h = max(t[1].size[1] for t in thumbs) + 28
        cell_w = thumb_w + 16
        canvas = Image.new("RGB", (cols * cell_w + 16, rows * cell_h + 16), (245, 246, 248))
        draw = ImageDraw.Draw(canvas)
        for i, (label, im, is_bad) in enumerate(thumbs):
            r, c = divmod(i, cols)
            x0 = 16 + c * cell_w
            y0 = 16 + r * cell_h
            border = (210, 40, 40) if is_bad else (190, 196, 204)
            draw.rectangle([x0 - 2, y0 - 2, x0 + im.size[0] + 1, y0 + im.size[1] + 22], outline=border, width=2)
            draw.rectangle([x0, y0, x0 + im.size[0], y0 + 20], fill=(210, 40, 40) if is_bad else (36, 41, 47))
            draw.text((x0 + 6, y0 + 4), label[:48], fill=(255, 255, 255))
            canvas.paste(im, (x0, y0 + 21))
        out_sheet.parent.mkdir(parents=True, exist_ok=True)
        canvas.save(out_sheet)
        sheet_path_str = str(out_sheet)

    return {
        "pil_available": True,
        "step_count": len(steps),
        "anomaly_count": len(anomalies),
        "anomalies": anomalies,
        "steps": steps,
        "contact_sheet": sheet_path_str,
    }


def _scan_logs(log_paths: list[str], tail_lines: int) -> list[dict[str, Any]]:
    results: list[dict[str, Any]] = []
    for lp in log_paths:
        p = Path(lp)
        if not p.is_file():
            results.append({"path": lp, "exists": False, "error_hits": 0, "samples": []})
            continue
        lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
        window = lines[-tail_lines:] if tail_lines > 0 else lines
        hits = [ln.strip() for ln in window if LOG_ERR_RE.search(ln)]
        results.append(
            {
                "path": str(p),
                "exists": True,
                "lines_scanned": len(window),
                "error_hits": len(hits),
                "samples": hits[-10:],
            }
        )
    return results


def main() -> int:
    ap = argparse.ArgumentParser(description="Process batch GUI test screenshots & logs in one shot.")
    ap.add_argument("--shots-dir", required=True, help="Directory containing step_*.png screenshots")
    ap.add_argument("--out-sheet", default="", help="Output Contact Sheet PNG path (default: <shots-dir>/contact_sheet.png)")
    ap.add_argument("--cols", type=int, default=4, help="Grid columns for Contact Sheet")
    ap.add_argument("--thumb-width", type=int, default=480, help="Thumbnail width in px")
    ap.add_argument("--log", action="append", default=[], help="Log file path to scan (repeatable)")
    ap.add_argument("--log-tail", type=int, default=200, help="Tail lines per log file (0=all)")
    ap.add_argument("--summary-out", default="", help="Optional JSON output file path")
    args = ap.parse_args()

    shots_dir = Path(args.shots_dir)
    if not shots_dir.is_dir():
        print(json.dumps({"ok": False, "error": f"shots-dir not found: {shots_dir}"}), file=sys.stderr)
        return 2

    out_sheet = Path(args.out_sheet) if args.out_sheet else (shots_dir / "contact_sheet.png")
    shots = sorted(
        [p for p in shots_dir.glob("*.png") if p.resolve() != out_sheet.resolve()],
        key=lambda p: p.name,
    )
    img_res = _analyze_images(shots, out_sheet if shots else None, args.cols, args.thumb_width)
    log_res = _scan_logs(args.log, args.log_tail)
    total_log_errs = sum(r["error_hits"] for r in log_res)
    ok = (img_res.get("anomaly_count", 0) == 0) and (total_log_errs == 0)

    report = {
        "ok": ok,
        "images": img_res,
        "logs": log_res,
        "total_log_errors": total_log_errs,
    }
    text = json.dumps(report, ensure_ascii=False, indent=2)
    if args.summary_out:
        Path(args.summary_out).write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
