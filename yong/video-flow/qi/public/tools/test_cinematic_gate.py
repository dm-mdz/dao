#!/usr/bin/env python3
"""Unit & adversarial fail-closed tests for cinematic_gate.py (stdlib only, brand-neutral)."""
from __future__ import annotations

import hashlib
import json
import math
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from typing import Optional
from unittest import mock

import cinematic_gate as cg


def _write_complete_png(path: Path, width: int, height: int) -> None:
    sig = b"\x89PNG\r\n\x1a\n"
    ihdr_data = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    ihdr = struct.pack(">I", len(ihdr_data)) + b"IHDR" + ihdr_data + b"\x00\x00\x00\x00"
    idat_data = b"\x78\x9c" + b"\x00" * 32
    idat = struct.pack(">I", len(idat_data)) + b"IDAT" + idat_data + b"\x00\x00\x00\x00"
    iend = struct.pack(">I", 0) + b"IEND" + b"\xae\x42\x60\x82"
    path.write_bytes(sig + ihdr + idat + iend)


def _write_complete_jpeg(path: Path, width: int, height: int) -> None:
    soi = b"\xff\xd8"
    app0_payload = b"JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00" + b"\x00" * 32
    app0 = b"\xff\xe0" + struct.pack(">H", len(app0_payload) + 2) + app0_payload
    sof0_payload = struct.pack(">BHHB", 8, height, width, 3) + b"\x01\x11\x00\x02\x11\x00\x03\x11\x00"
    sof0 = b"\xff\xc0" + struct.pack(">H", len(sof0_payload) + 2) + sof0_payload
    eoi = b"\xff\xd9"
    path.write_bytes(soi + app0 + sof0 + eoi)


def _make_valid_fixture(tmp: Path) -> dict:
    master_payload = b"PRORES_PAYLOAD_HEADER_" + (b"\x5a" * 2048)
    master = tmp / "graded_master.mov"
    master.write_bytes(master_payload)
    master_sha = hashlib.sha256(master_payload).hexdigest()

    grid = tmp / "compare_grid.png"
    _write_complete_png(grid, 1920, 1080)

    resolve_log = tmp / "resolve_run_log.json"
    resolve_log.write_text(
        json.dumps(
            {
                "resolve_runtime": {"version": "21.1.0.14"},
                "render_job": {
                    "status": "Complete (100%)",
                    "output_path": str(master),
                    "output_size_bytes": len(master_payload),
                    "output_sha256": master_sha,
                },
                "n4_dctl_gpu_real_effect_proof": {"overall_pixel_mad_255": 11.5, "verified_gpu_active": True},
                "nodes_per_shot": [
                    {"shot_id": "S01", "num_nodes": 4, "n1_cdl_ok": True, "n2_cdl_ok": True, "n3_ok": True, "n4_ok": True},
                    {"shot_id": "S02", "num_nodes": 4, "n1_cdl_ok": True, "n2_cdl_ok": True, "n3_ok": True, "n4_ok": True},
                ],
                "cut_dL_comparison_A_vs_B": [
                    {"pair": "S01->S02", "resolve_4node_b_dL_100": 14.2},
                    {"pair": "S02->S03", "resolve_4node_b_dL_100": 8.5},
                ],
            }
        ),
        encoding="utf-8",
    )

    bridges = tmp / "bridges.json"
    bridges.write_text(
        json.dumps(
            [
                {"file": "warm_dark_dip_6f", "pair": "S01->S02"},
                {"file": "bridge_flash.mov", "pair": "S02->S03"},
            ]
        ),
        encoding="utf-8",
    )

    focus = tmp / "focus_trace.json"
    focus.write_text(
        json.dumps(
            {
                "summary": {"cuts_analyzed": 10, "focus_jump_count": 0, "focus_jump_share": 0.0, "dist_max": 0.31},
                "cuts": [{"cut_index": i + 1, "dist": 0.18} for i in range(9)] + [{"cut_index": 10, "dist": 0.31}],
            }
        ),
        encoding="utf-8",
    )
    return {"master": master, "grid": grid, "log": resolve_log, "bridges": bridges, "focus": focus}


class CinematicGateTests(unittest.TestCase):
    def test_all_gates_pass_clean_fixture(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            fx = _make_valid_fixture(Path(td))
            rep = cg.evaluate_gates(
                resolve_log=fx["log"],
                compare_grids=[fx["grid"]],
                focus_report=fx["focus"],
                bridges_path=fx["bridges"],
                check_resolve_exit=True,
                process_lister=lambda: [(100, "python3"), (200, "zsh")],
            )
            self.assertEqual(rep["verdict"], cg.PASS)
            self.assertEqual(rep["exit_code"], 0)
            self.assertEqual(rep["failed_gates"], [])
            self.assertTrue(rep["gates"]["G1_resolve_real_run"]["metrics"]["master_sha256_verified"])

    def test_render_status_strict_rejects_incomplete_and_unsuccessful(self) -> None:
        for bad in ("Incomplete", "incomplete (100%)", "unsuccessful", "Complete (50%)", "Failed", "aborted", ""):
            self.assertFalse(cg.is_render_status_complete(bad), f"Should reject {bad!r}")
        for good in ("Complete", "Complete (100%)", "completed", "Succeeded", "success", "done", "OK"):
            self.assertTrue(cg.is_render_status_complete(good), f"Should accept {good!r}")

    def test_g1_anti_spoof_master_size_sha256_node_flags_and_boolean_only_dctl(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            fx = _make_valid_fixture(Path(td))
            # 1) Boolean-only DCTL proof without numeric MAD/delta must FAIL
            data = json.loads(fx["log"].read_text(encoding="utf-8"))
            data["n4_dctl_gpu_real_effect_proof"] = {"verified_gpu_active": True}
            fx["log"].write_text(json.dumps(data), encoding="utf-8")
            r_bool = cg.check_g1_resolve_run(fx["log"])
            self.assertEqual(r_bool["status"], cg.FAIL)
            self.assertIn("numeric DCTL", " ".join(r_bool["gaps"]))

            # 2) Node boolean flag False must FAIL
            data = json.loads(fx["log"].read_text(encoding="utf-8"))
            data["n4_dctl_gpu_real_effect_proof"] = {"overall_pixel_mad_255": 9.1, "verified_gpu_active": True}
            data["nodes_per_shot"][0]["n4_ok"] = False
            fx["log"].write_text(json.dumps(data), encoding="utf-8")
            r_flag = cg.check_g1_resolve_run(fx["log"])
            self.assertEqual(r_flag["status"], cg.FAIL)
            self.assertIn("S01.n4_ok=False", " ".join(r_flag["gaps"]))

            # 3) Tampered master sha256 & tiny <1024B master must FAIL
            fx["master"].write_bytes(b"TINY_FAKE_27B_MASTER_FILE!!")
            data["nodes_per_shot"][0]["n4_ok"] = True
            fx["log"].write_text(json.dumps(data), encoding="utf-8")
            r_tamper = cg.check_g1_resolve_run(fx["log"])
            self.assertEqual(r_tamper["status"], cg.FAIL)
            joined = " ".join(r_tamper["gaps"])
            self.assertIn("too small", joined)
            self.assertIn("size mismatch", joined)
            self.assertIn("sha256 mismatch", joined)

    def test_g1_rejects_silent_dctl_and_low_nodes(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            fx = _make_valid_fixture(Path(td))
            data = json.loads(fx["log"].read_text(encoding="utf-8"))
            data["nodes_per_shot"][1]["num_nodes"] = 2
            data["n4_dctl_gpu_real_effect_proof"]["overall_pixel_mad_255"] = 0.0
            data["render_job"]["status"] = "Incomplete"
            fx["log"].write_text(json.dumps(data), encoding="utf-8")

            res = cg.check_g1_resolve_run(fx["log"], min_nodes=4)
            self.assertEqual(res["status"], cg.FAIL)
            joined = " ".join(res["gaps"])
            self.assertIn("below min_nodes=4", joined)
            self.assertIn("not strictly completed", joined)
            self.assertIn("numeric DCTL", joined)

    def test_g2_complete_jpeg_and_rejects_truncated_headers(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p_ok = Path(td) / "ok.jpg"
            p_small = Path(td) / "small.png"
            p_trunc_png = Path(td) / "trunc24.png"
            p_trunc_jpg = Path(td) / "no_eoi.jpg"

            _write_complete_jpeg(p_ok, 1440, 900)
            _write_complete_png(p_small, 800, 600)
            # 24-byte truncated PNG header stub (no IDAT/IEND)
            p_trunc_png.write_bytes(b"\x89PNG\r\n\x1a\n" + struct.pack(">I", 13) + b"IHDR" + struct.pack(">II", 1920, 1080))
            # JPEG missing trailing FFD9
            p_trunc_jpg.write_bytes(b"\xff\xd8" + b"\x00" * 80)

            self.assertEqual(cg.check_g2_compare_grid([p_ok])["status"], cg.PASS)
            self.assertEqual(cg.check_g2_compare_grid([p_small])["status"], cg.FAIL)
            self.assertEqual(cg.check_g2_compare_grid([p_trunc_png])["status"], cg.FAIL)
            self.assertEqual(cg.check_g2_compare_grid([p_trunc_jpg])["status"], cg.FAIL)

    def test_g3_negative_non_int_and_missing_bridges_fail_closed(self) -> None:
        # Missing --bridges fails closed unless allow_no_bridges=True
        self.assertEqual(cg.check_g3_flash_cap(None, allow_no_bridges=False)["status"], cg.FAIL)
        self.assertEqual(cg.check_g3_flash_cap(None, allow_no_bridges=True)["status"], cg.PASS)

        with tempfile.TemporaryDirectory() as td:
            for bad_val in (-1, "3", True, 2.5):
                p = Path(td) / f"bad_{type(bad_val).__name__}.json"
                p.write_text(json.dumps({"flash_count": bad_val}), encoding="utf-8")
                res = cg.check_g3_flash_cap(p, max_flashes=6)
                self.assertEqual(res["status"], cg.FAIL, f"Should fail for flash_count={bad_val!r}")

            p_list = Path(td) / "b_list.json"
            p_list.write_text(json.dumps([{"file": "bridge_flash.mov"}] * 7), encoding="utf-8")
            self.assertEqual(cg.check_g3_flash_cap(p_list, max_flashes=6)["status"], cg.FAIL)

            p_dict = Path(td) / "b_dict.json"
            p_dict.write_text(json.dumps({"bridges": [{"type": "light_leak_16f"}] * 6}), encoding="utf-8")
            self.assertEqual(cg.check_g3_flash_cap(p_dict, max_flashes=6)["status"], cg.PASS)

    def test_g4_luma_jump_ratio_fails_over_15pct(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            cont = Path(td) / "continuity.json"
            cont.write_text(
                json.dumps(
                    {
                        "cuts": [
                            {"pair": "C1", "dL_100": 32.0},
                            {"pair": "C2", "dL_100": 28.0},
                            {"pair": "C3", "dL_100": 10.0},
                            {"pair": "C4", "dL_100": 12.0},
                        ]
                    }
                ),
                encoding="utf-8",
            )
            res = cg.check_g4_luma_jump_ratio(cont, None, max_dl25_ratio=0.15)
            self.assertEqual(res["status"], cg.FAIL)
            self.assertAlmostEqual(res["metrics"]["gt25_ratio"], 0.5)

    def test_g5_focus_warn_vs_strict_fail(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            fp = Path(td) / "focus.json"
            fp.write_text(
                json.dumps({"cuts": [{"dist": 0.20}, {"dist": 0.44}, {"dist": 0.15}]}),
                encoding="utf-8",
            )
            self.assertEqual(cg.check_g5_focus_trace(fp, strict_focus=False)["status"], cg.WARN)
            self.assertEqual(cg.check_g5_focus_trace(fp, strict_focus=True)["status"], cg.FAIL)

    def test_g6_fail_closed_on_subprocess_error_and_timeout(self) -> None:
        # 1) Non-zero subprocess exit -> FAIL
        fake_bad = subprocess.CompletedProcess(args=["ps"], returncode=1, stdout="", stderr="permission denied")
        with mock.patch.object(cg.subprocess, "run", return_value=fake_bad):
            res_rc = cg.check_g6_resolve_exit(True)
            self.assertEqual(res_rc["status"], cg.FAIL)
            self.assertIn("fail-closed", " ".join(res_rc["gaps"]))

        # 2) TimeoutExpired -> FAIL
        with mock.patch.object(cg.subprocess, "run", side_effect=subprocess.TimeoutExpired(cmd="ps", timeout=10)):
            res_to = cg.check_g6_resolve_exit(True)
            self.assertEqual(res_to["status"], cg.FAIL)
            self.assertIn("fail-closed", " ".join(res_to["gaps"]))

        # 3) No false positive on unrelated 'dns-resolver'
        r_clean = cg.check_g6_resolve_exit(True, process_lister=lambda: [(10, "dns-resolver"), (20, "python3")])
        self.assertEqual(r_clean["status"], cg.PASS)
        r_dirty = cg.check_g6_resolve_exit(True, process_lister=lambda: [(10, "python3"), (999, "Resolve")])
        self.assertEqual(r_dirty["status"], cg.FAIL)

    def test_cli_writes_json_report_and_returns_exit_code(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            fx = _make_valid_fixture(Path(td))
            out_json = Path(td) / "report.json"
            rc = cg.main(
                [
                    "--resolve-log", str(fx["log"]),
                    "--compare-grid", str(fx["grid"]),
                    "--focus-report", str(fx["focus"]),
                    "--bridges", str(fx["bridges"]),
                    "--out", str(out_json),
                ]
            )
            self.assertEqual(rc, 0)
            rep = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(rep["verdict"], cg.PASS)
            self.assertEqual(rep["schema_version"], "1.5.0")
            self.assertEqual(rep["gates"]["G7_ae_project_master"]["status"], cg.SKIP)
            self.assertEqual(rep["gates"]["G8_live_motion_and_dedup"]["status"], cg.SKIP)
            self.assertEqual(rep["gates"]["G9_review_contact_sheets"]["status"], cg.SKIP)
            self.assertEqual(rep["gates"]["G10_av_dependency_and_sfx_sync"]["status"], cg.SKIP)
            self.assertEqual(rep["gates"]["G11_playback_smoothness"]["status"], cg.SKIP)

    # ---------- G7: Real AE project & immutable master tests ----------

    @staticmethod
    def _write_valid_aep(path: Path, body_len: int = 1024) -> None:
        payload = b"svap" + (b"\x00\x01\x02\x03" * (body_len // 4))
        header = b"RIFX" + struct.pack(">I", len(payload) + 4) + b"Egg!"
        path.write_bytes(header + payload)

    def test_g7_skip_by_default_and_pass_valid_aep_with_master_include(self) -> None:
        self.assertEqual(cg.check_g7_ae_project()["status"], cg.SKIP)
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            master = root / "cards_master.jsx"
            master.write_text("function buildCard() { return 1; }\n", encoding="utf-8")
            master_sha = hashlib.sha256(master.read_bytes()).hexdigest()

            ae_dir = root / "ae_proj"
            ae_dir.mkdir()
            aep = ae_dir / "cards_v2.aep"
            self._write_valid_aep(aep)
            jsx = ae_dir / "build_cards.jsx"
            jsx.write_text(f'#include "{master.as_posix()}"\nbuildCard();\n', encoding="utf-8")

            render_mov = ae_dir / "card_01.mov"
            render_mov.write_bytes(b"PRORES_RENDER_" + b"\x11" * 2048)

            manifest = ae_dir / "ae_manifest.json"
            manifest.write_text(
                json.dumps(
                    {
                        "master_template": str(master),
                        "master_template_sha256": master_sha,
                        "aep_path": str(aep),
                        "jsx_path": str(jsx),
                        "comps": [{"comp": "card_01", "path": str(render_mov)}],
                    }
                ),
                encoding="utf-8",
            )

            res = cg.check_g7_ae_project(ae_dir=ae_dir, stitch_manifest=manifest, require_ae=True)
            self.assertEqual(res["status"], cg.PASS, res)
            self.assertEqual(res["metrics"]["valid_aep_count"], 1)
            self.assertTrue(res["metrics"]["master_sha256_verified"])
            self.assertEqual(len(res["metrics"]["master_included_by"]), 1)

    def test_g7_anti_spoof_rejects_missing_fake_header_commented_include_and_static_renders(self) -> None:
        # 1) --require-ae with nothing provided -> FAIL
        r_req = cg.check_g7_ae_project(require_ae=True)
        self.assertEqual(r_req["status"], cg.FAIL)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            empty_dir = root / "no_aep"
            empty_dir.mkdir()
            # 2) Directory with 0 .aep -> FAIL
            self.assertEqual(cg.check_g7_ae_project(ae_dir=empty_dir)["status"], cg.FAIL)

            # 3) Fake .aep with plain text bytes (no RIFX/Egg! header) -> FAIL
            fake_dir = root / "fake_aep_dir"
            fake_dir.mkdir()
            (fake_dir / "spoof.aep").write_bytes(b"NOT_A_REAL_AE_PROJECT_" * 60)
            (fake_dir / "build.jsx").write_text("var x = 1;\n", encoding="utf-8")
            r_fake = cg.check_g7_ae_project(ae_dir=fake_dir)
            self.assertEqual(r_fake["status"], cg.FAIL)
            self.assertIn("invalid AEP magic", " ".join(r_fake["gaps"]))

            # 4) Valid .aep, but commented-out #include, tampered master sha, and PNG-only renders -> FAIL
            master = root / "shared_master.jsx"
            master.write_text("function card() { return 42; }\n", encoding="utf-8")
            bad_dir = root / "bad_manifest_dir"
            bad_dir.mkdir()
            aep = bad_dir / "real.aep"
            self._write_valid_aep(aep)
            jsx = bad_dir / "build.jsx"
            jsx.write_text(f'// #include "{master.as_posix()}"\nvar fake = true;\n', encoding="utf-8")
            static_png = bad_dir / "fake_card.png"
            _write_complete_png(static_png, 1920, 1080)
            # Pad PNG so size >= 1024 to isolate static-image check
            static_png.write_bytes(static_png.read_bytes() + b"\x00" * 1024)

            manifest = bad_dir / "manifest.json"
            manifest.write_text(
                json.dumps(
                    {
                        "master_jsx": str(master),
                        "master_template_sha256": "0" * 64,
                        "aep_path": str(aep),
                        "jsx_path": str(jsx),
                        "renders": [{"path": str(static_png)}],
                    }
                ),
                encoding="utf-8",
            )
            r_bad = cg.check_g7_ae_project(ae_dir=bad_dir, stitch_manifest=manifest)
            self.assertEqual(r_bad["status"], cg.FAIL)
            joined = " ".join(r_bad["gaps"])
            self.assertIn("sha256 mismatch", joined)
            self.assertIn("no build .jsx script includes", joined)
            self.assertIn("static images", joined)

    # ---------- G8: Live-action dedup & anti-static/Ken-Burns motion tests ----------

    @staticmethod
    def _make_textured_frame(w: int, h: int, shift_x: float = 0.0, scale: float = 1.0, moving_box_x: Optional[int] = None) -> bytes:
        cx, cy = w / 2.0, h / 2.0
        buf = bytearray(w * h)
        for y in range(h):
            for x in range(w):
                # Smooth band-limited texture matching ffmpeg gblur=sigma=1.0 output
                sx = (x - cx) / scale + cx - shift_x
                sy = (y - cy) / scale + cy
                val = 128.0 + 70.0 * math.sin(sx * 0.28) * math.cos(sy * 0.25) + 35.0 * math.sin((sx + sy) * 0.15)
                buf[y * w + x] = max(0, min(255, int(round(val))))
        if moving_box_x is not None:
            # Independent local object motion (cannot be explained by global pan/zoom)
            for y in range(12, h - 12):
                for x in range(max(0, moving_box_x), min(w, moving_box_x + 24)):
                    buf[y * w + x] = 240 if (y + x) % 2 == 0 else 15
        return bytes(buf)

    def test_g8_dedup_reuse_cap_min_gap_and_missing_video_fail_closed(self) -> None:
        self.assertEqual(cg.check_g8_live_motion_dedup()["status"], cg.SKIP)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            dummy_vid = root / "delivered.mp4"
            dummy_vid.write_bytes(b"MP4_PLACEHOLDER_" * 100)

            # Live motion sampler with distinct local object positions across timestamps
            def live_sampler(_p: Path, ts: float) -> bytes:
                box_x = 18 + int((ts * 17.0) % 45)
                return self._make_textured_frame(cg._FRAME_SAMPLE_W, cg._FRAME_SAMPLE_H, moving_box_x=box_x)

            # 1) Clean timeline: max 2 uses per source, gap >= 30s, real local motion -> PASS
            tl_ok = root / "tl_ok.json"
            tl_ok.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "M1", "cat": "modern", "src_path": "/a/clip_a.mp4", "t0": 0.0, "t1": 4.0},
                            {"shot_id": "H1", "cat": "aroll", "src_path": "/a/host.mp4", "t0": 4.0, "t1": 20.0},
                            {"shot_id": "M2", "cat": "modern", "src_path": "/a/clip_b.mp4", "t0": 20.0, "t1": 25.0},
                            {"shot_id": "M3", "cat": "modern", "src_path": "/a/clip_a.mp4", "t0": 40.0, "t1": 44.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_ok = cg.check_g8_live_motion_dedup(tl_ok, dummy_vid, frame_sampler=live_sampler)
            self.assertEqual(r_ok["status"], cg.PASS, r_ok)

            # 2) Missing --video fails closed
            r_novid = cg.check_g8_live_motion_dedup(tl_ok, None, frame_sampler=live_sampler)
            self.assertEqual(r_novid["status"], cg.FAIL)
            self.assertIn("missing --video", " ".join(r_novid["gaps"]))

            # 3) Reuse > 2 and short gap < 30s -> FAIL
            tl_bad = root / "tl_bad.json"
            tl_bad.write_text(
                json.dumps(
                    {
                        "clips": [
                            {"shot_id": "M1", "cat": "modern", "src_path": "office_boss.mov", "t0": 0.0, "t1": 3.0},
                            {"shot_id": "M2", "cat": "modern", "src_path": "office_boss.mov", "t0": 10.0, "t1": 14.0},
                            {"shot_id": "M3", "cat": "modern", "src_path": "office_boss.mov", "t0": 60.0, "t1": 64.0},
                        ]
                    }
                ),
                encoding="utf-8",
            )
            r_bad = cg.check_g8_live_motion_dedup(tl_bad, dummy_vid, frame_sampler=live_sampler)
            self.assertEqual(r_bad["status"], cg.FAIL)
            joined = " ".join(r_bad["gaps"])
            self.assertIn("exceed max_source_reuse=2", joined)
            self.assertIn("reuse gap(s) < 30.0s", joined)

    def test_g8_catches_static_still_and_ken_burns_pan_zoom_fake_live(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            dummy_vid = root / "delivered.mp4"
            dummy_vid.write_bytes(b"MP4_PLACEHOLDER_" * 100)
            tl = root / "tl_static.json"
            tl.write_text(
                json.dumps(
                    {
                        "shots": [
                            {"shot_id": "STILL_1", "cat": "modern", "src_path": "empty_room.mp4", "t0": 0.0, "t1": 4.0},
                            {"shot_id": "KEN_BURNS_1", "cat": "modern", "src_path": "fake_pan.mp4", "t0": 5.0, "t1": 9.0},
                        ]
                    }
                ),
                encoding="utf-8",
            )

            base_static = self._make_textured_frame(cg._FRAME_SAMPLE_W, cg._FRAME_SAMPLE_H, shift_x=0.0, scale=1.0)

            def spoof_sampler(_p: Path, ts: float) -> bytes:
                if ts < 4.5:
                    return base_static
                # Synthesize pure Ken Burns pan + zoom on a static still (high raw MAD, near-zero compensated MAD)
                frac = (ts - 5.0) / 4.0
                return self._make_textured_frame(
                    cg._FRAME_SAMPLE_W, cg._FRAME_SAMPLE_H,
                    shift_x=frac * 6.0,
                    scale=1.0 + frac * 0.08,
                )

            res = cg.check_g8_live_motion_dedup(tl, dummy_vid, frame_sampler=spoof_sampler)
            self.assertEqual(res["status"], cg.FAIL, res)
            violated_ids = {v["shot_id"] for v in res["metrics"]["static_violations"]}
            self.assertIn("STILL_1", violated_ids)
            self.assertIn("KEN_BURNS_1", violated_ids)
            kb = next(v for v in res["metrics"]["static_violations"] if v["shot_id"] == "KEN_BURNS_1")
            self.assertGreater(kb["raw_mad_max"], 15.0)
            self.assertLess(kb["compensated_mad_02"], 3.0)

    def test_g8_catches_ancient_flow_consecutive_and_reuse_while_allowing_aroll_pool(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            dummy_vid = root / "delivered.mp4"
            dummy_vid.write_bytes(b"MP4_PLACEHOLDER_" * 100)

            def live_sampler(_p: Path, ts: float) -> bytes:
                box_x = 18 + int((ts * 19.0) % 45)
                return self._make_textured_frame(cg._FRAME_SAMPLE_W, cg._FRAME_SAMPLE_H, moving_box_x=box_x)

            # 1) Ancient/flow consecutive slices + cross-cat >2 reuse + origin_source_path dedup -> FAIL
            tl_bad = root / "tl_ancient_bad.json"
            tl_bad.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "M1", "cat": "modern_bright", "src_path": "cut1.mp4", "origin_source_path": "/raw/office_orig.mp4", "t0": 0.0, "t1": 4.0},
                            {"shot_id": "A1", "cat": "ancient_dark", "src_path": "/assets/flow_i2v/court_flow.mp4", "src_t0": 0.0, "src_t1": 3.5, "t0": 4.0, "t1": 8.0},
                            {"shot_id": "A2", "cat": "ancient_dark", "src_path": "/assets/flow_i2v/court_flow.mp4", "src_t0": 1.5, "src_t1": 5.0, "t0": 8.0, "t1": 12.0},
                            {"shot_id": "A3", "cat": "ancient_warm", "src_path": "/assets/flow_i2v/court_flow.mp4", "src_t0": 3.0, "src_t1": 7.5, "t0": 50.0, "t1": 54.0},
                            {"shot_id": "M2", "cat": "modern", "src_path": "cut2.mp4", "origin_source_path": "/raw/office_orig.mp4", "t0": 54.0, "t1": 58.0},
                            {"shot_id": "M3", "cat": "modern", "src_path": "cut3.mp4", "origin_source_path": "/raw/office_orig.mp4", "t0": 100.0, "t1": 104.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_bad = cg.check_g8_live_motion_dedup(tl_bad, dummy_vid, frame_sampler=live_sampler)
            self.assertEqual(r_bad["status"], cg.FAIL)
            self.assertEqual(r_bad["metrics"]["consecutive_same_source_count"], 1)
            self.assertEqual(r_bad["metrics"]["consecutive_same_source_violations"][0]["pair"], "A1->A2")
            over_srcs = {v["source_id"]: v["count"] for v in r_bad["metrics"]["reuse_count_violations"]}
            self.assertEqual(over_srcs.get("court_flow.mp4"), 3)
            self.assertEqual(over_srcs.get("office_orig.mp4"), 3)

            # 2) Presenter A-roll pool reused 3x non-consecutively passes; consecutive A-roll repeat fails
            tl_aroll_ok = root / "tl_aroll_ok.json"
            tl_aroll_ok.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "H1", "cat": "aroll", "src_path": "host_nod.mp4", "t0": 0.0, "t1": 4.0},
                            {"shot_id": "A1", "cat": "ancient_dark", "src_path": "scene_1_flow.mp4", "t0": 4.0, "t1": 8.0},
                            {"shot_id": "H2", "cat": "aroll", "src_path": "host_nod.mp4", "t0": 8.0, "t1": 12.0},
                            {"shot_id": "A2", "cat": "ancient_dark", "src_path": "scene_2_flow.mp4", "t0": 12.0, "t1": 16.0},
                            {"shot_id": "H3", "cat": "aroll", "src_path": "host_nod.mp4", "t0": 16.0, "t1": 20.0},
                            {"shot_id": "A3", "cat": "ancient_dark", "src_path": "scene_1_flow.mp4", "t0": 45.0, "t1": 49.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_aroll_ok = cg.check_g8_live_motion_dedup(tl_aroll_ok, None)
            self.assertEqual(r_aroll_ok["status"], cg.PASS, r_aroll_ok)
            self.assertEqual(r_aroll_ok["metrics"]["consecutive_same_source_count"], 0)

            tl_aroll_consec = root / "tl_aroll_consec.json"
            tl_aroll_consec.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "H1", "cat": "aroll", "src_path": "host_nod.mp4", "t0": 0.0, "t1": 4.0},
                            {"shot_id": "H2", "cat": "aroll", "src_path": "host_nod.mp4", "t0": 4.0, "t1": 8.0},
                            {"shot_id": "A1", "cat": "ancient_dark", "src_path": "scene_1_flow.mp4", "t0": 8.0, "t1": 12.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_aroll_bad = cg.check_g8_live_motion_dedup(tl_aroll_consec, None)
            self.assertEqual(r_aroll_bad["status"], cg.FAIL)
            self.assertEqual(r_aroll_bad["metrics"]["consecutive_same_source_count"], 1)

    # ---------- G9: Mandatory contact sheets tests ----------

    def test_g9_generates_and_validates_contact_sheets_and_fails_closed(self) -> None:
        self.assertEqual(cg.check_g9_contact_sheets()["status"], cg.SKIP)

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            out_dir = root / "sheets"

            # 1) Missing --video -> FAIL
            self.assertEqual(cg.check_g9_contact_sheets(None, out_dir)["status"], cg.FAIL)

            # 2) Generate real tiny 2-second test video via ffmpeg and run G9 end-to-end
            vid = root / "sample_live.mp4"
            gen = subprocess.run(
                [
                    "ffmpeg", "-y", "-v", "error",
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=15:duration=2",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    str(vid),
                ],
                capture_output=True, text=True, check=False, timeout=30,
            )
            self.assertEqual(gen.returncode, 0, f"ffmpeg test video generation failed: {gen.stderr}")

            res = cg.check_g9_contact_sheets(vid, out_dir, min_width=1280)
            self.assertEqual(res["status"], cg.PASS, res)
            s30 = res["metrics"]["sheets"]["full_30f_5x6"]
            s12 = res["metrics"]["sheets"]["first_12s_4x3"]
            self.assertTrue(Path(s30["path"]).exists())
            self.assertTrue(Path(s12["path"]).exists())
            self.assertGreaterEqual(s30["width"], 1280)
            self.assertGreaterEqual(s12["width"], 1280)

            # 3) Impossible min_width requirement -> FAIL
            res_small = cg.check_g9_contact_sheets(vid, root / "sheets_strict", min_width=4096)
            self.assertEqual(res_small["status"], cg.FAIL)
            self.assertIn("< required 4096px", " ".join(res_small["gaps"]))

    def test_cli_full_g1_to_g9_end_to_end_pass(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            fx = _make_valid_fixture(root)

            # Build real G7 AE fixture
            master = root / "master_lib.jsx"
            master.write_text("function drawCard(){ return true; }\n", encoding="utf-8")
            ae_dir = root / "ae"
            ae_dir.mkdir()
            aep = ae_dir / "ep_cards.aep"
            self._write_valid_aep(aep)
            jsx = ae_dir / "build.jsx"
            jsx.write_text(f'#include "{master.as_posix()}"\ndrawCard();\n', encoding="utf-8")
            ae_mov = ae_dir / "card.mov"
            ae_mov.write_bytes(b"MOV_AE_RENDER_" + b"\x22" * 2048)
            manifest = ae_dir / "manifest.json"
            manifest.write_text(
                json.dumps(
                    {
                        "master_jsx": str(master),
                        "master_template_sha256": hashlib.sha256(master.read_bytes()).hexdigest(),
                        "aep_path": str(aep),
                        "jsx_path": str(jsx),
                        "renders": [{"path": str(ae_mov)}],
                    }
                ),
                encoding="utf-8",
            )

            # Build real dynamic video via ffmpeg (moving testsrc2 pattern) for G8 & G9
            vid = root / "final_delivery.mp4"
            gen = subprocess.run(
                [
                    "ffmpeg", "-y", "-v", "error",
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=15:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    str(vid),
                ],
                capture_output=True, text=True, check=False, timeout=30,
            )
            self.assertEqual(gen.returncode, 0, gen.stderr)

            tl = root / "timeline.json"
            tl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "clip_fresh_1.mp4", "t0": 0.2, "t1": 3.8},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            sheets_dir = root / "sheets"
            out_json = root / "gate_full.json"

            rc = cg.main(
                [
                    "--resolve-log", str(fx["log"]),
                    "--compare-grid", str(fx["grid"]),
                    "--focus-report", str(fx["focus"]),
                    "--bridges", str(fx["bridges"]),
                    "--ae-dir", str(ae_dir),
                    "--stitch-manifest", str(manifest),
                    "--require-ae",
                    "--timeline", str(tl),
                    "--video", str(vid),
                    "--contact-sheet-out", str(sheets_dir),
                    "--out", str(out_json),
                ]
            )
            rep = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(rc, 0, rep)
            self.assertEqual(rep["verdict"], cg.PASS)
            for gk in ("G7_ae_project_master", "G8_live_motion_and_dedup", "G9_review_contact_sheets"):
                self.assertEqual(rep["gates"][gk]["status"], cg.PASS, rep["gates"][gk])
            self.assertEqual(rep["gates"]["G10_av_dependency_and_sfx_sync"]["status"], cg.SKIP)

    # ---------- G10: AV dependency fingerprint (edl_sha256) & SFX sync/audibility tests ----------

    @staticmethod
    def _write_test_wav(
        path: Path,
        sr: int = 16000,
        dur_sec: float = 4.0,
        bits_per_sample: int = 24,
        extensible: bool = False,
        base_amp: float = 0.0,
        pulses: Optional[list] = None,
    ) -> None:
        """Write a stereo WAV file (PCM 16/24-bit or WAVE_FORMAT_EXTENSIBLE) with optional tone/pulses."""
        nframes = int(round(sr * dur_sec))
        ch = 2
        bytes_per_sample = bits_per_sample // 8
        block_align = ch * bytes_per_sample
        samples = [0.0] * (nframes * ch)

        if base_amp > 0.0:
            for i in range(nframes):
                val = base_amp * math.sin(2.0 * math.pi * 220.0 * (i / sr))
                samples[i * 2] = val
                samples[i * 2 + 1] = val

        for t0, p_dur, amp in (pulses or []):
            i0 = max(0, int(round(t0 * sr)))
            i1 = min(nframes, int(round((t0 + p_dur) * sr)))
            for i in range(i0, i1):
                val = amp * math.sin(2.0 * math.pi * 1000.0 * ((i - i0) / sr))
                samples[i * 2] = max(-0.99, min(0.99, samples[i * 2] + val))
                samples[i * 2 + 1] = max(-0.99, min(0.99, samples[i * 2 + 1] + val))

        data_buf = bytearray()
        if bits_per_sample == 16:
            ints = [max(-32768, min(32767, int(round(s * 32767.0)))) for s in samples]
            data_buf = bytearray(struct.pack(f"<{len(ints)}h", *ints))
        elif bits_per_sample == 24:
            for s in samples:
                v = max(-8388608, min(8388607, int(round(s * 8388607.0))))
                if v < 0:
                    v += 1 << 24
                data_buf.append(v & 0xFF)
                data_buf.append((v >> 8) & 0xFF)
                data_buf.append((v >> 16) & 0xFF)
        else:
            raise ValueError(f"unsupported test bit depth {bits_per_sample}")

        if extensible:
            # WAVE_FORMAT_EXTENSIBLE (cbSize=22, SubFormat=KSDATAFORMAT_SUBTYPE_PCM)
            pcm_guid = b"\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"
            fmt_body = (
                struct.pack("<HHIIHHHHI", 0xFFFE, ch, sr, sr * block_align, block_align, bits_per_sample, 22, bits_per_sample, 3)
                + pcm_guid
            )
        else:
            fmt_body = struct.pack("<HHIIHH", 1, ch, sr, sr * block_align, block_align, bits_per_sample)

        fmt_chunk = b"fmt " + struct.pack("<I", len(fmt_body)) + fmt_body
        data_chunk = b"data" + struct.pack("<I", len(data_buf)) + bytes(data_buf)
        riff = b"RIFF" + struct.pack("<I", 4 + len(fmt_chunk) + len(data_chunk)) + b"WAVE"
        path.write_bytes(riff + fmt_chunk + data_chunk)

    def test_g10_skip_by_default_and_require_av_sync_fail_closed(self) -> None:
        self.assertEqual(cg.check_g10_av_dependency_and_sfx_sync()["status"], cg.SKIP)
        r_req = cg.check_g10_av_dependency_and_sfx_sync(require_av_sync=True)
        self.assertEqual(r_req["status"], cg.FAIL)
        joined = " ".join(r_req["gaps"])
        self.assertIn("missing --edl", joined)
        self.assertIn("missing both --sfx-audit and --mix-qa", joined)

    def test_g10_rejects_missing_or_mismatched_edl_sha256_and_sync_violations(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            edl = root / "edl.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "C01", "cat": "paper_n3off", "src_path": "card1.mov", "t0": 1.0, "t1": 3.0},
                            {"shot_id": "C02", "cat": "paper_n3off", "src_path": "card2.mov", "t0": 3.0, "t1": 5.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            edl_sha = hashlib.sha256(edl.read_bytes()).hexdigest()

            # 1) Missing edl_sha256 -> FAIL
            aud_no_sha = root / "aud_no_sha.json"
            aud_no_sha.write_text(
                json.dumps(
                    {
                        "detailed_points": [
                            {"id": "P1", "shot_id": "C01", "target_sec": 1.0, "present": True, "dt_sec": 0.004, "sfx_peak_dbfs": -10.0, "sfx_rms20_over_bgm_rms_db": 8.5},
                            {"id": "P2", "shot_id": "C02", "target_sec": 3.0, "present": True, "dt_sec": 0.004, "sfx_peak_dbfs": -10.0, "sfx_rms20_over_bgm_rms_db": 8.5},
                        ]
                    }
                ),
                encoding="utf-8",
            )
            r_no_sha = cg.check_g10_av_dependency_and_sfx_sync(edl_path=edl, sfx_audit_path=aud_no_sha)
            self.assertEqual(r_no_sha["status"], cg.FAIL)
            self.assertIn("missing edl_sha256", " ".join(r_no_sha["gaps"]))

            # 2) Stale/mismatched edl_sha256 -> FAIL
            aud_stale = root / "aud_stale.json"
            aud_stale.write_text(
                json.dumps(
                    {
                        "edl_sha256": "deadbeef0123",
                        "detailed_points": [
                            {"id": "P1", "shot_id": "C01", "target_sec": 1.0, "present": True, "dt_sec": 0.004, "sfx_peak_dbfs": -10.0, "sfx_rms20_over_bgm_rms_db": 8.5},
                            {"id": "P2", "shot_id": "C02", "target_sec": 3.0, "present": True, "dt_sec": 0.004, "sfx_peak_dbfs": -10.0, "sfx_rms20_over_bgm_rms_db": 8.5},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_stale = cg.check_g10_av_dependency_and_sfx_sync(edl_path=edl, sfx_audit_path=aud_stale)
            self.assertEqual(r_stale["status"], cg.FAIL)
            self.assertIn("edl_sha256 mismatch", " ".join(r_stale["gaps"]))

            # 3) Silent point, dt drift > 0.05s, low SNR < 4.0 dB, and missing EDL card -> FAIL
            aud_bad_pts = root / "aud_bad_pts.json"
            aud_bad_pts.write_text(
                json.dumps(
                    {
                        "edl_sha256": edl_sha[:12],
                        "detailed_points": [
                            {"id": "P_SILENT", "shot_id": "C01", "target_sec": 1.0, "present": False, "dt_sec": None, "sfx_peak_dbfs": -240.0, "sfx_rms20_over_bgm_rms_db": -200.0},
                            {"id": "P_DRIFT", "shot_id": "C01", "target_sec": 1.5, "present": True, "dt_sec": 0.072, "sfx_peak_dbfs": -12.0, "sfx_rms20_over_bgm_rms_db": 6.0},
                            {"id": "P_LOWSNR", "shot_id": "C01", "target_sec": 2.0, "present": True, "dt_sec": 0.010, "sfx_peak_dbfs": -20.0, "sfx_rms20_over_bgm_rms_db": 2.3},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_bad = cg.check_g10_av_dependency_and_sfx_sync(edl_path=edl, sfx_audit_path=aud_bad_pts)
            self.assertEqual(r_bad["status"], cg.FAIL)
            joined = " ".join(r_bad["gaps"])
            self.assertIn("silent", joined)
            self.assertIn("exceed max_dt_sec=0.05s", joined)
            self.assertIn("below min_sfx_over_bgm_db=4.0dB", joined)
            self.assertIn("C02", joined)

    def test_g10_pcm_waveform_verification_passes_real_wavs_and_catches_spoofed_json(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            edl = root / "edl.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "C01", "cat": "paper_n3off", "src_path": "card1.mov", "t0": 1.0, "t1": 2.5},
                            {"shot_id": "C02", "cat": "paper_n3off", "src_path": "card2.mov", "t0": 2.5, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            edl_sha = hashlib.sha256(edl.read_bytes()).hexdigest()

            # Build real stems (mix of WAVE_FORMAT_EXTENSIBLE 24-bit, PCM 24-bit, PCM 16-bit)
            good_stems = root / "stems_good"
            good_stems.mkdir()
            # BGM ~ -26 dBFS steady sine
            self._write_test_wav(good_stems / "stem2_music.wav", bits_per_sample=24, extensible=True, base_amp=0.07)
            # FX hits accurately at 1.000s (C01) and DES hits accurately at 2.500s (C02) at ~ -9 dBFS
            self._write_test_wav(good_stems / "stem3_fx.wav", bits_per_sample=24, extensible=False, pulses=[(1.000, 0.08, 0.45)])
            self._write_test_wav(good_stems / "stem5_des.wav", bits_per_sample=16, extensible=False, pulses=[(2.500, 0.08, 0.45)])

            aud_green = root / "sfx_sync_audit.json"
            aud_green.write_text(
                json.dumps(
                    {
                        "edl_sha256": edl_sha,
                        "detailed_points": [
                            {"id": "C01_enter", "shot_id": "C01", "target_sec": 1.0, "present": True, "dt_sec": 0.002, "sfx_peak_dbfs": -7.0, "sfx_rms20_over_bgm_rms_db": 15.0},
                            {"id": "C02_enter", "shot_id": "C02", "target_sec": 2.5, "present": True, "dt_sec": 0.002, "sfx_peak_dbfs": -7.0, "sfx_rms20_over_bgm_rms_db": 15.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            mix_qa = root / "mix_qa.json"
            mix_qa.write_text(json.dumps({"edl_sha256": edl_sha[:12]}), encoding="utf-8")

            # 1) Real aligned WAVs + matching edl_sha256 -> PASS
            r_ok = cg.check_g10_av_dependency_and_sfx_sync(
                edl_path=edl,
                sfx_audit_path=aud_green,
                mix_qa_path=mix_qa,
                stems_dir=good_stems,
                require_av_sync=True,
            )
            self.assertEqual(r_ok["status"], cg.PASS, r_ok)
            self.assertTrue(r_ok["metrics"]["pcm_verified"])
            self.assertEqual(r_ok["metrics"]["pcm_silent_count"], 0)
            self.assertLessEqual(r_ok["metrics"]["pcm_max_dt_sec"], 0.05)
            self.assertGreaterEqual(r_ok["metrics"]["pcm_min_sfx_over_bgm_db"], 4.0)

            # 2) Spoofed green JSON paired with silent/drifted WAVs -> FAIL with discrepancy caught!
            spoof_stems = root / "stems_spoof"
            spoof_stems.mkdir()
            self._write_test_wav(spoof_stems / "stem2_music.wav", bits_per_sample=24, extensible=True, base_amp=0.07)
            self._write_test_wav(spoof_stems / "stem3_fx.wav", bits_per_sample=24, pulses=[])  # C01 silent!
            self._write_test_wav(spoof_stems / "stem5_des.wav", bits_per_sample=24, pulses=[(2.580, 0.08, 0.08)])  # C02 drifted + low SNR!

            r_spoof = cg.check_g10_av_dependency_and_sfx_sync(
                edl_path=edl,
                sfx_audit_path=aud_green,
                mix_qa_path=mix_qa,
                stems_dir=spoof_stems,
                require_av_sync=True,
            )
            self.assertEqual(r_spoof["status"], cg.FAIL)
            self.assertEqual(r_spoof["metrics"]["pcm_silent_count"], 1)
            self.assertGreaterEqual(r_spoof["metrics"]["pcm_spoof_discrepancy_count"], 2)
            self.assertIn("JSON/PCM discrepancy", " ".join(r_spoof["gaps"]))

    def test_cli_full_g1_to_g10_end_to_end_pass(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            fx = _make_valid_fixture(root)

            # G7 AE fixture
            master = root / "master_lib.jsx"
            master.write_text("function drawCard(){ return true; }\n", encoding="utf-8")
            ae_dir = root / "ae"
            ae_dir.mkdir()
            aep = ae_dir / "ep_cards.aep"
            self._write_valid_aep(aep)
            jsx = ae_dir / "build.jsx"
            jsx.write_text(f'#include "{master.as_posix()}"\ndrawCard();\n', encoding="utf-8")
            ae_mov = ae_dir / "card.mov"
            ae_mov.write_bytes(b"MOV_AE_RENDER_" + b"\x22" * 2048)
            manifest = ae_dir / "manifest.json"
            manifest.write_text(
                json.dumps(
                    {
                        "master_jsx": str(master),
                        "master_template_sha256": hashlib.sha256(master.read_bytes()).hexdigest(),
                        "aep_path": str(aep),
                        "jsx_path": str(jsx),
                        "renders": [{"path": str(ae_mov)}],
                    }
                ),
                encoding="utf-8",
            )

            # Real dynamic video for G8 & G9
            vid = root / "final_delivery.mp4"
            gen = subprocess.run(
                [
                    "ffmpeg", "-y", "-v", "error",
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=15:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    str(vid),
                ],
                capture_output=True, text=True, check=False, timeout=30,
            )
            self.assertEqual(gen.returncode, 0, gen.stderr)

            edl = root / "edl_v1.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "clip_fresh_1.mp4", "t0": 0.2, "t1": 2.0},
                            {"shot_id": "S02", "cat": "paper_n3off", "src_path": "card_1.mov", "t0": 2.0, "t1": 3.8},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            edl_sha = hashlib.sha256(edl.read_bytes()).hexdigest()

            stems = root / "stems"
            stems.mkdir()
            self._write_test_wav(stems / "stem2_music.wav", bits_per_sample=24, extensible=True, base_amp=0.06)
            self._write_test_wav(stems / "stem3_fx.wav", bits_per_sample=24, pulses=[(2.000, 0.08, 0.42)])
            self._write_test_wav(stems / "stem5_des.wav", bits_per_sample=24, pulses=[])

            sfx_audit = root / "sfx_sync_audit.json"
            sfx_audit.write_text(
                json.dumps(
                    {
                        "edl_sha256": edl_sha,
                        "detailed_points": [
                            {"id": "S02_enter", "shot_id": "S02", "target_sec": 2.0, "present": True, "dt_sec": 0.002, "sfx_peak_dbfs": -7.5, "sfx_rms20_over_bgm_rms_db": 15.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            mix_qa = root / "mix_qa.json"
            mix_qa.write_text(json.dumps({"edl_sha256": edl_sha[:12]}), encoding="utf-8")

            out_json = root / "gate_g10.json"
            rc = cg.main(
                [
                    "--resolve-log", str(fx["log"]),
                    "--compare-grid", str(fx["grid"]),
                    "--focus-report", str(fx["focus"]),
                    "--bridges", str(fx["bridges"]),
                    "--ae-dir", str(ae_dir),
                    "--stitch-manifest", str(manifest),
                    "--require-ae",
                    "--timeline", str(edl),
                    "--video", str(vid),
                    "--contact-sheet-out", str(root / "sheets"),
                    "--edl", str(edl),
                    "--sfx-audit", str(sfx_audit),
                    "--mix-qa", str(mix_qa),
                    "--stems-dir", str(stems),
                    "--require-av-sync",
                    "--out", str(out_json),
                ]
            )
            rep = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(rc, 0, rep)
            self.assertEqual(rep["verdict"], cg.PASS)
            self.assertEqual(rep["schema_version"], "1.5.0")
            for gk in (
                "G7_ae_project_master",
                "G8_live_motion_and_dedup",
                "G9_review_contact_sheets",
                "G10_av_dependency_and_sfx_sync",
            ):
                self.assertEqual(rep["gates"][gk]["status"], cg.PASS, rep["gates"][gk])
            self.assertEqual(rep["gates"]["G11_playback_smoothness"]["status"], cg.SKIP)

    # ---------- G11: Playback smoothness & G9 1:1 corner-zoom tests ----------

    @staticmethod
    def _run_ffmpeg(args: list, timeout: int = 30) -> None:
        r = subprocess.run(
            ["ffmpeg", "-y", "-v", "error"] + args,
            capture_output=True, text=True, check=False, timeout=timeout,
        )
        if r.returncode != 0:
            raise AssertionError(f"ffmpeg failed (rc={r.returncode}): {r.stderr}")

    def test_g11_skip_by_default_fail_closed_and_64bit_mp4_boxes(self) -> None:
        self.assertEqual(cg.check_g11_playback_smoothness()["status"], cg.SKIP)
        r_novid = cg.check_g11_playback_smoothness(require_smooth=True)
        self.assertEqual(r_novid["status"], cg.FAIL)
        self.assertIn("missing --video", r_novid["summary"])

        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # Build synthetic 64-bit largesize box MP4 layout: ftyp -> moov -> mdat(64-bit)
            ftyp = struct.pack(">I4s", 16, b"ftyp") + b"isom\x00\x00\x02\x00"
            moov = struct.pack(">I4s", 16, b"moov") + b"\x00" * 8
            mdat_payload = b"\xaa" * 32
            mdat64 = struct.pack(">I4sQ", 1, b"mdat", 16 + len(mdat_payload)) + mdat_payload

            p_fast = root / "fast64.mp4"
            p_fast.write_bytes(ftyp + moov + mdat64)
            info_fast = cg.inspect_mp4_moov_before_mdat(p_fast)
            self.assertTrue(info_fast["moov_before_mdat"])
            self.assertEqual(info_fast["moov_offset"], 16)
            self.assertEqual(info_fast["mdat_offset"], 32)
            self.assertTrue(info_fast["top_boxes"][2]["is_64bit"])

            # Reverse order: ftyp -> mdat(64-bit) -> moov (not faststart)
            p_slow = root / "slow64.mp4"
            p_slow.write_bytes(ftyp + mdat64 + moov)
            info_slow = cg.inspect_mp4_moov_before_mdat(p_slow)
            self.assertFalse(info_slow["moov_before_mdat"])
            self.assertGreater(info_slow["moov_offset"], info_slow["mdat_offset"])

    def test_g11_pass_smooth_30fps_faststart_gop60(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            vid = Path(td) / "smooth_30fps_faststart.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=5",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(vid),
                ]
            )
            res = cg.check_g11_playback_smoothness(vid, require_smooth=True, max_gop_frames=60, max_dup_ratio=0.02)
            self.assertEqual(res["status"], cg.PASS, res)
            m = res["metrics"]
            self.assertTrue(m["moov_before_mdat"])
            self.assertLess(m["moov_offset"], m["mdat_offset"])
            self.assertLessEqual(m["max_gop_frames"], 60)
            self.assertLessEqual(m["max_gop_sec"], 2.05)
            self.assertIsNotNone(m["dup_ratio"])
            self.assertLess(m["dup_ratio"], 0.02)
            self.assertGreaterEqual(m["active_window_count"], 1)

    def test_g11_fail_moov_after_mdat_without_faststart(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            vid = Path(td) / "no_faststart.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    str(vid),
                ]
            )
            res = cg.check_g11_playback_smoothness(vid, require_smooth=True)
            self.assertEqual(res["status"], cg.FAIL, res)
            self.assertFalse(res["metrics"]["moov_before_mdat"])
            self.assertGreater(res["metrics"]["moov_offset"], res["metrics"]["mdat_offset"])
            self.assertIn("+faststart", " ".join(res["gaps"]))

    def test_g11_fail_gop_exceeds_limit(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            vid = Path(td) / "huge_gop_240.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=9",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "240", "-keyint_min", "240", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(vid),
                ]
            )
            res = cg.check_g11_playback_smoothness(vid, require_smooth=True, max_gop_frames=60)
            self.assertEqual(res["status"], cg.FAIL, res)
            self.assertTrue(res["metrics"]["moov_before_mdat"])
            self.assertGreater(res["metrics"]["max_gop_frames"], 60)
            self.assertGreaterEqual(res["metrics"]["max_gop_frames"], 200)
            self.assertIn("--max-gop-frames=60", " ".join(res["gaps"]))

    def test_g11_fail_24fps_to_30fps_mechanical_duplicate_frames(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src24 = root / "motion_24fps.mp4"
            dup30 = root / "pulldown_24to30.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=24:duration=5",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    str(src24),
                ]
            )
            self._run_ffmpeg(
                [
                    "-i", str(src24),
                    "-r", "30",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(dup30),
                ]
            )
            res = cg.check_g11_playback_smoothness(dup30, require_smooth=True, max_gop_frames=60, max_dup_ratio=0.02)
            self.assertEqual(res["status"], cg.FAIL, res)
            m = res["metrics"]
            self.assertTrue(m["moov_before_mdat"])
            self.assertLessEqual(m["max_gop_frames"], 60)
            self.assertIsNotNone(m["dup_ratio"])
            self.assertGreaterEqual(m["dup_ratio"], 0.15)
            self.assertIn("mechanical duplicate frame ratio", " ".join(res["gaps"]))

    def test_g11_excludes_pure_static_card_window_transparently(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            vid = Path(td) / "static_card_30fps.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "color=c=0x1e2a38:s=640x360:r=30:d=5",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(vid),
                ]
            )
            res = cg.check_g11_playback_smoothness(vid, require_smooth=True)
            self.assertEqual(res["status"], cg.PASS, res)
            m = res["metrics"]
            self.assertGreaterEqual(m["skipped_static_window_count"], 1)
            self.assertEqual(m["active_window_count"], 0)
            self.assertTrue(m["all_windows_static"])
            self.assertGreaterEqual(len(m["sampled_windows"]), 1)

    def test_g9_corner_zoom_1to1_mosaic_and_fail_closed(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vid = root / "corner_test.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-movflags", "+faststart",
                    str(vid),
                ]
            )

            # 1) Multi-timestamp JPEG (3 rows x 5 cols of 256x196 => 1280x588, strict 240x180 1:1 crops)
            out_jpg = root / "corners_3ts.jpg"
            res = cg.check_g9_contact_sheets(
                video_path=vid,
                corner_zoom_times="0.5,1.8,3.2",
                corner_zoom_out=out_jpg,
            )
            self.assertEqual(res["status"], cg.PASS, res)
            self.assertTrue(out_jpg.exists())
            cz = res["metrics"]["corner_zoom"]
            self.assertEqual(cz["format"], "JPEG")
            self.assertEqual(cz["width"], 1280)
            self.assertEqual(cz["height"], 588)
            self.assertEqual(cz["crop_size"], [240, 180])
            self.assertEqual(cz["timestamps"], [0.5, 1.8, 3.2])
            fmt, w, h = cg.read_image_dimensions(out_jpg)
            self.assertEqual((fmt, w, h), ("JPEG", 1280, 588))

            # 2) Single timestamp PNG (1 row => 1280x196)
            out_png = root / "corners_1ts.png"
            meta_1 = cg.generate_corner_zoom_sheet(vid, [1.2], out_png)
            self.assertEqual((meta_1["format"], meta_1["width"], meta_1["height"]), ("PNG", 1280, 196))

            # 3) Missing paired arg or out-of-range timestamp fails closed
            r_no_out = cg.check_g9_contact_sheets(video_path=vid, corner_zoom_times="0.5,1.5")
            self.assertEqual(r_no_out["status"], cg.FAIL)
            r_no_ts = cg.check_g9_contact_sheets(video_path=vid, corner_zoom_out=root / "x.jpg")
            self.assertEqual(r_no_ts["status"], cg.FAIL)
            r_oob = cg.check_g9_contact_sheets(
                video_path=vid, corner_zoom_times="99.0", corner_zoom_out=root / "oob.jpg"
            )
            self.assertEqual(r_oob["status"], cg.FAIL)
            self.assertIn("exceeds video duration", " ".join(r_oob["gaps"]))

    def test_cli_full_g1_to_g11_end_to_end_pass_with_corner_zoom(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            fx = _make_valid_fixture(root)

            # G7 AE fixture
            master = root / "master_lib.jsx"
            master.write_text("function drawCard(){ return true; }\n", encoding="utf-8")
            ae_dir = root / "ae"
            ae_dir.mkdir()
            aep = ae_dir / "ep_cards.aep"
            self._write_valid_aep(aep)
            jsx = ae_dir / "build.jsx"
            jsx.write_text(f'#include "{master.as_posix()}"\ndrawCard();\n', encoding="utf-8")
            ae_mov = ae_dir / "card.mov"
            ae_mov.write_bytes(b"MOV_AE_RENDER_" + b"\x22" * 2048)
            manifest = ae_dir / "manifest.json"
            manifest.write_text(
                json.dumps(
                    {
                        "master_jsx": str(master),
                        "master_template_sha256": hashlib.sha256(master.read_bytes()).hexdigest(),
                        "aep_path": str(aep),
                        "jsx_path": str(jsx),
                        "renders": [{"path": str(ae_mov)}],
                    }
                ),
                encoding="utf-8",
            )

            # Smooth 30fps faststart GOP<=60 video for G8, G9 (sheets + corner-zoom) & G11
            vid = root / "final_delivery_smooth.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(vid),
                ]
            )

            edl = root / "edl_v1.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "clip_fresh_1.mp4", "t0": 0.2, "t1": 2.0},
                            {"shot_id": "S02", "cat": "paper_n3off", "src_path": "card_1.mov", "t0": 2.0, "t1": 3.8},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            edl_sha = hashlib.sha256(edl.read_bytes()).hexdigest()

            stems = root / "stems"
            stems.mkdir()
            self._write_test_wav(stems / "stem2_music.wav", bits_per_sample=24, extensible=True, base_amp=0.06)
            self._write_test_wav(stems / "stem3_fx.wav", bits_per_sample=24, pulses=[(2.000, 0.08, 0.42)])
            self._write_test_wav(stems / "stem5_des.wav", bits_per_sample=24, pulses=[])

            sfx_audit = root / "sfx_sync_audit.json"
            sfx_audit.write_text(
                json.dumps(
                    {
                        "edl_sha256": edl_sha,
                        "detailed_points": [
                            {"id": "S02_enter", "shot_id": "S02", "target_sec": 2.0, "present": True, "dt_sec": 0.002, "sfx_peak_dbfs": -7.5, "sfx_rms20_over_bgm_rms_db": 15.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            mix_qa = root / "mix_qa.json"
            mix_qa.write_text(json.dumps({"edl_sha256": edl_sha[:12]}), encoding="utf-8")

            corner_jpg = root / "corner_zoom.jpg"
            out_json = root / "gate_g11.json"
            rc = cg.main(
                [
                    "--resolve-log", str(fx["log"]),
                    "--compare-grid", str(fx["grid"]),
                    "--focus-report", str(fx["focus"]),
                    "--bridges", str(fx["bridges"]),
                    "--ae-dir", str(ae_dir),
                    "--stitch-manifest", str(manifest),
                    "--require-ae",
                    "--timeline", str(edl),
                    "--video", str(vid),
                    "--contact-sheet-out", str(root / "sheets"),
                    "--corner-zoom-times", "0.5,2.0,3.5",
                    "--corner-zoom-out", str(corner_jpg),
                    "--edl", str(edl),
                    "--sfx-audit", str(sfx_audit),
                    "--mix-qa", str(mix_qa),
                    "--stems-dir", str(stems),
                    "--require-av-sync",
                    "--require-smooth",
                    "--max-gop-frames", "60",
                    "--max-dup-ratio", "0.02",
                    "--out", str(out_json),
                ]
            )
            rep = json.loads(out_json.read_text(encoding="utf-8"))
            self.assertEqual(rc, 0, rep)
            self.assertEqual(rep["verdict"], cg.PASS)
            self.assertEqual(rep["schema_version"], "1.5.0")
            self.assertTrue(corner_jpg.exists())
            for gk in (
                "G7_ae_project_master",
                "G8_live_motion_and_dedup",
                "G9_review_contact_sheets",
                "G10_av_dependency_and_sfx_sync",
                "G11_playback_smoothness",
            ):
                self.assertEqual(rep["gates"][gk]["status"], cg.PASS, rep["gates"][gk])
            self.assertEqual(rep["gates"]["G9_review_contact_sheets"]["metrics"]["corner_zoom"]["width"], 1280)
            self.assertEqual(rep["gates"]["G9_review_contact_sheets"]["metrics"]["corner_zoom"]["height"], 588)

    # ---------- G4 (v1.5.0): Cross-source cut color jump tests (G4-1 .. G4-4) ----------

    @staticmethod
    def _make_solid_rgb_frame(r: int, g: int, b: int, w: int = cg._FRAME_SAMPLE_W, h: int = cg._FRAME_SAMPLE_H) -> bytes:
        return bytes((r, g, b)) * (w * h)

    def _build_concat_color_video(self, path: Path, segments: list, fps: int = 30) -> None:
        """Synthesize an H.264 MP4 concatenating solid-color RGB segments [(r,g,b,dur_sec), ...]."""
        cmd: list = []
        fc_parts: list = []
        for idx, (r, g, b, dur) in enumerate(segments):
            hex_c = f"0x{r:02x}{g:02x}{b:02x}"
            cmd.extend(["-f", "lavfi", "-i", f"color=c={hex_c}:s=320x180:r={fps}:d={dur}"])
            fc_parts.append(f"[{idx}:v]")
        fc = "".join(fc_parts) + f"concat=n={len(segments)}:v=1:a=0[v]"
        cmd.extend(
            [
                "-filter_complex", fc,
                "-map", "[v]",
                "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast", "-crf", "16",
                "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                "-movflags", "+faststart",
                str(path),
            ]
        )
        self._run_ffmpeg(cmd)

    def test_g4_1_same_luma_warm_to_cool_wb_jump_fails(self) -> None:
        """G4-1: Same-luminance warm orange -> cool cyan live cut must FAIL on dWB > 22.0."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vid = root / "warm_to_cool.mp4"
            self._build_concat_color_video(vid, [(175, 120, 75, 2.0), (80, 125, 175, 2.0)])
            edl = root / "edl.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "a.mp4", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "S02", "cat": "modern", "src_path": "b.mp4", "t0": 2.0, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            res = cg.check_g4_luma_jump_ratio(None, None, video_path=vid, timeline_path=edl)
            self.assertEqual(res["status"], cg.FAIL, res)
            m = res["metrics"]
            self.assertTrue(m["cut_color_checked"])
            self.assertEqual(m["gt25_count"], 0)
            self.assertGreater(m["observed_max_dwb"], 150.0)
            self.assertEqual(len(m["dwb_violations"]), 1)
            self.assertIn("max_cut_dwb=22.0", " ".join(res["gaps"]))

    def test_g4_2_tint_and_saturation_jumps_fail(self) -> None:
        """G4-2: Green tint shift (dTint > 10) and saturation jump (dSat > 30%) must FAIL."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            # 1) Real ffmpeg video with green tint shift (dTint ~ 36 > 10)
            vid_tint = root / "tint_jump.mp4"
            self._build_concat_color_video(vid_tint, [(128, 128, 128, 2.0), (112, 148, 112, 2.0)])
            edl = root / "edl.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "a.mp4", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "S02", "cat": "modern", "src_path": "b.mp4", "t0": 2.0, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_tint = cg.check_g4_luma_jump_ratio(None, None, video_path=vid_tint, timeline_path=edl)
            self.assertEqual(r_tint["status"], cg.FAIL, r_tint)
            self.assertGreater(r_tint["metrics"]["observed_max_dtint"], 10.0)
            self.assertIn("max_cut_dtint=10.0", " ".join(r_tint["gaps"]))

            # 2) Real ffmpeg video with saturation jump (dSat > 30%) while WB stays close
            vid_sat = root / "sat_jump.mp4"
            # Gray (128,128,128): Sat=0%, WB=0 -> Purple-magenta (150,70,150): Sat=53.3%, WB=0
            self._build_concat_color_video(vid_sat, [(128, 128, 128, 2.0), (150, 70, 150, 2.0)])
            r_sat = cg.check_g4_luma_jump_ratio(None, None, video_path=vid_sat, timeline_path=edl)
            self.assertEqual(r_sat["status"], cg.FAIL, r_sat)
            self.assertGreater(r_sat["metrics"]["observed_max_dsat"], 30.0)
            self.assertIn("max_cut_dsat=30.0%", " ".join(r_sat["gaps"]))

            # 3) Precomputed JSON channel compatibility
            cont = root / "cont_pre.json"
            cont.write_text(
                json.dumps(
                    {
                        "cuts": [
                            {"pair": "S01->S02", "dL_100": 4.0, "dWB": 8.0, "dTint": 12.5, "dSat": 35.2},
                        ]
                    }
                ),
                encoding="utf-8",
            )
            r_pre = cg.check_g4_luma_jump_ratio(cont, None)
            self.assertEqual(r_pre["status"], cg.FAIL)
            joined = " ".join(r_pre["gaps"])
            self.assertIn("max_cut_dtint=10.0", joined)
            self.assertIn("max_cut_dsat=30.0%", joined)

    def test_g4_3_smooth_cut_passes_with_dsat_22_to_30_advisory_warning(self) -> None:
        """G4-3: dWB=12, dTint=3, dSat=25% must PASS with non-blocking advisory warning for dSat > 22%."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            dummy_vid = root / "smooth.mp4"
            dummy_vid.write_bytes(b"MP4_PLACEHOLDER" * 16)
            edl = root / "edl.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "src_path": "a.mp4", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "S02", "cat": "modern", "src_path": "b.mp4", "t0": 2.0, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            # Frame A: RGB(120, 120, 120) -> WB=0, Tint=0, Sat=0%
            # Frame B: RGB(120, 117, 108) -> WB=12, Tint=3, Sat=10%
            # To hit dWB=12, dTint=3, dSat=25%:
            # Frame A: RGB(160, 160, 160) -> WB=0, Tint=0, Sat=0%
            # Frame B: RGB(126, 123, 114) has Sat=9.5%; use Frame A = RGB(120, 120, 120) (Sat=0),
            # Frame B = RGB(140, 105, 128)? Check: WB=12, Tint=105-134=-29 (too big).
            # Exact solve for WB_B=12, Tint_B=3, Sat_B=25% (with G max or R max):
            # If R=120, B=108 => WB=12, (R+B)/2=114, G=117 => Tint=3, Sat=(120-108)/120=10%.
            # Make A have Sat=35% and B have Sat=10%:
            # A: R=160, B=160, G=160? No, A with R=160, G=130, B=160 => WB=0, Tint=-30.
            # Simpler: B has R=48, B=36 (WB=12), G=45 (Tint=3), Sat=(48-36)/48 = 25.0%!
            # A has R=44, G=44, B=44 (WB=0, Tint=0, Sat=0.0%) -> dWB=12.0, dTint=3.0, dSat=25.0%!
            frame_a = self._make_solid_rgb_frame(44, 44, 44)
            frame_b = self._make_solid_rgb_frame(48, 45, 36)

            def sampler(_vp: Path, ts: float) -> bytes:
                return frame_a if ts < 2.0 else frame_b

            res = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl, rgb_frame_sampler=sampler
            )
            self.assertEqual(res["status"], cg.PASS, res)
            m = res["metrics"]
            self.assertAlmostEqual(m["observed_max_dwb"], 12.0, places=2)
            self.assertAlmostEqual(m["observed_max_dtint"], 3.0, places=2)
            self.assertAlmostEqual(m["observed_max_dsat"], 25.0, places=2)
            self.assertEqual(len(res["warnings"]), 1)
            self.assertIn("22.0%", res["warnings"][0])
            self.assertIn("dSat=25.0%", res["warnings"][0])

    def test_g4_4_exclusions_anti_cross_card_pairing_and_edl_exemption(self) -> None:
        """G4-4: Full-sequence adjacency (no live->card->live false pair), aroll, flash, valid/empty EDL note."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            dummy_vid = root / "cuts.mp4"
            dummy_vid.write_bytes(b"MP4_PLACEHOLDER" * 16)
            warm = self._make_solid_rgb_frame(175, 120, 75)
            cool = self._make_solid_rgb_frame(80, 125, 175)

            def sampler(_vp: Path, ts: float) -> bytes:
                return warm if (int(ts // 2.0) % 2 == 0) else cool

            # 1) live(0-2 warm) -> card(2-4) -> live(4-6 cool): must NOT cross-pair live1->live2
            edl_card = root / "edl_card.json"
            edl_card.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "L1", "cat": "modern", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "C1", "cat": "paper_card", "t0": 2.0, "t1": 4.0},
                            {"shot_id": "L2", "cat": "modern", "t0": 4.0, "t1": 6.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_card = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl_card, rgb_frame_sampler=sampler
            )
            self.assertEqual(r_card["status"], cg.PASS, r_card)
            self.assertEqual(r_card["metrics"]["color_cuts_measured"], 0)
            self.assertEqual(len(r_card["metrics"]["skipped_non_live_cuts"]), 2)

            # 2) live -> aroll excluded by default; included when --include-aroll-color or is_live_aroll=True
            edl_aroll = root / "edl_aroll.json"
            edl_aroll.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "L1", "cat": "modern", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "H1", "cat": "aroll", "t0": 2.0, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_aroll_skip = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl_aroll, rgb_frame_sampler=sampler
            )
            self.assertEqual(r_aroll_skip["status"], cg.PASS, r_aroll_skip)
            self.assertEqual(len(r_aroll_skip["metrics"]["skipped_non_live_cuts"]), 1)

            r_aroll_inc = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl_aroll,
                include_aroll_color=True, rgb_frame_sampler=sampler,
            )
            self.assertEqual(r_aroll_inc["status"], cg.FAIL)

            # 3) trans_in="warm_flash" skipped cleanly
            edl_flash = root / "edl_flash.json"
            edl_flash.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "L1", "cat": "modern", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "L2", "cat": "modern", "trans_in": "warm_flash", "t0": 2.0, "t1": 4.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_flash = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl_flash, rgb_frame_sampler=sampler
            )
            self.assertEqual(r_flash["status"], cg.PASS, r_flash)
            self.assertEqual(len(r_flash["metrics"]["skipped_flash_cuts"]), 1)

            # 4) Valid EDL color_bridge_note (>=4 chars) -> PASS & recorded in exempted_color_cuts
            edl_ex = root / "edl_exempt.json"
            edl_ex.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "L1", "cat": "modern", "t0": 0.0, "t1": 2.0},
                            {
                                "shot_id": "L2", "cat": "modern", "t0": 2.0, "t1": 4.0,
                                "color_bridge_note": "古今时空有意冷暖对比",
                            },
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_ex = cg.check_g4_luma_jump_ratio(
                None, None, video_path=dummy_vid, timeline_path=edl_ex, rgb_frame_sampler=sampler
            )
            self.assertEqual(r_ex["status"], cg.PASS, r_ex)
            self.assertEqual(len(r_ex["metrics"]["exempted_color_cuts"]), 1)
            self.assertEqual(r_ex["metrics"]["exempted_color_cuts"][0]["pair"], "L1->L2")

            # 5) Empty or boolean color_bridge_note must NOT bypass gate -> FAIL
            for bad_note in ("", "   ", "ok", True):
                edl_bad_note = root / "edl_bad_note.json"
                edl_bad_note.write_text(
                    json.dumps(
                        {
                            "fps": 30,
                            "shots": [
                                {"shot_id": "L1", "cat": "modern", "t0": 0.0, "t1": 2.0},
                                {"shot_id": "L2", "cat": "modern", "t0": 2.0, "t1": 4.0, "color_bridge_note": bad_note},
                            ],
                        }
                    ),
                    encoding="utf-8",
                )
                r_bad = cg.check_g4_luma_jump_ratio(
                    None, None, video_path=dummy_vid, timeline_path=edl_bad_note, rgb_frame_sampler=sampler
                )
                self.assertEqual(r_bad["status"], cg.FAIL, f"Should fail for color_bridge_note={bad_note!r}")

            # 6) --require-cut-color without video/edl or precomputed color fails closed
            r_req = cg.check_g4_luma_jump_ratio(
                None, {"cuts": [{"pair": "A->B", "dL_100": 5.0}]}, require_cut_color=True
            )
            self.assertEqual(r_req["status"], cg.FAIL)
            self.assertIn("--require-cut-color", " ".join(r_req["gaps"]))

    # ---------- G11 (v1.5.0): Full-video streaming fluency tests (G11-1 .. G11-3) ----------

    def _encode_gray_frames_to_mp4(self, path: Path, frames_gray: list, w: int = 128, h: int = 96, fps: int = 30) -> None:
        """Encode synthetic raw grayscale frames into a real H.264 +faststart GOP<=60 MP4."""
        raw_bytes = b"".join(frames_gray)
        cmd = [
            "ffmpeg", "-y", "-v", "error",
            "-f", "rawvideo", "-pix_fmt", "gray", "-s", f"{w}x{h}", "-r", str(fps),
            "-i", "pipe:0",
            "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast", "-crf", "16",
            "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
            "-movflags", "+faststart",
            str(path),
        ]
        r = subprocess.run(cmd, input=raw_bytes, capture_output=True, check=False, timeout=30)
        if r.returncode != 0:
            raise AssertionError(f"ffmpeg rawvideo encode failed: {r.stderr.decode('utf-8', errors='replace')}")

    @staticmethod
    def _make_stripe_frame(phase_px: float, w: int = 128, h: int = 96) -> bytes:
        row = bytearray(w)
        for x in range(w):
            v = 128.0 + 95.0 * math.sin(2.0 * math.pi * (x - phase_px) / 32.0)
            row[x] = max(0, min(255, int(round(v))))
        return bytes(row) * h

    def test_g11_1_mid_video_step_judder_zero_dup_caught_by_rough_and_zig(self) -> None:
        """G11-1: Mid-video 6-frame periodic step judder (dup=0.0%) caught by rough > 0.65 & zig > 3.0%."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vid = root / "mid_judder.mp4"
            # 7s @ 30fps = 210 frames:
            # 0-2s (60f): smooth linear motion (phase +2.0 px/frame)
            # 2-5s (90f): 6-frame periodic step-judder pattern [4.5, 0.15, 4.5, 2.0, 2.0, 2.0]
            #   -> dup=0.0% (all frame diffs > 0.15) yet rough > 0.65 and zig_pct ~ 16% > 3.0%
            # 5-7s (60f): smooth linear motion (phase +2.0 px/frame)
            phase = 0.0
            frames = [self._make_stripe_frame(phase)]
            step_cycle = [4.5, 0.15, 4.5, 2.0, 2.0, 2.0]
            for i in range(1, 210):
                if 60 <= i < 150:
                    phase += step_cycle[(i - 60) % 6]
                else:
                    phase += 2.0
                frames.append(self._make_stripe_frame(phase))
            self._encode_gray_frames_to_mp4(vid, frames)

            edl = root / "edl_judder.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "S01", "cat": "modern", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "S02_JUDDER", "cat": "modern", "t0": 2.0, "t1": 5.0},
                            {"shot_id": "S03", "cat": "modern", "t0": 5.0, "t1": 7.0},
                        ],
                    }
                ),
                encoding="utf-8",
            )

            # 1) EDL per-shot mode catches S02_JUDDER on both rough & zig even with dup_ratio == 0.0
            r_edl = cg.check_g11_playback_smoothness(vid, require_smooth=True, timeline_path=edl)
            self.assertEqual(r_edl["status"], cg.FAIL, r_edl)
            m = r_edl["metrics"]
            self.assertEqual(m["scan_mode"], "edl_per_shot")
            self.assertLess(m["dup_ratio"], 0.02)
            self.assertGreater(m["observed_max_rough"], 0.65)
            self.assertGreater(m["observed_max_zig_pct"], 3.0)
            self.assertEqual(m["rough_violations"][0]["label"], "S02_JUDDER")
            self.assertEqual(m["zig_violations"][0]["label"], "S02_JUDDER")

            # 2) EDL-free full-video sliding-window mode also catches mid-video judder (no sampling blindspot)
            r_win = cg.check_g11_playback_smoothness(vid, require_smooth=True)
            self.assertEqual(r_win["status"], cg.FAIL, r_win)
            self.assertEqual(r_win["metrics"]["scan_mode"], "sliding_window")
            self.assertGreater(r_win["metrics"]["observed_max_rough"], 0.65)
            self.assertGreater(r_win["metrics"]["observed_max_zig_pct"], 3.0)

    def test_g11_2_in_shot_hard_cut_and_aroll_freeze_fail(self) -> None:
        """G11-2: Unintended in-shot hard cut and A-roll >12% local freeze both FAIL G11."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)

            # 1) In-shot 1-frame black flash/cut inside a smooth 3s shot
            vid_cut = root / "in_shot_cut.mp4"
            frames_cut = []
            for i in range(90):
                if i == 45:
                    frames_cut.append(bytes([0]) * (128 * 96))
                else:
                    frames_cut.append(self._make_stripe_frame(i * 1.5))
            self._encode_gray_frames_to_mp4(vid_cut, frames_cut)
            edl_cut = root / "edl_cut.json"
            edl_cut.write_text(
                json.dumps({"fps": 30, "shots": [{"shot_id": "S_CUT", "cat": "modern", "t0": 0.0, "t1": 3.0}]}),
                encoding="utf-8",
            )
            r_cut = cg.check_g11_playback_smoothness(vid_cut, require_smooth=True, timeline_path=edl_cut)
            self.assertEqual(r_cut["status"], cg.FAIL, r_cut)
            self.assertGreater(r_cut["metrics"]["observed_max_int_cuts"], 0)
            self.assertIn("max_int_cuts=0", " ".join(r_cut["gaps"]))

            # 2) A-roll shot with ~25% frozen tail frames -> FAIL (> 12%); live shot with same freeze -> advisory WARN
            vid_frz = root / "aroll_freeze.mp4"
            frames_frz = []
            for i in range(90):
                # Freeze frames 60..84 (25 frames out of ~79 active after trim => >25% frozen)
                ph = min(i, 60) * 1.6
                frames_frz.append(self._make_stripe_frame(ph))
            self._encode_gray_frames_to_mp4(vid_frz, frames_frz)

            edl_aroll = root / "edl_aroll_frz.json"
            edl_aroll.write_text(
                json.dumps({"fps": 30, "shots": [{"shot_id": "H_FRZ", "cat": "aroll", "t0": 0.0, "t1": 3.0}]}),
                encoding="utf-8",
            )
            r_frz = cg.check_g11_playback_smoothness(vid_frz, require_smooth=True, timeline_path=edl_aroll)
            self.assertEqual(r_frz["status"], cg.FAIL, r_frz)
            self.assertGreater(r_frz["metrics"]["observed_max_aroll_freeze_pct"], 12.0)
            self.assertIn("max_aroll_freeze_pct=12.0%", " ".join(r_frz["gaps"]))

    def test_g11_3_static_card_edl_motion_exemption_and_popen_timeout_cleanup(self) -> None:
        """G11-3: Card exclusion, valid EDL motion_exempt_note, smooth testsrc2 --edl pass, and Popen timeout cleanup."""
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            vid = root / "card_and_exempt.mp4"
            # 0-2s: pure static card; 2-4s: frozen/judder shot with explicit motion_exempt_note
            frames = [bytes([90]) * (128 * 96)] * 60
            phase = 0.0
            step_cycle = [3.6, 0.12, 3.6, 1.8, 1.8, 1.8]
            for i in range(60):
                phase += step_cycle[i % 6]
                frames.append(self._make_stripe_frame(phase))
            self._encode_gray_frames_to_mp4(vid, frames)

            edl = root / "edl_exempt.json"
            edl.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "CARD_1", "cat": "paper_card", "t0": 0.0, "t1": 2.0},
                            {
                                "shot_id": "EX_1", "cat": "modern", "t0": 2.0, "t1": 4.0,
                                "motion_exempt_note": "刻意定格强调关键转折",
                            },
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_ok = cg.check_g11_playback_smoothness(vid, require_smooth=True, timeline_path=edl)
            self.assertEqual(r_ok["status"], cg.PASS, r_ok)
            self.assertEqual(len(r_ok["metrics"]["skipped_card_shots"]), 1)
            self.assertEqual(len(r_ok["metrics"]["exempted_motion_shots"]), 1)
            self.assertEqual(r_ok["metrics"]["exempted_motion_shots"][0]["shot_id"], "EX_1")

            # Empty motion_exempt_note must NOT bypass gate -> FAIL
            edl_empty = root / "edl_empty_note.json"
            edl_empty.write_text(
                json.dumps(
                    {
                        "fps": 30,
                        "shots": [
                            {"shot_id": "CARD_1", "cat": "paper_card", "t0": 0.0, "t1": 2.0},
                            {"shot_id": "EX_1", "cat": "modern", "t0": 2.0, "t1": 4.0, "motion_exempt_note": ""},
                        ],
                    }
                ),
                encoding="utf-8",
            )
            r_fail = cg.check_g11_playback_smoothness(vid, require_smooth=True, timeline_path=edl_empty)
            self.assertEqual(r_fail["status"], cg.FAIL)

            # Verify --edl passthrough to G11 via evaluate_gates (when timeline_path is None)
            smooth_vid = root / "smooth_edl.mp4"
            self._run_ffmpeg(
                [
                    "-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30:duration=4",
                    "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "ultrafast",
                    "-g", "60", "-keyint_min", "60", "-sc_threshold", "0",
                    "-movflags", "+faststart",
                    str(smooth_vid),
                ]
            )
            edl_smooth = root / "edl_smooth.json"
            edl_smooth.write_text(
                json.dumps({"fps": 30, "shots": [{"shot_id": "S1", "cat": "modern", "t0": 0.0, "t1": 4.0}]}),
                encoding="utf-8",
            )
            fx = _make_valid_fixture(root)
            rep = cg.evaluate_gates(
                resolve_log=fx["log"],
                compare_grids=[fx["grid"]],
                focus_report=fx["focus"],
                bridges_path=fx["bridges"],
                video_path=smooth_vid,
                edl_path=edl_smooth,
                require_smooth=True,
            )
            self.assertEqual(rep["verdict"], cg.PASS, rep)
            g11m = rep["gates"]["G11_playback_smoothness"]["metrics"]
            self.assertEqual(g11m["scan_mode"], "edl_per_shot")
            self.assertEqual(g11m["timeline"], str(edl_smooth))

            # Verify Popen monotonic timeout kills and waits lingering child process
            fake_proc = mock.MagicMock()
            fake_proc.stdout = mock.MagicMock()
            fake_proc.stdout.fileno.return_value = 999
            fake_proc.poll.return_value = None
            fake_sel = mock.MagicMock()
            fake_sel.select.return_value = []
            mono_seq = iter([100.0, 100.5, 102.0, 102.0])
            with (
                mock.patch.object(cg.subprocess, "Popen", return_value=fake_proc),
                mock.patch.object(cg.selectors, "DefaultSelector", return_value=fake_sel),
                mock.patch.object(cg.time, "monotonic", side_effect=lambda: next(mono_seq, 105.0)),
            ):
                with self.assertRaises(TimeoutError):
                    cg.stream_video_frame_mads(smooth_vid, timeout_sec=1)
            fake_proc.kill.assert_called_once()
            fake_proc.wait.assert_called()


if __name__ == "__main__":
    unittest.main()
