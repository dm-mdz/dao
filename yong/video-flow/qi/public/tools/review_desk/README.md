# Pure-White Local Frame & Pixel Review Desk (`review_desk`)

Zero-dependency local frame-by-frame and pixel-region review desk for video production workflows (Python 3.9+ standard library + single-file pure-white HTML5/Canvas UI + `ffmpeg`/`ffprobe`).

## Files

- `server.py` — Pure stdlib HTTP server with RFC 7233 `Range` streaming, atomic persistence (`review_annotations.json` + `state.json`), on-demand filmstrip thumbnails and audio peak waveform strip, in-place video swap (`revision++`), `os.path.realpath` directory prefix confinement (HTTP `403` on escape), and `--lan` per-session CSPRNG token guard (HTTP `401` on missing/invalid token).
- `static/index.html` — Single-file pure-white (`#FFFFFF`) high-contrast UI supporting adaptive 16:9 and 9:16 viewports, `±1` / `±10` frame stepping, `1x / 2x / 4x` pixelated zoom + pan (`image-rendering: pixelated`), audio waveform strip + filmstrip timeline, `pin` / `bbox` / `span` annotations with immediate auto-save (zero copy-paste dialogs).
- `export_manifest.py` — Exports open annotations into `fix_manifest_v<N>.json` and exact 1:1 native-pixel RGB crop PNGs (`crops/<id>_f<frame>.png`).
- `test_review_desk.py` — Offline `unittest` suite covering CRUD, bounds validation (`400`), path traversal & symlink escape (`403`), `--lan` CSPRNG token guard (`401`), odd-pixel 1:1 crop verification, in-place swap, and `0 B` cache cleanup.

## Quick Start

```bash
# Start on loopback 127.0.0.1 with auto-selected ephemeral port
python3 server.py --video <clip.mp4> --state-dir <review_state_dir> --media-root <allowed_media_dir>

# Short-lived LAN preview (auto-generates 32-hex CSPRNG token required on all write/control routes)
python3 server.py --video <clip.mp4> --state-dir <review_state_dir> --media-root <allowed_media_dir> --lan

# Swap video in-place while preserving existing annotations
python3 server.py --swap <clip_v2.mp4> --state-dir <review_state_dir> --media-root <allowed_media_dir>

# Export AI-consumable fix_manifest_v<N>.json + 1:1 pixel crop PNGs
python3 export_manifest.py --state-dir <review_state_dir>

# Archive cleanup: delete thumbs/ and crops/ down to 0 B while keeping JSON
python3 server.py --cleanup-cache --state-dir <review_state_dir>
```

## Security Guardrails

1. **Path Confinement (`403`)**: `GET /video`, `POST /api/swap-video`, `GET /thumbs/*`, and `GET /crops/*` validate `os.path.realpath` strictly inside whitelisted roots (`--media-root` / `--state-dir`), rejecting `..` traversal and symlinks pointing outside.
2. **Write/Control Auth (`401` under `--lan`)**: `POST /api/annotations`, `PATCH/DELETE /api/annotations/*`, `POST /api/swap-video`, `GET/POST /api/export-manifest`, `POST /api/cleanup-cache`, and `POST /api/shutdown` require loopback origin by default, and require `X-Review-Token` or `?token=<32hex>` when `--lan` is enabled.

## Tests

```bash
python3 -m unittest -v yong/video-flow/qi/public/tools/review_desk/test_review_desk.py
```
