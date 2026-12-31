#!/usr/bin/env python3
"""Self-contained 27+ case fixture suite for check_decision_evidence.py.

Covers all P1-P11 positive fixtures, N1-N16 negative fixtures, static AST
security/stdlib audit (V2), and CLI exit-code 0/1/2 + --record alias smoke (V3).
Note: QA-B1 (prototype/build-manifest isolation) is owned by P1 QC/QA review.
"""

import ast
import copy
import datetime
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT_DIR = Path(__file__).resolve().parent
SCRIPT_PATH = SCRIPT_DIR / "check_decision_evidence.py"
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

import check_decision_evidence as cde  # noqa: E402

AS_OF = datetime.date(2026, 12, 30)


def make_base_bundle():
    """Return a clean P1-passing (registry, pre_task, evidence) triple."""
    reg = {
        "schema": "dao-decision-v1",
        "project": "demo-app",
        "registry_version": 3,
        "revision_seq": 12,
        "updated_at": "2026-12-20",
        "principles": [
            {
                "id": "principle:PR-01",
                "version": 1,
                "order": 1,
                "title": "Preserve deterministic local replay",
                "statement": "State transitions replay identically from input log.",
                "status": "active",
                "superseded_by": None,
                "approved_by": "project-owner",
                "approved_seq": 1,
                "approved_at": "2026-11-10",
            }
        ],
        "goals": [
            {
                "id": "goal:O-01",
                "title": "Cut cold-start latency",
                "parent_goal_id": None,
                "metric": "cold_start_p95",
                "unit": "ms",
                "direction": "down",
                "baseline": 420.0,
                "baseline_date": "2026-12-01",
                "target": 250.0,
                "guardrail": {
                    "metric": "rss_memory_p95",
                    "unit": "MB",
                    "direction": "down",
                    "limit": 180.0,
                },
                "method_ref": "docs/bench_cold_start.md#v2",
                "status": "active",
                "superseded_by": None,
            }
        ],
        "journeys": [
            {
                "id": "journey:GJ-01",
                "title": "Clean install launch to first workspace render",
                "owner": "core-runtime",
                "status": "active",
                "approved_by": None,
                "retirement_reason": None,
            }
        ],
    }
    thresholds = {
        "adopt": "cold_start_p95 <= 250 ms and rss_memory_p95 <= 180 MB",
        "adapt": "250 ms < cold_start_p95 <= 320 ms and rss_memory_p95 <= 180 MB",
        "reject": "cold_start_p95 > 320 ms or rss_memory_p95 > 180 MB",
    }
    pre = {
        "schema": "dao-decision-v1",
        "task_id": "T1230-090000",
        "project": "demo-app",
        "task_start_seq": 15,
        "approved_before_task_seq": 12,
        "approved_by": "architect-lead",
        "registry_version": 3,
        "registry_sha256": cde.compute_registry_sha256(reg),
        "frozen_registry": None,
        "target_goal_id": "goal:O-01",
        "exemption_mode": "none",
        "claim": "Lazy manifest loading cuts cold_start_p95 under RSS guardrail.",
        "thresholds": thresholds,
        "baseline_method_version": "bench-v2.1",
        "dataset_ref": "fixtures/cold_start_50_plugins@sha256:abcd1234",
        "cut_off": "2026-12-31",
        "active_journey_ids": ["journey:GJ-01"],
        "approved_revisions": [],
    }
    ev = {
        "schema": "dao-decision-v1",
        "task_id": "T1230-090000",
        "project": "demo-app",
        "candidate_ref": "commit:9f8e7d6",
        "target_goal_id": "goal:O-01",
        "exemption_mode": "none",
        "snapshot_replay": False,
        "claims_measured_gain": True,
        "method_version": "bench-v2.1",
        "dataset_ref": "fixtures/cold_start_50_plugins@sha256:abcd1234",
        "thresholds_sha256": cde.compute_canonical_sha256(thresholds),
        "measurements": {
            "observed_before": 420.0,
            "observed_after": 238.0,
            "guardrail_before": 162.0,
            "guardrail_after": 168.0,
        },
        "observation": "30 cold runs moved cold_start_p95 420.0->238.0 ms; RSS 162->168 MB.",
        "interpretation": "Deferred manifest parsing removed startup I/O under 180 MB cap.",
        "verdict": "adopt",
        "reopening_criterion": None,
        "adapt_details": None,
        "ask_question": None,
        "rejection_reason": None,
        "scope_note": None,
        "cited_ids": ["principle:PR-01", "goal:O-01", "journey:GJ-01"],
        "journey_checks": [{"id": "journey:GJ-01", "status": "pass"}],
    }
    return reg, pre, ev


def err_codes(report):
    return {item["code"] for item in report["errors"]}


def warn_codes(report):
    return {item["code"] for item in report["warnings"]}


class TestDecisionEvidencePositive(unittest.TestCase):
    """P1-P11 positive fixtures (must exit 0)."""

    def test_p01_normal_complete_adopt(self):
        reg, pre, ev = make_base_bundle()
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0)
        self.assertEqual(rep["status"], "PASS")
        self.assertTrue(rep["delivery_gate_cleared"])
        self.assertEqual(rep["errors"], [])
        self.assertEqual(rep["warnings"], [])

    def test_p02_approved_post_revision_registry(self):
        reg, pre, ev = make_base_bundle()
        reg["principles"].append(
            {
                "id": "principle:PR-02",
                "version": 1,
                "order": 2,
                "title": "Keep cold boot deterministic",
                "statement": "No network calls during cold startup.",
                "status": "active",
                "superseded_by": None,
                "approved_by": "project-owner",
                "approved_seq": 16,
                "approved_at": "2026-12-29",
            }
        )
        reg["revision_seq"] = 16
        pre["approved_revisions"].append(
            {
                "revision_seq": 16,
                "new_registry_sha256": cde.compute_registry_sha256(reg),
                "approved_by": "project-owner",
                "approved_at": "2026-12-29",
                "reason": "Owner approved adding PR-02 after design review.",
                "new_principle_ids": ["principle:PR-02"],
                "retired_journey_ids": [],
            }
        )
        ev["cited_ids"].append("principle:PR-02")
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p03_historical_snapshot_replay(self):
        reg, pre, ev = make_base_bundle()
        frozen = copy.deepcopy(reg)
        pre["frozen_registry"] = frozen
        pre["registry_sha256"] = cde.compute_registry_sha256(frozen)
        reg["principles"][0]["status"] = "retired"
        reg["goals"][0]["status"] = "met"
        ev["snapshot_replay"] = True
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p04_desk_principle_reject(self):
        reg, pre, ev = make_base_bundle()
        pre["exemption_mode"] = "desk_principle_reject"
        ev["exemption_mode"] = "desk_principle_reject"
        ev["verdict"] = "reject"
        ev["claims_measured_gain"] = False
        ev["measurements"] = None
        ev["cited_ids"] = ["principle:PR-01"]
        ev["rejection_reason"] = "Violates deterministic local replay invariant."
        ev["reopening_criterion"] = "Reopen only if deterministic log hooks exist."
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p05_greenfield_fact_only_and_require_decided(self):
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["status"] = "baseline_pending"
        reg["goals"][0]["baseline"] = None
        reg["goals"][0]["baseline_date"] = None
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        pre["exemption_mode"] = "greenfield_fact_only"
        ev["exemption_mode"] = "greenfield_fact_only"
        ev["claims_measured_gain"] = False
        ev["measurements"] = None
        ev["verdict"] = "ask"
        ev["ask_question"] = "Should we freeze 420 ms on 50-plugin fixture as baseline?"
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertFalse(rep["delivery_gate_cleared"])
        self.assertTrue(rep["pending_human_decision"])
        rep_req = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF, require_decided=True)
        self.assertEqual(rep_req["exit_code"], 1)
        self.assertIn("PENDING_HUMAN_DECISION", err_codes(rep_req))

    def test_p06_reversible_cleanup_no_direct_goal(self):
        reg, pre, ev = make_base_bundle()
        pre["exemption_mode"] = "reversible_cleanup_no_direct_goal"
        pre["target_goal_id"] = None
        ev["exemption_mode"] = "reversible_cleanup_no_direct_goal"
        ev["target_goal_id"] = None
        ev["claims_measured_gain"] = False
        ev["measurements"] = None
        ev["verdict"] = "adopt"
        ev["scope_note"] = "Removed dead parser helper; zero behavior delta."
        ev["cited_ids"] = ["principle:PR-01", "journey:GJ-01"]
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p07_valid_adapt_verdict(self):
        reg, pre, ev = make_base_bundle()
        ev["measurements"]["observed_after"] = 295.0
        ev["measurements"]["guardrail_after"] = 170.0
        ev["verdict"] = "adapt"
        ev["adapt_details"] = {
            "kept_part": "Deferred manifest schema parsing",
            "changed_part": "Pre-warm icon index asynchronously",
            "forcing_fact": "Cold start reached 295 ms (>250 ms target, <=320 ms adapt band).",
        }
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p08_cjk_inline_refs_and_ignored_regions(self):
        reg, pre, ev = make_base_bundle()
        prose = (
            "\u9075\u5faaprinciple:PR-01\u89c4\u8303\uff0c\u63a7\u5236P0/P4\u98ce\u9669\u4e0e"
            "G-01\u95e8\u7981\u53caP50/P95/P99\u5ef6\u8fdf\u3002\n"
            "Inline code `principle:PR-99` ignored.\n"
            "<!-- goal:O-99 ignored -->\n"
            "```text\ngoal:O-97 ignored\n```\n"
            "* [ ] goal:O-98 ignored\n"
            "- [ ] principle:PR-98 ignored\n"
        )
        self.assertEqual(cde.extract_inline_typed_ids(prose), {"principle:PR-01"})
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF, doc_prose=prose)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])

    def test_p09_exact_90_day_baseline_boundary(self):
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["baseline_date"] = "2026-10-01"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF, strict=True)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["warnings"], [])
        self.assertEqual(rep["errors"], [])

    def test_p10_embedded_markdown_and_approved_journey_retirement(self):
        reg, pre, ev = make_base_bundle()
        reg["journeys"].append(
            {
                "id": "journey:GJ-02",
                "title": "Legacy importer flow",
                "owner": "core-runtime",
                "status": "active",
                "approved_by": None,
                "retirement_reason": None,
            }
        )
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        pre["active_journey_ids"] = ["journey:GJ-01", "journey:GJ-02"]
        reg["journeys"][1]["status"] = "retired_approved"
        reg["journeys"][1]["approved_by"] = "project-owner"
        reg["journeys"][1]["retirement_reason"] = "Replaced by v2 batch importer."
        pre["approved_revisions"].append(
            {
                "revision_seq": 16,
                "new_registry_sha256": cde.compute_registry_sha256(reg),
                "approved_by": "project-owner",
                "approved_at": "2026-12-28",
                "reason": "Retire GJ-02 after v2 cutover.",
                "new_principle_ids": [],
                "retired_journey_ids": ["journey:GJ-02"],
            }
        )
        bundle = {
            "schema": "dao-decision-v1",
            "registry": reg,
            "pre_task": pre,
            "evidence": ev,
        }
        with tempfile.TemporaryDirectory() as tmp:
            doc = Path(tmp) / "PROJECT_GOALS.md"
            doc.write_text(
                "# Project Goals\n\n```json dao-decision-v1\n"
                + json.dumps(bundle, ensure_ascii=False)
                + "\n```\n",
                encoding="utf-8",
            )
            rc = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--doc", str(doc), "--as-of", "2026-12-30", "--json"],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(rc.returncode, 0, rc.stdout + rc.stderr)
            out = json.loads(rc.stdout)
            self.assertEqual(out["status"], "PASS")
            self.assertEqual(out["errors"], [])

    def test_p11_four_or_more_cited_principles_pass(self):
        reg, pre, ev = make_base_bundle()
        for num in range(2, 6):
            reg["principles"].append(
                {
                    "id": f"principle:PR-0{num}",
                    "version": 1,
                    "order": num,
                    "title": f"Principle {num}",
                    "statement": f"Deterministic invariant #{num}.",
                    "status": "active",
                    "superseded_by": None,
                    "approved_by": "project-owner",
                    "approved_seq": num,
                    "approved_at": "2026-11-15",
                }
            )
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        ev["cited_ids"] = [
            "principle:PR-01",
            "principle:PR-02",
            "principle:PR-03",
            "principle:PR-04",
            "goal:O-01",
            "journey:GJ-01",
        ]
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0, rep)
        self.assertEqual(rep["errors"], [])
        self.assertEqual(rep["warnings"], [])


class TestDecisionEvidenceNegative(unittest.TestCase):
    """N1-N16 negative fixtures (must exit 1 or 2)."""

    def test_n01_missing_or_placeholder_guardrail(self):
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["guardrail"] = None
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("MISSING_GUARDRAIL", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        del reg["goals"][0]["guardrail"]["limit"]
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("MISSING_GUARDRAIL", err_codes(rep))

        placeholders = [
            "", "...", "\u2026", "none", "N/A", "na", "TBD", "TODO",
            "-", "?", "\u65e0", "\u6682\u65e0", "\u5f85\u5b9a",
        ]
        for ph in placeholders:
            with self.subTest(placeholder=ph):
                reg, pre, ev = make_base_bundle()
                reg["goals"][0]["guardrail"]["metric"] = ph
                pre["registry_sha256"] = cde.compute_registry_sha256(reg)
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("UNFILLED_PLACEHOLDER", err_codes(rep))

    def test_n02_broken_parent_goal_ref_and_cycle(self):
        reg, pre, ev = make_base_bundle()
        child = copy.deepcopy(reg["goals"][0])
        child["id"] = "goal:O-02"
        child["parent_goal_id"] = "goal:O-999"
        reg["goals"].append(child)
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("BROKEN_PARENT_GOAL_REF", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        g2 = copy.deepcopy(reg["goals"][0])
        g2["id"] = "goal:O-02"
        g2["parent_goal_id"] = "goal:O-01"
        reg["goals"][0]["parent_goal_id"] = "goal:O-02"
        reg["goals"].append(g2)
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("GOAL_PARENT_CYCLE", err_codes(rep))

    def test_n03_retired_or_superseded_id_reused(self):
        reg, pre, ev = make_base_bundle()
        reg["principles"][0]["status"] = "retired"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("RETIRED_ID_REUSED", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["status"] = "retired"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("RETIRED_ID_REUSED", err_codes(rep))

    def test_n04_self_certified_snapshot_mismatch_and_invalid_revision(self):
        # N4a: same-commit self-certified principle (approved_seq >= task_start_seq)
        reg, pre, ev = make_base_bundle()
        reg["principles"].append(
            {
                "id": "principle:PR-02",
                "version": 1,
                "order": 2,
                "title": "Self-added principle",
                "statement": "Added in same commit.",
                "status": "active",
                "superseded_by": None,
                "approved_by": "dev",
                "approved_seq": 15,
                "approved_at": "2026-12-30",
            }
        )
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        ev["cited_ids"].append("principle:PR-02")
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("SELF_CERTIFIED_PRINCIPLE", err_codes(rep))

        # N4b: registry mutated without matching snapshot digest
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["target"] = 300.0
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("REGISTRY_SNAPSHOT_MISMATCH", err_codes(rep))

        # N4c: invalid approved_revisions[] entries (empty approved_by, bad date, non-monotonic)
        bad_revs = [
            {"revision_seq": 16, "new_registry_sha256": "a" * 64, "approved_by": "", "approved_at": "2026-12-29", "reason": "ok"},
            {"revision_seq": 16, "new_registry_sha256": "a" * 64, "approved_by": "owner", "approved_at": "2026-02-30", "reason": "ok"},
            {"revision_seq": 12, "new_registry_sha256": "a" * 64, "approved_by": "owner", "approved_at": "2026-12-29", "reason": "ok"},
        ]
        for rev in bad_revs:
            with self.subTest(rev=rev):
                reg, pre, ev = make_base_bundle()
                pre["approved_revisions"] = [rev]
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("INVALID_APPROVED_REVISION", err_codes(rep))

    def test_n05_threshold_missing_or_tampered(self):
        reg, pre, ev = make_base_bundle()
        pre["thresholds"]["reject"] = ""
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("PRE_REGISTERED_THRESHOLD_MISSING_OR_TAMPERED", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        ev["thresholds_sha256"] = "0" * 64
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("PRE_REGISTERED_THRESHOLD_MISSING_OR_TAMPERED", err_codes(rep))

    def test_n06_method_or_dataset_drift(self):
        reg, pre, ev = make_base_bundle()
        ev["method_version"] = "bench-v3.0"
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("METHOD_OR_DATASET_DRIFT", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        ev["dataset_ref"] = "fixtures/cold_start_10_plugins@sha256:9999"
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("METHOD_OR_DATASET_DRIFT", err_codes(rep))

    def test_n07_incomplete_measurements(self):
        for missing_key in ("observed_before", "guardrail_after"):
            with self.subTest(missing_key=missing_key):
                reg, pre, ev = make_base_bundle()
                ev["measurements"][missing_key] = None
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("INCOMPLETE_MEASUREMENTS", err_codes(rep))

    def test_n08_guardrail_breached_and_target_regressed(self):
        # N8a: down guardrail breached
        reg, pre, ev = make_base_bundle()
        ev["measurements"]["observed_after"] = 210.0
        ev["measurements"]["guardrail_after"] = 215.0
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("GUARDRAIL_BREACHED", err_codes(rep))

        # N8b: up guardrail breached
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["guardrail"] = {
            "metric": "pass_rate",
            "unit": "%",
            "direction": "up",
            "limit": 99.0,
        }
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        ev["measurements"]["guardrail_before"] = 99.5
        ev["measurements"]["guardrail_after"] = 94.5
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("GUARDRAIL_BREACHED", err_codes(rep))

        # N8c: target regressed on adopt
        reg, pre, ev = make_base_bundle()
        ev["measurements"]["observed_after"] = 480.0
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("TARGET_REGRESSED_ON_ADOPT", err_codes(rep))

    def test_n09_unapproved_journey_removal_and_check_fail(self):
        # N9a: active journey deleted from registry
        reg, pre, ev = make_base_bundle()
        reg["journeys"] = []
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("UNAPPROVED_JOURNEY_REMOVAL", err_codes(rep))

        # N9b: retired_approved missing approved_by / retirement_reason
        reg, pre, ev = make_base_bundle()
        reg["journeys"][0]["status"] = "retired_approved"
        reg["journeys"][0]["approved_by"] = ""
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("UNAPPROVED_JOURNEY_REMOVAL", err_codes(rep))

        # N9c: journey_checks reports fail on adopt
        reg, pre, ev = make_base_bundle()
        ev["journey_checks"] = [{"id": "journey:GJ-01", "status": "fail"}]
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("JOURNEY_CHECK_FAILED_ON_ADOPT", err_codes(rep))

    def test_n10_evidence_body_todo_and_tbd(self):
        reg, pre, ev = make_base_bundle()
        ev["observation"] = "cold_start_p95 dropped to 238ms; TODO confirm warm path"
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("UNFILLED_PLACEHOLDER", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        ev["interpretation"] = "TBD"
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("UNFILLED_PLACEHOLDER", err_codes(rep))

    def test_n11_duplicate_mixed_or_unknown_verdict(self):
        for bad in ("adopt|adapt", "ship", ["adopt", "reject"]):
            with self.subTest(verdict=bad):
                reg, pre, ev = make_base_bundle()
                ev["verdict"] = bad
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("INVALID_VERDICT", err_codes(rep))

    def test_n12_reject_missing_reopening_and_adapt_incomplete(self):
        for bad in ("", "\u5f85\u5b9a"):
            with self.subTest(reopening=bad):
                reg, pre, ev = make_base_bundle()
                ev["verdict"] = "reject"
                ev["reopening_criterion"] = bad
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("MISSING_REOPENING_CRITERION", err_codes(rep))

        reg, pre, ev = make_base_bundle()
        ev["verdict"] = "adapt"
        ev["adapt_details"] = {
            "kept_part": "Manifest lazy load",
            "changed_part": "Async icon warm",
            "forcing_fact": "",
        }
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("INCOMPLETE_ADAPT", err_codes(rep))

    def test_n13_greenfield_claiming_measured_gain_without_baseline(self):
        for verdict, gain in (("adopt", False), ("ask", True)):
            with self.subTest(verdict=verdict, gain=gain):
                reg, pre, ev = make_base_bundle()
                reg["goals"][0]["status"] = "baseline_pending"
                reg["goals"][0]["baseline"] = None
                reg["goals"][0]["baseline_date"] = None
                pre["registry_sha256"] = cde.compute_registry_sha256(reg)
                pre["exemption_mode"] = "greenfield_fact_only"
                ev["exemption_mode"] = "greenfield_fact_only"
                ev["verdict"] = verdict
                ev["claims_measured_gain"] = gain
                ev["ask_question"] = "Approve baseline?"
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("GAIN_WITHOUT_BASELINE", err_codes(rep))

    def test_n14_future_stale_and_invalid_baseline_date(self):
        # N14a: future baseline on gain
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["baseline_date"] = "2027-01-15"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("FUTURE_BASELINE_FOR_GAIN", err_codes(rep))

        # N14b: stale >90d (91d) warn -> exit 0, --strict -> exit 1
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["baseline_date"] = "2026-09-30"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 0)
        self.assertIn("STALE_BASELINE", warn_codes(rep))
        rep_strict = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF, strict=True)
        self.assertEqual(rep_strict["exit_code"], 1)

        # N14c: invalid calendar date
        reg, pre, ev = make_base_bundle()
        reg["goals"][0]["baseline_date"] = "2026-02-30"
        pre["registry_sha256"] = cde.compute_registry_sha256(reg)
        rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
        self.assertEqual(rep["exit_code"], 1)
        self.assertIn("INVALID_DATE", err_codes(rep))

    def test_n15_non_finite_numeric_readings(self):
        for bad in (float("nan"), float("inf"), float("-inf"), "238ms", True):
            with self.subTest(bad=repr(bad)):
                reg, pre, ev = make_base_bundle()
                ev["measurements"]["observed_after"] = bad
                rep = cde.evaluate_bundle(reg, pre, ev, as_of=AS_OF)
                self.assertEqual(rep["exit_code"], 1)
                self.assertIn("NON_FINITE_NUMBER", err_codes(rep))

    def test_n16_missing_unreadable_and_ambiguous_dual_block(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # N16a: missing file -> exit 2
            r1 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--registry", str(root / "missing.json"), "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(r1.returncode, 2)
            self.assertIn("UNVERIFIABLE_INPUT", err_codes(json.loads(r1.stdout)))

            # N16b: malformed JSON -> exit 2
            bad_json = root / "bad.json"
            bad_json.write_text("{not valid json", encoding="utf-8")
            r2 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--registry", str(bad_json), "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(r2.returncode, 2)
            self.assertIn("UNVERIFIABLE_INPUT", err_codes(json.loads(r2.stdout)))

            # N16c: --evidence without --pre-task -> exit 2
            reg, _, ev = make_base_bundle()
            reg_p = root / "reg.json"
            ev_p = root / "ev.json"
            reg_p.write_text(json.dumps(reg), encoding="utf-8")
            ev_p.write_text(json.dumps(ev), encoding="utf-8")
            r3 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--registry", str(reg_p), "--evidence", str(ev_p), "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(r3.returncode, 2)
            self.assertIn("UNVERIFIABLE_INPUT", err_codes(json.loads(r3.stdout)))

            # N16d: --doc with two dao-decision-v1 blocks -> exit 1
            dual_doc = root / "dual.md"
            blk = "```json dao-decision-v1\n" + json.dumps(reg) + "\n```\n"
            dual_doc.write_text("# Dual\n" + blk + "\n" + blk, encoding="utf-8")
            r4 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--doc", str(dual_doc), "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(r4.returncode, 1)
            self.assertIn("AMBIGUOUS_REGISTRY_SOURCE", err_codes(json.loads(r4.stdout)))


class TestSecurityAndCliContract(unittest.TestCase):
    """V2 static AST security audit & V3 CLI exit-code + --record alias."""

    def test_v2_static_ast_security_and_stdlib_only(self):
        tree = ast.parse(SCRIPT_PATH.read_text(encoding="utf-8"))
        allowed_imports = {
            "argparse", "datetime", "hashlib", "json",
            "math", "pathlib", "re", "sys", "typing",
        }
        banned_calls = {"eval", "exec", "compile", "__import__"}
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    self.assertIn(alias.name.split(".")[0], allowed_imports)
            elif isinstance(node, ast.ImportFrom):
                self.assertIn((node.module or "").split(".")[0], allowed_imports)
            elif isinstance(node, ast.Call):
                if isinstance(node.func, ast.Name):
                    self.assertNotIn(node.func.id, banned_calls)
                elif isinstance(node.func, ast.Attribute):
                    self.assertNotIn(node.func.attr, {"system", "popen", "Popen"})

    def test_v3_cli_exit_codes_and_record_alias(self):
        reg, pre, ev = make_base_bundle()
        bundle = {"schema": "dao-decision-v1", "registry": reg, "pre_task": pre, "evidence": ev}
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bpath = root / "bundle.json"
            bpath.write_text(json.dumps(bundle, ensure_ascii=False), encoding="utf-8")
            # Pass via --bundle and via --record alias (exit 0)
            for flag in ("--bundle", "--record"):
                res = subprocess.run(
                    [sys.executable, "-I", "-B", str(SCRIPT_PATH), flag, str(bpath), "--as-of", "2026-12-30", "--json"],
                    capture_output=True, text=True, check=False,
                )
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                self.assertEqual(json.loads(res.stdout)["status"], "PASS")
            # Violation via --record (exit 1)
            bad_bundle = copy.deepcopy(bundle)
            bad_bundle["evidence"]["measurements"]["guardrail_after"] = 250.0
            bad_p = root / "bad_bundle.json"
            bad_p.write_text(json.dumps(bad_bundle, ensure_ascii=False), encoding="utf-8")
            res1 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--record", str(bad_p), "--as-of", "2026-12-30", "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(res1.returncode, 1)
            self.assertIn("GUARDRAIL_BREACHED", err_codes(json.loads(res1.stdout)))
            # Unverifiable via malformed --as-of (exit 2)
            res2 = subprocess.run(
                [sys.executable, "-I", "-B", str(SCRIPT_PATH), "--bundle", str(bpath), "--as-of", "not-a-date", "--json"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(res2.returncode, 2)
            self.assertIn("UNVERIFIABLE_INPUT", err_codes(json.loads(res2.stdout)))


if __name__ == "__main__":
    unittest.main()
