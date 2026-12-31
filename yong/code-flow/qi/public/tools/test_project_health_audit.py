#!/usr/bin/env python3
"""Zero-dependency stdlib unittest suite for DAO-192 project_health_audit."""

from __future__ import annotations

import ast
import datetime
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS_DIR)
import project_health_audit as pha
import project_health_checks as phc


def _write(root: str, rel: str, content: str) -> str:
    fp = os.path.join(root, rel)
    os.makedirs(os.path.dirname(fp), exist_ok=True)
    with open(fp, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(content)
    return fp


def _init_git(root: str) -> None:
    subprocess.run(["git", "-C", root, "init", "-q"], check=True)
    subprocess.run(["git", "-C", root, "config", "user.email", "t@example.com"], check=True)
    subprocess.run(["git", "-C", root, "config", "user.name", "Tester"], check=True)
    subprocess.run(["git", "-C", root, "add", "."], check=True)
    subprocess.run(["git", "-C", root, "commit", "-q", "-m", "init"], check=True)


def _run_cli(argv: list[str]) -> tuple[int, str, str]:
    out, err = io.StringIO(), io.StringIO()
    with redirect_stdout(out), redirect_stderr(err):
        rc = pha.main(argv)
    return rc, out.getvalue(), err.getvalue()


class TestProjectHealthAudit(unittest.TestCase):
    def test_ast_zero_write_apis_in_checks(self) -> None:
        src = phc.read_text_safe(os.path.join(TOOLS_DIR, "project_health_checks.py"))
        self.assertIsNotNone(src)
        tree = ast.parse(src or "")
        forbidden_imports = {"shutil", "tempfile"}
        forbidden_always = {"write_text", "write_bytes", "rmtree", "unlink", "rmdir"}
        forbidden_mod_ops = {"remove", "replace", "rename"}
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    self.assertNotIn(alias.name, forbidden_imports)
            elif isinstance(node, ast.ImportFrom):
                self.assertNotIn(node.module, forbidden_imports)
            elif isinstance(node, ast.Call):
                if isinstance(node.func, ast.Attribute):
                    self.assertNotIn(node.func.attr, forbidden_always)
                    if node.func.attr in forbidden_mod_ops and isinstance(node.func.value, ast.Name):
                        self.assertNotIn(node.func.value.id, {"os", "shutil", "pathlib"})
                elif isinstance(node.func, ast.Name) and node.func.id == "open":
                    for arg in node.args[1:2]:
                        if isinstance(arg, ast.Constant) and isinstance(arg.value, str):
                            self.assertFalse(any(c in arg.value for c in "wax+"))

    def test_dirty_wt_and_in_repo_output_guard(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "README.md", "# Demo\n")
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--json", "--json-out", os.path.join(td, "bad.json")])
            self.assertEqual(rc, 2)
            self.assertEqual(json.loads(out)["error_code"], "ERR_OUTPUT_INSIDE_TARGET_REPO")
            _write(td, "dirty.txt", "dirty\n")
            rc2, out2, _ = _run_cli(["--repo", td, "--json"])
            self.assertEqual(rc2, 2)
            self.assertEqual(json.loads(out2)["error_code"], "WT_DIRTY_BEFORE_AUDIT")
            rc3, out3, _ = _run_cli(["--repo", td, "--allow-dirty-baseline", "--modality", "docs_rules", "--json"])
            self.assertEqual(rc3, 0)
            rep = json.loads(out3)
            self.assertTrue(rep["readonly_verified"])
            self.assertTrue(rep["wt_dirty_before"])
            self.assertEqual(rep["exclusions_enforced"], pha.EXCLUSIONS_ENFORCED)

    def test_wt_dirty_after_audit_abort(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "README.md", "# Demo\n")
            _init_git(td)
            orig_fn = phc.CHECK_REGISTRY["docs_rules"][0]
            def _mutator(ctx: dict) -> list:
                _write(ctx["repo"], "sneaky.txt", "oops\n")
                return []
            phc.CHECK_REGISTRY["docs_rules"][0] = _mutator
            try:
                rc, out, _ = _run_cli(["--repo", td, "--modality", "docs_rules", "--json"])
                self.assertEqual(rc, 2)
                self.assertEqual(json.loads(out)["error_code"], "WT_DIRTY_AFTER_AUDIT")
            finally:
                phc.CHECK_REGISTRY["docs_rules"][0] = orig_fn

    def test_backend_rot_checks_and_zero_cross_noise(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "CMakeLists.txt", "project(demo)\n")
            _write(td, "src/core.c", (
                "// thread-safe helper\n"
                "int ingestMetrics(int x) { return x; }\n"
                "int handleBusy(int rc) { if (rc == ERR_BUSY) { return 0; } return rc; }\n"
                "void safeTime(void) { localtime_r(0, 0); }\n"
            ))
            _write(td, "tests/test_core.c", "void t(void) { ingestMetrics(1); }\n")
            _write(td, "libs/shared/time_util.c", "void bad(void) { localtime(0); }\n")
            _write(td, "src/sync/payload.py", 'def pack():\n    return {"local_id": 1}\n')
            _write(td, "scripts/pack_release.sh", "#!/bin/sh\ncp app out/ ||" + " true\n")
            _write(td, "ui/App.css", ".modal { z-index: 9999; animation: spin 1s infinite; }\n")
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--modality", "backend_cli", "--json"])
            self.assertEqual(rc, 1)
            rep = json.loads(out)
            self.assertEqual(rep["modalities_run"], ["backend_cli"])
            self.assertIn("ui_visible", rep["modalities_skipped"])
            rules = {f["rule_id"] for f in rep["findings"]}
            self.assertTrue({"PHA-BE-01", "PHA-BE-02", "PHA-BE-03", "PHA-BE-04", "PHA-BE-05"}.issubset(rules))
            self.assertTrue(all(f["modality_slot"] == "backend_cli" for f in rep["findings"]))
            be02 = [f for f in rep["findings"] if f["rule_id"] == "PHA-BE-02"]
            self.assertEqual(len(be02), 1)
            self.assertTrue(be02[0]["evidence_metric"]["vendored"])

    def test_comment_sicko_cs1_to_cs4_and_clean_zero_fp(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/bad.py", (
                "# thread-safe parser\n"
                "def f1(): return localtime(0)\n"
                "# paused worker\n"
                "def f2(): return setInterval(cb, 10)\n"
                "# fail-closed handler\n"
                "def f3():\n    try:\n        return 1\n    except Exception: pass\n"
                "# see src/nope.py:99\n"
            ))
            _write(td, "src/clean.py", "# clean helper\ndef ok(x):\n    return x + 1\n")
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--modality", "backend_cli", "--json"])
            self.assertEqual(rc, 1)
            rep = json.loads(out)
            cs_rules = {f["evidence_metric"]["rule"] for f in rep["findings"] if f["rule_id"] == "PHA-CORE-02"}
            self.assertEqual(cs_rules, {"CS-1", "CS-2", "CS-3", "CS-4"})
            self.assertFalse(any(f["file"] == "src/clean.py" for f in rep["findings"]))

    def test_ui_hw_doc_checks_and_aliases(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "ui/a.css", ".modal { z-index: 9500; animation: pulse 1s infinite; }\n")
            _write(td, "ui/b.css", ".modal { color: red; }\n")
            _write(td, "ui/bridge.ts", "webContents.send('orphan:evt');\nexport const userStore = writable(0);\nexport const deadStore = create(() => ({}));\n")
            _write(td, "ui/sessionPurge.ts", "export function purgeAll() { userStore.set(0); }\n")
            _write(td, "ui/pop.svelte", '<div class="popover" title="dup"></div>\n')
            _write(td, "locales/en.json", '{"ok":"OK","save":"Save"}\n')
            _write(td, "locales/zh.json", '{"ok":"好"}\n')
            _write(td, "android/src/debug/HotOverride.kt", "class HotOverride\n")
            _write(td, "ios/Cam.swift", "func f(){ AVCaptureDevice.default(); startRunning(); assert(x++ > 0) }\n")
            _write(td, "ios/Info.plist", "<plist></plist>\n")
            _write(td, "CONSTRAINTS.md", "See `ui/missing.ts:12` and `--ghost-flag`.\n")
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--modality", "ui,hw_device,docs_rules", "--json"])
            self.assertEqual(rc, 1)
            rep = json.loads(out)
            self.assertEqual(rep["modalities_run"], ["ui_visible", "device_hw", "docs_rules"])
            rules = {f["rule_id"] for f in rep["findings"]}
            for r in ("PHA-UI-01", "PHA-UI-02", "PHA-UI-03", "PHA-UI-04", "PHA-UI-05", "PHA-HW-01", "PHA-HW-02", "PHA-HW-03", "PHA-DOC-01", "PHA-DOC-02"):
                self.assertIn(r, rules)
            self.assertNotIn("PHA-UI-OPT-01", rules)

    def test_bombadil_opt_in_and_graceful_skip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "ui/app.css", ".ok { color: #000; }\n")
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--modality", "ui_visible", "--enable-bombadil", "--cdp-url", "http://127.0.0.1:9222", "--json"])
            self.assertEqual(rc, 0)
            rep = json.loads(out)
            opt = [f for f in rep["findings"] if f["rule_id"] == "PHA-UI-OPT-01"]
            self.assertEqual(len(opt), 1)
            self.assertIn(opt[0]["evidence_metric"]["status"], ("SKIPPED_TOOL_MISSING", "TIMEOUT"))

    def test_spot_check_plan_and_external_sandbox_fake_green_vs_killed(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/auth_guard.py", "def auth_guard(x):\n    return x > 0\n")
            _write(td, "src/sync_guard.py", "def sync_guard(x):\n    return x == 42\n")
            _write(td, "tests/test_guards.py", (
                "import unittest\nfrom src.auth_guard import auth_guard\n"
                "class T(unittest.TestCase):\n"
                "    def test_fake(self): self.assertTrue(True)\n"
                "    def test_real(self):\n"
                "        from src.sync_guard import sync_guard\n"
                "        self.assertTrue(sync_guard(42))\n"
            ))
            cfg = {
                "schema": "dao-project-audit-config-v1",
                "modalities": ["backend_cli"],
                "spot_check_seams": [
                    {"file": "src/auth_guard.py", "line": 1, "symbol": "auth_guard", "test_cmd": f'"{sys.executable}" -B -m unittest tests.test_guards.T.test_fake'},
                    {"file": "src/sync_guard.py", "line": 1, "symbol": "sync_guard", "test_cmd": f'"{sys.executable}" -B -m unittest tests.test_guards.T.test_real'},
                ],
            }
            _write(td, ".dao-project-audit.json", json.dumps(cfg))
            _init_git(td)
            rc1, out1, _ = _run_cli(["--repo", td, "--spot-check-mode", "plan-only", "--seams-budget", "99", "--json"])
            self.assertEqual(rc1, 0)
            rep1 = json.loads(out1)
            self.assertEqual(rep1["spot_check"]["budget"], 10)
            self.assertEqual(rep1["spot_check"]["tested"], 0)
            rc2, out2, _ = _run_cli(["--repo", td, "--spot-check-mode", "sandbox", "--seams-budget", "2", "--json"])
            self.assertEqual(rc2, 1)
            rep2 = json.loads(out2)
            self.assertTrue(rep2["readonly_verified"])
            self.assertEqual(rep2["spot_check"]["budget"], 5)
            self.assertEqual(rep2["spot_check"]["tested"], 2)
            statuses = {it["symbol"]: it["status"] for it in rep2["spot_check"]["plan"]}
            self.assertEqual(statuses["auth_guard"], "FAKE_GREEN_MOCK_MASKED")
            self.assertEqual(statuses["sync_guard"], "KILLED")
            self.assertEqual(rep2["summary"]["fake_green_seams"], 1)

    def test_dismissal_ttl_and_expiry_reopen_and_ratchet(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/big.py", "\n".join(f"x_{i} = {i}" for i in range(995)) + "\n")
            _write(td, "libs/v.c", "void f(void){ localtime(0); }\n")
            _init_git(td)
            _, out0, _ = _run_cli(["--repo", td, "--modality", "backend_cli", "--json"])
            rep0 = json.loads(out0)
            fp_c = [f["fingerprint"] for f in rep0["findings"] if f["rule_id"] == "PHA-BE-02"][0]
            self.assertTrue(any(f["rule_id"] == "PHA-CORE-01" for f in rep0["findings"]))
            valid_exp = (datetime.date.today() + datetime.timedelta(days=30)).isoformat()
            _write(td, ".dao-project-audit-dismissed.json", json.dumps([
                {"fingerprint": fp_c, "reason": "single-thread CLI", "owner": "arch", "expires_on": valid_exp},
            ]))
            rc1, out1, _ = _run_cli(["--repo", td, "--allow-dirty-baseline", "--modality", "backend_cli", "--json"])
            self.assertEqual(rc1, 0)
            self.assertEqual(json.loads(out1)["triage_counts"]["dismissed"], 1)
            expired = (datetime.date.today() - datetime.timedelta(days=1)).isoformat()
            _write(td, ".dao-project-audit-dismissed.json", json.dumps([
                {"fingerprint": fp_c, "reason": "old", "owner": "arch", "expires_on": expired},
            ]))
            rc2, out2, _ = _run_cli(["--repo", td, "--allow-dirty-baseline", "--modality", "backend_cli", "--json"])
            self.assertEqual(rc2, 1)
            be_f = [f for f in json.loads(out2)["findings"] if f["fingerprint"] == fp_c][0]
            self.assertEqual(be_f["bucket"], "Act on")
            self.assertTrue(be_f["disposition"]["expired_dismissal"])
            too_long = (datetime.date.today() + datetime.timedelta(days=120)).isoformat()
            _write(td, ".dao-project-audit-dismissed.json", json.dumps([
                {"fingerprint": fp_c, "reason": "forever", "owner": "arch", "expires_on": too_long},
            ]))
            rc3, out3, _ = _run_cli(["--repo", td, "--allow-dirty-baseline", "--modality", "backend_cli", "--json"])
            self.assertEqual(rc3, 2)
            self.assertEqual(json.loads(out3)["error_code"], "ERR_DISMISSAL_TTL_EXCEEDED")

    def test_drift_check_canonical_doc_line_and_detail_fields(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "CONSTRAINTS.md", "# Rules\n\nSee `src/gone.c:42`.\n")
            payload = {
                "ok": True,
                "pass": False,
                "drifts": [
                    {
                        "rule": "missing-file",
                        "doc": "CONSTRAINTS.md",
                        "doc_line": 7,
                        "target": "src/gone.c:42",
                        "detail": "referenced target file does not exist",
                    },
                    {
                        "rule": "legacy-fallback",
                        "doc": "README.md",
                        "line": 12,
                        "target": "src/old.c:3",
                        "message": "legacy drift message",
                    },
                ],
            }
            orig_run = phc.subprocess.run
            def _fake_drift_run(*args: object, **kwargs: object) -> subprocess.CompletedProcess:
                return subprocess.CompletedProcess(args[0], 1, json.dumps(payload), "")
            phc.subprocess.run = _fake_drift_run
            try:
                findings = phc.check_pha_doc_01({
                    "repo": td,
                    "files": ["CONSTRAINTS.md"],
                    "config": {},
                    "dao_code_bin": "dao-code",
                })
            finally:
                phc.subprocess.run = orig_run
            self.assertEqual(len(findings), 2)
            self.assertEqual(findings[0]["line"], 7)
            self.assertEqual(findings[0]["message"], "referenced target file does not exist")
            self.assertEqual(findings[0]["severity"], "P1")
            self.assertEqual(findings[0]["suggested_bucket"], "Act on")
            self.assertEqual(findings[1]["line"], 12)
            self.assertEqual(findings[1]["message"], "legacy drift message")
            self.assertEqual(findings[1]["severity"], "P2")
            self.assertEqual(findings[1]["suggested_bucket"], "Consider")

    def test_be04_excludes_success_branch_ok_guards(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "CMakeLists.txt", "project(demo)\n")
            _write(td, "src/err_map.c", (
                "int map_ok(int eCode) {\n"
                "  if (DC_ERR_OK == eCode) { return 0; }\n"
                "  if (eCode == DM_OK) { return 0; }\n"
                "  if (0 == eCode) { return 0; }\n"
                "  if (eCode == true) { return 0; }\n"
                "  return 1;\n"
                "}\n"
                "int swallow_io(int eCode) {\n"
                "  if (DC_ERR_IO == eCode) { return 0; }\n"
                "  return 1;\n"
                "}\n"
            ))
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--modality", "backend_cli", "--json"])
            self.assertEqual(rc, 1)
            rep = json.loads(out)
            be04 = [f for f in rep["findings"] if f["rule_id"] == "PHA-BE-04"]
            self.assertEqual(len(be04), 1)
            self.assertEqual(be04[0]["line"], 9)

    def test_spot_check_exact_binding_baseline_syntax_and_30s_cap(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/check_mod.py", "def check(x):\n    return x > 0\n")
            _write(td, "other/unrelated.py", "def verify(x):\n    return x > 0\n")
            _write(td, "src/broken_base.py", "def guard_fail(x):\n    return x > 0\n")
            _write(td, "src/syntax_tgt.py", "def guard_syntax(x):\n    return x == 7\n")
            _write(td, "tests/test_seams.py", (
                "import unittest\n"
                "class T(unittest.TestCase):\n"
                "    def test_unrelated(self): self.assertTrue(check_other_name(1) and verify(1))\n"
                "    def test_baseline_red(self): self.assertTrue(False)\n"
                "    def test_syntax_tgt(self):\n"
                "        from src.syntax_tgt import guard_syntax\n"
                "        self.assertTrue(guard_syntax(7))\n"
                "def check_other_name(v): return v == 1\n"
                "def verify(v): return v == 1\n"
            ))
            _init_git(td)
            plan = pha._plan_anti_fake_green(
                td, ["src/check_mod.py", "other/unrelated.py", "tests/test_seams.py"], {"backend_cli"}, {}, 8
            )
            by_p = {it["symbol"]: it for it in plan}
            self.assertEqual(by_p["check"]["covering_test_cmd"], "")
            self.assertEqual(by_p["verify"]["covering_test_cmd"], "")
            cfg = {
                "schema": "dao-project-audit-config-v1",
                "modalities": ["backend_cli"],
                "spot_check_seams": [
                    {
                        "file": "src/broken_base.py", "line": 1, "symbol": "guard_fail",
                        "test_cmd": f'"{sys.executable}" -B -m unittest tests.test_seams.T.test_baseline_red',
                    },
                    {
                        "file": "src/syntax_tgt.py", "line": 1, "symbol": "guard_syntax",
                        "replace_from": "return x == 7", "replace_to": "return (== syntax broken",
                        "test_cmd": f'"{sys.executable}" -B -m unittest tests.test_seams.T.test_syntax_tgt',
                    },
                ],
            }
            _write(td, ".dao-project-audit.json", json.dumps(cfg))
            rc, out, _ = _run_cli([
                "--repo", td, "--allow-dirty-baseline", "--spot-check-mode", "sandbox",
                "--spot-check-timeout-sec", "120", "--json",
            ])
            self.assertEqual(rc, 0)
            rep = json.loads(out)
            self.assertEqual(rep["spot_check"]["timeout_sec"], 30)
            self.assertEqual(rep["spot_check"]["tested"], 1)
            by_sym = {it["symbol"]: it for it in rep["spot_check"]["plan"]}
            self.assertEqual(by_sym["guard_fail"]["status"], "BASELINE_FAIL")
            self.assertFalse(by_sym["guard_fail"]["baseline_passed"])
            self.assertFalse(by_sym["guard_fail"]["perturbation_applied"])
            self.assertEqual(by_sym["guard_syntax"]["status"], "PERTURBATION_ERROR")
            self.assertTrue(by_sym["guard_syntax"]["baseline_passed"])
            self.assertTrue(by_sym["guard_syntax"]["perturbation_applied"])

    def test_classify_sandbox_failure_runtime_error_not_killed(self) -> None:
        rt_out = (
            "ERROR: test_x (tests.T.test_x)\n"
            "Traceback (most recent call last):\n"
            "RuntimeError: boom\n"
            "----------------------------------------------------------------------\n"
            "Ran 1 test in 0.001s\n\n"
            "FAILED (errors=1)\n"
        )
        self.assertEqual(pha._classify_sandbox_failure(rt_out), "PERTURBATION_ERROR")
        fail_out = "FAIL: test_x (tests.T.test_x)\nAssertionError: False is not true\nFAILED (failures=1)\n"
        self.assertEqual(pha._classify_sandbox_failure(fail_out), "KILLED")
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/boom_guard.py", "def boom_guard(x):\n    return x == 1\n")
            _write(td, "tests/test_boom.py", (
                "import unittest\nfrom src.boom_guard import boom_guard\n"
                "class T(unittest.TestCase):\n"
                "    def test_ok(self): self.assertTrue(boom_guard(1))\n"
            ))
            cfg = {
                "schema": "dao-project-audit-config-v1",
                "modalities": ["backend_cli"],
                "spot_check_seams": [{
                    "file": "src/boom_guard.py", "line": 1, "symbol": "boom_guard",
                    "replace_from": "return x == 1", "replace_to": "raise RuntimeError('crash')",
                    "test_cmd": f'"{sys.executable}" -B -m unittest tests.test_boom.T.test_ok',
                }],
            }
            _write(td, ".dao-project-audit.json", json.dumps(cfg))
            _init_git(td)
            rc, out, _ = _run_cli(["--repo", td, "--spot-check-mode", "sandbox", "--json"])
            self.assertEqual(rc, 0)
            rep = json.loads(out)
            self.assertEqual(rep["spot_check"]["plan"][0]["status"], "PERTURBATION_ERROR")

    def test_bind_symbol_ast_rejects_comments_strings_and_wrong_module_homonym(self) -> None:
        comment_only = "# from pkg_a.guard import auth_guard\n# auth_guard(1)\n"
        string_only = 's = "from pkg_a.guard import auth_guard; auth_guard(1)"\n'
        wrong_mod = "from pkg_b.guard import auth_guard\ndef t(): return auth_guard(1)\n"
        valid_py = "from pkg_a.guard import auth_guard\ndef t(): return auth_guard(1)\n"
        self.assertFalse(pha._test_binds_symbol(comment_only, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertFalse(pha._test_binds_symbol(string_only, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertFalse(pha._test_binds_symbol(wrong_mod, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertTrue(pha._test_binds_symbol(valid_py, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        ts_comment = "// import { auth_guard } from './guard';\n/* auth_guard(); */\n"
        ts_real = "import { auth_guard } from './guard';\nauth_guard();\n"
        self.assertFalse(pha._test_binds_symbol(ts_comment, "auth_guard", "src/guard.ts", "tests/guard.test.ts"))
        self.assertTrue(pha._test_binds_symbol(ts_real, "auth_guard", "src/guard.ts", "tests/guard.test.ts"))

    def test_bind_symbol_mixed_import_negatives_and_alias_positives(self) -> None:
        neg_alpha_beta = "import alpha\nfrom beta import check\ncheck(1)\n"
        neg_pkg_ab = "import pkg_a.guard\nimport pkg_b.guard\npkg_b.guard.auth_guard()\n"
        neg_mixed_from = "import pkg_a.guard\nfrom pkg_b.guard import auth_guard\nauth_guard(1)\n"
        neg_shadow = "from src.alpha import check\nfrom beta import check\ncheck(1)\n"
        self.assertFalse(pha._test_binds_symbol(neg_alpha_beta, "check", "src/alpha.py", "tests/test_ab.py"))
        self.assertFalse(pha._test_binds_symbol(neg_pkg_ab, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertFalse(pha._test_binds_symbol(neg_mixed_from, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertFalse(pha._test_binds_symbol(neg_shadow, "check", "src/alpha.py", "tests/test_ab.py"))
        pos_sym_alias = "from pkg_a.guard import auth_guard as g\ng()\n"
        pos_mod_alias = "import pkg_a.guard as pg\npg.auth_guard()\n"
        pos_mod_dotted = "import pkg_a.guard\npkg_a.guard.auth_guard()\n"
        pos_from_mod_alias = "from pkg_a import guard as g\ng.auth_guard()\n"
        self.assertTrue(pha._test_binds_symbol(pos_sym_alias, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertTrue(pha._test_binds_symbol(pos_mod_alias, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertTrue(pha._test_binds_symbol(pos_mod_dotted, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))
        self.assertTrue(pha._test_binds_symbol(pos_from_mod_alias, "auth_guard", "pkg_a/guard.py", "tests/test_g.py"))

    def test_bind_symbol_mixed_import_plan_end_to_end(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/alpha.py", "def check(x):\n    return x > 0\n")
            _write(td, "src/beta.py", "def check(x):\n    return x < 0\n")
            _write(td, "tests/test_mixed.py", "import alpha\nfrom beta import check\ndef test_b(): assert check(-1)\n")
            plan = pha._plan_anti_fake_green(
                td, ["src/alpha.py", "src/beta.py", "tests/test_mixed.py"], {"backend_cli"}, {}, 8
            )
            by_file = {it["file"]: it for it in plan}
            self.assertEqual(by_file["src/alpha.py"]["covering_test_cmd"], "")
            self.assertIn("test_mixed.py", by_file["src/beta.py"]["covering_test_cmd"])

    def test_sandbox_shared_30s_deadline_caps_total_seam_budget(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            _write(td, "src/slow_guard.py", "def slow_guard(x):\n    return x == 1\n")
            _init_git(td)
            plan = [{
                "seam_id": "AFG-01", "file": "src/slow_guard.py", "line": 1, "symbol": "slow_guard",
                "modality_slot": "backend_cli", "covering_test_cmd": "echo ok", "status": "PLANNED",
            }]
            ticks = iter([100.0, 100.0, 122.0])
            seen_timeouts: list[float] = []
            orig_mono, orig_run = pha.time.monotonic, pha.subprocess.run
            def _fake_run(*args: object, **kwargs: object) -> subprocess.CompletedProcess:
                seen_timeouts.append(float(kwargs["timeout"]))
                if len(seen_timeouts) == 1:
                    return subprocess.CompletedProcess(args[0], 0, "ok", "")
                return subprocess.CompletedProcess(args[0], 1, "FAIL: t\nAssertionError\nFAILED (failures=1)\n", "")
            pha.time.monotonic = lambda: next(ticks)
            pha.subprocess.run = _fake_run
            try:
                pha._run_sandbox_spot_check(td, plan, 99)
            finally:
                pha.time.monotonic, pha.subprocess.run = orig_mono, orig_run
            self.assertEqual(len(seen_timeouts), 2)
            self.assertLessEqual(seen_timeouts[0], 30.0)
            self.assertAlmostEqual(seen_timeouts[1], 8.0, places=3)
            self.assertEqual(plan[0]["status"], "KILLED")
            plan2 = [{
                "seam_id": "AFG-02", "file": "src/slow_guard.py", "line": 1, "symbol": "slow_guard",
                "modality_slot": "backend_cli", "covering_test_cmd": "echo ok", "status": "PLANNED",
            }]
            ticks2 = iter([200.0, 200.0, 229.95])
            calls2: list[int] = []
            def _fake_run2(*args: object, **kwargs: object) -> subprocess.CompletedProcess:
                calls2.append(1)
                return subprocess.CompletedProcess(args[0], 0, "ok", "")
            pha.time.monotonic = lambda: next(ticks2)
            pha.subprocess.run = _fake_run2
            try:
                pha._run_sandbox_spot_check(td, plan2, 30)
            finally:
                pha.time.monotonic, pha.subprocess.run = orig_mono, orig_run
            self.assertEqual(len(calls2), 1)
            self.assertEqual(plan2[0]["status"], "TIMEOUT")


if __name__ == "__main__":
    unittest.main()
