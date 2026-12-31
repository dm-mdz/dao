#!/usr/bin/env python3
"""Offline unit & security tests for pure-white review_desk (V09).

Covers:
1. CRUD lifecycle, atomic persistence (review_annotations.json + state.json), revision++.
2. Out-of-bounds bbox / pin / span validation rejection (HTTP 400).
3. In-place video swap preserving existing annotations + HTTP Range 206 streaming.
4. Security: realpath prefix confinement rejecting ../ and symlink escape (HTTP 403).
5. Security: --lan CSPRNG token guard rejecting unauthenticated mutations (HTTP 401).
6. 1:1 pixel crop PNG dimensions matching bbox_px and open-only fix_manifest_v1.json.
7. Zero-byte cache cleanup (--cleanup-cache -> 0 B) and graceful /api/shutdown.
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from typing import Any, Dict, Optional, Tuple

THIS_DIR = os.path.dirname(os.path.abspath(__file__))
if THIS_DIR not in sys.path:
    sys.path.insert(0, THIS_DIR)

from export_manifest import export_fix_manifest, read_png_dimensions  # noqa: E402
from server import cleanup_cache, create_server, dir_size_bytes  # noqa: E402


def _make_test_mp4(out_path: str, width: int, height: int, duration_sec: float = 1.5, with_audio: bool = True) -> None:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise unittest.SkipTest("ffmpeg not installed")
    cmd = [
        ffmpeg,
        "-hide_banner",
        "-loglevel",
        "error",
        "-y",
        "-f",
        "lavfi",
        "-i",
        f"testsrc2=size={width}x{height}:rate=30:duration={duration_sec}",
    ]
    if with_audio:
        cmd.extend(["-f", "lavfi", "-i", f"sine=frequency=440:sample_rate=48000:duration={duration_sec}"])
    cmd.extend(
        [
            "-c:v",
            "libx264",
            "-pix_fmt",
            "yuv420p",
            "-g",
            "30",
            "-movflags",
            "+faststart",
        ]
    )
    if with_audio:
        cmd.extend(["-c:a", "aac", "-b:a", "96k"])
    cmd.append(out_path)
    proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if proc.returncode != 0:
        raise RuntimeError(f"failed to synthesize test video: {proc.stderr}")


def _http_req(
    url: str,
    method: str = "GET",
    payload: Optional[Dict[str, Any]] = None,
    headers: Optional[Dict[str, str]] = None,
) -> Tuple[int, Dict[str, str], bytes]:
    hdrs = dict(headers or {})
    data: Optional[bytes] = None
    if payload is not None:
        data = json.dumps(payload).encode("utf-8")
        hdrs.setdefault("Content-Type", "application/json")
    req = urllib.request.Request(url, data=data, headers=hdrs, method=method)
    try:
        with urllib.request.urlopen(req, timeout=10) as resp:
            return resp.status, dict(resp.headers.items()), resp.read()
    except urllib.error.HTTPError as err:
        return err.code, dict(err.headers.items()), err.read()


class ReviewDeskTestCase(unittest.TestCase):
    def setUp(self) -> None:
        self.base_dir = tempfile.mkdtemp(prefix="vf_review_desk_test_")
        self.media_root = os.path.join(self.base_dir, "media")
        self.outside_dir = os.path.join(self.base_dir, "outside")
        self.state_dir = os.path.join(self.base_dir, "desk_state")
        os.makedirs(self.media_root, exist_ok=True)
        os.makedirs(self.outside_dir, exist_ok=True)
        os.makedirs(self.state_dir, exist_ok=True)

        self.video_16x9 = os.path.join(self.media_root, "clip_v1.mp4")
        self.video_9x16 = os.path.join(self.media_root, "clip_v2_vertical.mp4")
        self.outside_video = os.path.join(self.outside_dir, "secret.mp4")
        _make_test_mp4(self.video_16x9, 640, 360, duration_sec=1.5, with_audio=True)
        _make_test_mp4(self.video_9x16, 360, 640, duration_sec=1.5, with_audio=False)
        shutil.copy2(self.video_16x9, self.outside_video)
        self._servers = []

    def tearDown(self) -> None:
        for srv, th in self._servers:
            try:
                srv.shutdown()
                srv.server_close()
            except Exception:
                pass
            th.join(timeout=3)
        shutil.rmtree(self.base_dir, ignore_errors=True)

    def _start_server(self, lan: bool = False) -> Tuple[str, Dict[str, Any]]:
        httpd, info = create_server(
            video_path=self.video_16x9,
            state_dir=self.state_dir,
            media_roots=[self.media_root],
            lan=lan,
            host="127.0.0.1",
            port=0,
        )
        th = threading.Thread(target=httpd.serve_forever, kwargs={"poll_interval": 0.05}, daemon=True)
        th.start()
        self._servers.append((httpd, th))
        return info["url"].rstrip("/"), info

    def test_crud_bounds_swap_export_and_cache_cleanup(self) -> None:
        base_url, _ = self._start_server(lan=False)

        # 1. Pure-white static page & HTTP Range streaming
        code, hdrs, body = _http_req(f"{base_url}/")
        self.assertEqual(code, 200)
        self.assertIn(b"--bg: #FFFFFF", body)
        self.assertIn(b"pixelated", body)

        code, hdrs, part = _http_req(f"{base_url}/video", headers={"Range": "bytes=0-1023"})
        self.assertEqual(code, 206)
        self.assertEqual(len(part), 1024)
        self.assertTrue(hdrs.get("Content-Range", "").startswith("bytes 0-1023/"))

        # 2. Bbox / pin / span out-of-bounds rejection (400)
        for bad_payload in (
            {"kind": "bbox", "frame": 10, "bbox_norm": [-0.1, 0.2, 0.3, 0.3], "instruction": "bad x"},
            {"kind": "bbox", "frame": 10, "bbox_norm": [0.8, 0.2, 0.3, 0.3], "instruction": "overflow w"},
            {"kind": "bbox", "frame": 10, "bbox_norm": [0.2, 0.2, 0.0, 0.3], "instruction": "zero w"},
            {"kind": "pin", "frame": 10, "point_norm": [1.2, 0.5], "instruction": "bad pin"},
            {"kind": "span", "frame": 30, "t_sec": 1.0, "t_end_sec": 0.5, "instruction": "bad span"},
        ):
            c, _, _ = _http_req(f"{base_url}/api/annotations", method="POST", payload=bad_payload)
            self.assertEqual(c, 400, f"expected 400 for {bad_payload}")

        # 3. Create bbox + pin annotations and verify atomic persistence + revision++
        c1, _, b1 = _http_req(
            f"{base_url}/api/annotations",
            method="POST",
            payload={
                "kind": "bbox",
                "frame": 15,
                "bbox_norm": [0.25, 0.25, 0.5, 0.5],
                "category": "visual",
                "severity": "P1",
                "instruction": "sharpen center element",
            },
        )
        self.assertEqual(c1, 200)
        r1 = json.loads(b1.decode("utf-8"))
        self.assertEqual(r1["revision"], 2)
        self.assertEqual(r1["annotation"]["id"], "ANN-001")
        self.assertEqual(r1["annotation"]["bbox_px"], [160, 90, 320, 180])

        c2, _, b2 = _http_req(
            f"{base_url}/api/annotations",
            method="POST",
            payload={
                "kind": "pin",
                "frame": 20,
                "point_norm": [0.5, 0.5],
                "category": "audio",
                "severity": "P2",
                "instruction": "check sfx transient",
            },
        )
        self.assertEqual(c2, 200)
        r2 = json.loads(b2.decode("utf-8"))
        self.assertEqual(r2["revision"], 3)
        self.assertEqual(r2["annotation"]["id"], "ANN-002")

        # Mark ANN-002 addressed so export only includes open ANN-001
        c3, _, _ = _http_req(
            f"{base_url}/api/annotations/ANN-002",
            method="PATCH",
            payload={"status": "addressed"},
        )
        self.assertEqual(c3, 200)

        # Verify both review_annotations.json & state.json persisted atomically
        self.assertTrue(os.path.isfile(os.path.join(self.state_dir, "review_annotations.json")))
        self.assertTrue(os.path.isfile(os.path.join(self.state_dir, "state.json")))

        # 4. Timeline waveform (audio present) & thumbs generation
        cw, _, bw = _http_req(f"{base_url}/api/waveform")
        self.assertEqual(cw, 200)
        wf = json.loads(bw.decode("utf-8"))
        self.assertTrue(wf["has_audio"])
        self.assertGreater(len(wf["peaks"]), 16)

        ct, _, bt = _http_req(f"{base_url}/api/thumbs")
        self.assertEqual(ct, 200)
        self.assertGreater(len(json.loads(bt.decode("utf-8"))["thumbs"]), 0)

        # 5. Export fix_manifest_v1.json + verify 1:1 native pixel crop PNG
        ce, _, be = _http_req(f"{base_url}/api/export-manifest", method="POST", payload={})
        self.assertEqual(ce, 200)
        exp = json.loads(be.decode("utf-8"))
        self.assertEqual(exp["manifest_path"], "fix_manifest_v1.json")
        self.assertEqual(exp["open_count"], 1)
        crop_rel = exp["items"][0]["crop_png"]
        crop_abs = os.path.join(self.state_dir, crop_rel)
        self.assertTrue(os.path.isfile(crop_abs))
        self.assertEqual(read_png_dimensions(crop_abs), (320, 180))

        # 6. In-place video swap preserves annotations & bumps revision
        cs, _, bs = _http_req(
            f"{base_url}/api/swap-video",
            method="POST",
            payload={"path": self.video_9x16},
        )
        self.assertEqual(cs, 200)
        swapped = json.loads(bs.decode("utf-8"))
        self.assertEqual(swapped["annotations_preserved"], 2)
        self.assertEqual(swapped["video"]["width"], 360)
        self.assertEqual(swapped["video"]["height"], 640)
        self.assertEqual(len(swapped["video_history"]), 1)

        # Silent video waveform degrades cleanly
        cw2, _, bw2 = _http_req(f"{base_url}/api/waveform")
        self.assertEqual(cw2, 200)
        self.assertFalse(json.loads(bw2.decode("utf-8"))["has_audio"])

        # 7. Zero-byte cache cleanup leaves 0 B in thumbs/ & crops/
        self.assertGreater(dir_size_bytes(os.path.join(self.state_dir, "crops")), 0)
        clean_res = cleanup_cache(self.state_dir)
        self.assertEqual(clean_res["thumbs_bytes"], 0)
        self.assertEqual(clean_res["crops_bytes"], 0)
        self.assertTrue(os.path.isfile(os.path.join(self.state_dir, "review_annotations.json")))

        # 8. Delete annotation & graceful shutdown
        cd, _, _ = _http_req(f"{base_url}/api/annotations/ANN-002", method="DELETE")
        self.assertEqual(cd, 200)
        c_shut, _, _ = _http_req(f"{base_url}/api/shutdown", method="POST", payload={})
        self.assertEqual(c_shut, 200)

    def test_security_path_traversal_and_symlink_escape(self) -> None:
        base_url, _ = self._start_server(lan=False)

        # Direct ../ traversal in swap-video -> 403
        rel_escape = os.path.join(self.media_root, "..", "outside", "secret.mp4")
        c1, _, _ = _http_req(f"{base_url}/api/swap-video", method="POST", payload={"path": rel_escape})
        self.assertEqual(c1, 403)

        # Absolute path outside media_root -> 403
        c2, _, _ = _http_req(f"{base_url}/api/swap-video", method="POST", payload={"path": self.outside_video})
        self.assertEqual(c2, 403)

        # Symlink inside media_root pointing outside -> 403
        symlink_path = os.path.join(self.media_root, "escape_link.mp4")
        os.symlink(self.outside_video, symlink_path)
        c3, _, _ = _http_req(f"{base_url}/api/swap-video", method="POST", payload={"path": symlink_path})
        self.assertEqual(c3, 403)

        # Path traversal on /thumbs/ and /crops/ -> 403
        c4, _, _ = _http_req(f"{base_url}/thumbs/..%2Freview_annotations.json")
        self.assertEqual(c4, 403)
        c5, _, _ = _http_req(f"{base_url}/crops/..%2Freview_annotations.json")
        self.assertEqual(c5, 403)

        # GET /video must also enforce realpath prefix confinement if file replaced with escape symlink -> 403
        os.unlink(self.video_16x9)
        os.symlink(self.outside_video, self.video_16x9)
        c6, _, _ = _http_req(f"{base_url}/video", headers={"Range": "bytes=0-127"})
        self.assertEqual(c6, 403)

    def test_security_lan_csprng_token_guard(self) -> None:
        base_url, info = self._start_server(lan=True)
        token = info.get("token", "")
        self.assertEqual(len(token), 32)

        payload = {
            "kind": "bbox",
            "frame": 5,
            "bbox_norm": [0.1, 0.1, 0.2, 0.2],
            "instruction": "lan protected note",
        }
        # Missing token -> 401
        c1, _, _ = _http_req(f"{base_url}/api/annotations", method="POST", payload=payload)
        self.assertEqual(c1, 401)

        # Wrong token -> 401
        c2, _, _ = _http_req(
            f"{base_url}/api/annotations",
            method="POST",
            payload=payload,
            headers={"X-Review-Token": "0" * 32},
        )
        self.assertEqual(c2, 401)

        # Swap / shutdown / export without token -> 401
        c3, _, _ = _http_req(f"{base_url}/api/swap-video", method="POST", payload={"path": self.video_9x16})
        self.assertEqual(c3, 401)
        c4, _, _ = _http_req(f"{base_url}/api/shutdown", method="POST", payload={})
        self.assertEqual(c4, 401)
        c5, _, _ = _http_req(f"{base_url}/api/export-manifest", method="GET")
        self.assertEqual(c5, 401)

        # Valid X-Review-Token header -> 200
        c6, _, _ = _http_req(
            f"{base_url}/api/annotations",
            method="POST",
            payload=payload,
            headers={"X-Review-Token": token},
        )
        self.assertEqual(c6, 200)

        # Valid ?token= query param on delete & shutdown -> 200
        c7, _, _ = _http_req(f"{base_url}/api/annotations/ANN-001?token={token}", method="DELETE")
        self.assertEqual(c7, 200)
        c8, _, _ = _http_req(f"{base_url}/api/shutdown?token={token}", method="POST", payload={})
        self.assertEqual(c8, 200)

    def test_standalone_export_manifest_cli_helper(self) -> None:
        base_url, _ = self._start_server(lan=False)
        # Use odd native pixel coordinates/dimensions (e.g. 161x181) to verify exact=1 RGB crop on yuv420p
        _http_req(
            f"{base_url}/api/annotations",
            method="POST",
            payload={
                "kind": "bbox",
                "frame": 10,
                "bbox_norm": [101 / 640.0, 51 / 360.0, 161 / 640.0, 181 / 360.0],
                "instruction": "cli odd-px exact crop check",
            },
        )
        res = export_fix_manifest(state_dir=self.state_dir, manifest_version=1)
        self.assertEqual(res["open_count"], 1)
        self.assertEqual(res["items"][0]["bbox_px"], [101, 51, 161, 181])
        self.assertEqual(read_png_dimensions(os.path.join(self.state_dir, res["items"][0]["crop_png"])), (161, 181))


if __name__ == "__main__":
    unittest.main()
