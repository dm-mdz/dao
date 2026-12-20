#!/usr/bin/env python3
"""Automated end-to-end test suite for tools/migrate_legacy.py.

Verifies:
  1. SQLite (.db) migration of doc-review, testcases (with runs & 5-state results) and tracker.
  2. JSON fallback (.db.json / .json) migration.
  3. --dry-run produces zero writes to target data-dir.
  4. Double-run idempotency (second run imports 0 new records and leaves JSONL untouched).
"""

from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
from pathlib import Path


SCRIPT_PATH = Path(__file__).resolve().parent / "migrate_legacy.py"


def build_sqlite_fixtures(base: Path) -> tuple[Path, Path, Path]:
    sharp_dir = base / "dir#1"
    sharp_dir.mkdir(parents=True, exist_ok=True)
    doc_db = sharp_dir / "legacy#doc.db"
    tc_db = sharp_dir / "legacy#tc.db"
    trk_db = sharp_dir / "legacy#trk.db"

    conn = sqlite3.connect(doc_db)
    conn.executescript(
        """
        CREATE TABLE project_stages (
          stage_id TEXT PRIMARY KEY, proj_id TEXT, stage_no INT, code TEXT, name TEXT,
          status TEXT, created_at TEXT, updated_at TEXT
        );
        CREATE TABLE doc_registry (
          doc_id TEXT PRIMARY KEY, proj_id TEXT, doc_rel_path TEXT, stage_code TEXT,
          doc_type TEXT, title TEXT, lifecycle_status TEXT, version INT, doc_hash TEXT,
          archived_at TEXT, archived_by TEXT, updated_at TEXT
        );
        CREATE TABLE anchors (
          anchor_id TEXT PRIMARY KEY, proj_id TEXT, doc_rel_path TEXT, doc_hash TEXT,
          line_start INT, line_end INT, quote TEXT, prefix TEXT, suffix TEXT,
          occurrence_index INT, anchor_state TEXT, updated_at TEXT
        );
        CREATE TABLE threads (
          thread_id TEXT PRIMARY KEY, anchor_id TEXT, proj_id TEXT, doc_rel_path TEXT,
          status TEXT, author_type TEXT, author_name TEXT, body TEXT,
          created_at TEXT, updated_at TEXT, resolved_at TEXT, verified_at TEXT
        );
        CREATE TABLE replies (
          reply_id TEXT PRIMARY KEY, thread_id TEXT, author_type TEXT, author_name TEXT,
          body TEXT, created_at TEXT
        );
        CREATE TABLE doc_archives (
          archive_id TEXT PRIMARY KEY, doc_id TEXT, proj_id TEXT, doc_rel_path TEXT,
          stage_code TEXT, doc_type TEXT, version INT, doc_hash TEXT, snapshot_text TEXT,
          archived_by TEXT, note TEXT, archived_at TEXT
        );
        INSERT INTO project_stages VALUES ('st1', 'DEMO', 1, 'P1', 'Phase 1', 'ACTIVE', 't', 't');
        INSERT INTO doc_registry VALUES (
          'DOC-LEG-1', 'DEMO', 'docx/prd_core.md', 'P1', 'PRD', 'Core PRD',
          'APPROVED', 1, 'abc', NULL, '', 't'
        );
        INSERT INTO anchors VALUES (
          'anc1', 'DEMO', 'docx/prd_core.md', 'abc', 2, 2, 'must pass', 'all checks ',
          ' before release', 0, 'ATTACHED', 't'
        );
        INSERT INTO threads VALUES (
          'THR-LEG-1', 'anc1', 'DEMO', 'docx/prd_core.md', 'VERIFIED', 'human',
          'reviewer1', 'Clarify timeout', 't', 't', 't', 't'
        );
        INSERT INTO replies VALUES ('rep1', 'THR-LEG-1', 'ai', 'author1', 'Updated to 30s', 't');
        INSERT INTO doc_archives VALUES (
          'arc1', 'DOC-LEG-1', 'DEMO', 'docx/prd_core.md', 'P1', 'PRD', 1, 'abc',
          '# Core PRD\nall checks must pass before release\n', 'reviewer1', 'v1 baseline', 't'
        );
        """
    )
    conn.commit()
    conn.close()

    conn = sqlite3.connect(tc_db)
    conn.executescript(
        """
        CREATE TABLE projects (id INT PRIMARY KEY, code TEXT, name TEXT, next_seq INT, created_at INT, updated_at INT);
        CREATE TABLE project_stages (id INT PRIMARY KEY, project_id INT, stage_no INT, code TEXT, name TEXT, status TEXT, created_at INT, updated_at INT);
        CREATE TABLE test_cases (
          id INT PRIMARY KEY, project_id INT, stage_id INT, tc_key TEXT, title TEXT,
          suite TEXT, target_device TEXT, priority TEXT, preconditions TEXT,
          steps_text TEXT, expected TEXT, linked_doc_id TEXT, review_status TEXT,
          author_name TEXT, reviewer_name TEXT, created_at INT, updated_at INT
        );
        CREATE TABLE tc_reviews (id INT PRIMARY KEY, tc_id INT, actor_name TEXT, decision TEXT, comment TEXT, created_at INT);
        CREATE TABLE test_runs (id INT PRIMARY KEY, project_id INT, stage_id INT, name TEXT, env_label TEXT, status TEXT, created_by TEXT, created_at INT, updated_at INT);
        CREATE TABLE test_results (
          id INT PRIMARY KEY, run_id INT, tc_id INT, tc_key TEXT, status TEXT,
          evidence TEXT, actual_device TEXT, linked_issue_key TEXT, executor_name TEXT, updated_at INT
        );
        INSERT INTO projects VALUES (1, 'DEMO', 'Demo App', 3, 1, 1);
        INSERT INTO project_stages VALUES (1, 1, 1, 'P1', 'Phase 1', 'ACTIVE', 1, 1);
        INSERT INTO test_cases VALUES (
          1, 1, 1, 'TC-DEMO-P1-001', 'Login happy path', 'auth', 'mac', 'P0',
          'user exists', '1. enter creds', 'login ok', 'DOC-LEG-1', 'APPROVED',
          'qa1', 'lead1', 1, 1
        );
        INSERT INTO test_cases VALUES (
          2, 1, 1, 'TC-DEMO-P1-002', 'Legacy flow', 'legacy', 'ios', 'P2',
          '', '1. open old screen', 'deprecated', '', 'DEPRECATED',
          'qa1', 'lead1', 1, 1
        );
        INSERT INTO test_cases VALUES (
          3, 1, 1, 'TC-DEMO-P1-003', 'Rejected flow', 'auth', 'mac', 'P1',
          '', '1. missing assert', 'should fail review', '', 'REJECTED',
          'qa1', 'lead1', 1, 1
        );
        INSERT INTO tc_reviews VALUES (1, 1, 'lead1', 'COMMENT', 'Looks solid', 1);
        INSERT INTO tc_reviews VALUES (2, 3, 'lead1', 'REJECT', 'Needs clear steps', 1);
        INSERT INTO test_runs VALUES (10, 1, 1, 'Smoke Run 1', 'macOS-arm64', 'ACTIVE', 'qa1', 1, 1);
        INSERT INTO test_results VALUES (
          100, 10, 1, 'TC-DEMO-P1-001', 'PASS', 'smoke log ok', 'mac', '', 'qa1', 1
        );
        """
    )
    conn.commit()
    conn.close()

    conn = sqlite3.connect(trk_db)
    conn.executescript(
        """
        CREATE TABLE projects (id INT PRIMARY KEY, code TEXT, name TEXT, phase TEXT, repo_path TEXT, next_seq INT, created_at INT, updated_at INT);
        CREATE TABLE project_stages (id INT PRIMARY KEY, project_id INT, stage_no INT, code TEXT, name TEXT, status TEXT, created_at INT, updated_at INT);
        CREATE TABLE issues (
          id INT PRIMARY KEY, project_id INT, stage_id INT, issue_key TEXT, title TEXT,
          kind TEXT, severity TEXT, area TEXT, description TEXT, status TEXT,
          reporter_id TEXT, assignee_id TEXT, root_cause TEXT, dev_evidence TEXT,
          verify_note TEXT, commit_sha TEXT, qa_evidence TEXT, attachments_json TEXT,
          linked_doc_id TEXT, linked_tc_key TEXT, created_at INT, updated_at INT
        );
        CREATE TABLE audit_log (id INT PRIMARY KEY, issue_id INT, actor_id TEXT, action TEXT, from_status TEXT, to_status TEXT, summary TEXT, detail_json TEXT, created_at INT);
        INSERT INTO projects VALUES (1, 'DEMO', 'Demo App', 'INTEGRATION', '.', 3, 1, 1);
        INSERT INTO project_stages VALUES (1, 1, 1, 'P1', 'Phase 1', 'ACTIVE', 1, 1);
        INSERT INTO issues VALUES (
          1, 1, 1, 'DEMO-1', 'Null deref on startup', 'bug', 'P0', 'core',
          'crash when config empty', 'CLOSED', 'qa1', 'dev1', 'null check missing',
          'added guard', 'verified pass', 'a1b2c3d', 'log ok',
          '["/api/uploads/sample.png"]', 'DOC-LEG-1', 'TC-DEMO-P1-001', 1, 1
        );
        INSERT INTO issues VALUES (
          2, 1, 1, 'DEMO-2', 'Cosmetic border pixel', 'bug', 'P2', 'ui',
          '1px offset', 'WONTFIX', 'qa1', '', '', '', 'accepted by design', '', '',
          '[]', '', '', 1, 1
        );
        INSERT INTO issues VALUES (
          3, 1, 1, 'DEMO-3', 'Same title open issue', 'bug', 'P1', 'core',
          'first occurrence', 'OPEN', 'qa1', 'dev1', '', '', '', '', '',
          '[]', '', '', 1, 1
        );
        INSERT INTO issues VALUES (
          4, 1, 1, 'DEMO-4', 'Same title open issue', 'bug', 'P1', 'core',
          'second distinct legacy record', 'OPEN', 'qa1', 'dev2', '', '', '', '', '',
          '[]', '', '', 1, 1
        );
        """
    )
    conn.commit()
    conn.close()
    return doc_db, tc_db, trk_db


def build_json_fallback_fixtures(base: Path) -> tuple[Path, Path, Path]:
    doc_json = base / "doc.db.json"
    tc_json = base / "tc.db.json"
    trk_json = base / "trk.db.json"

    doc_json.write_text(
        json.dumps(
            {
                "stages": [{"code": "P2", "name": "Phase 2"}],
                "doc_registry": [
                    {
                        "doc_id": "DOC-JSON-1",
                        "doc_rel_path": "docx/hld_sync.md",
                        "stage_code": "P2",
                        "doc_type": "HLD",
                        "title": "Sync HLD",
                        "lifecycle_status": "IN_REVIEW",
                    }
                ],
                "anchors": [
                    {
                        "anchor_id": "anc-j1",
                        "doc_rel_path": "docx/hld_sync.md",
                        "line_start": "N/A",
                        "line_end": "bad",
                        "quote": "mTLS handshake",
                        "prefix": "require ",
                        "suffix": " always",
                        "occurrence_index": "bad_occ",
                    }
                ],
                "threads": [
                    {
                        "thread_id": "THR-JSON-1",
                        "anchor_id": "anc-j1",
                        "doc_rel_path": "docx/hld_sync.md",
                        "status": "OPEN",
                        "author_name": "sec1",
                        "body": "Verify cert pinning",
                    }
                ],
                "replies": [],
                "doc_archives": [],
            }
        ),
        encoding="utf-8",
    )

    tc_json.write_text(
        json.dumps(
            {
                "projects": [{"id": 1, "code": "JAPP", "name": "Json App"}],
                "stages": [{"id": 1, "project_id": 1, "code": "P2", "name": "Phase 2"}],
                "testCases": [
                    {
                        "id": 1,
                        "project_id": 1,
                        "stage_id": 1,
                        "tc_key": "TC-JAPP-001",
                        "title": "Blocked device test",
                        "suite": "sync",
                        "target_device": "android",
                        "priority": "P1",
                        "steps_text": "1. pair",
                        "expected": "paired",
                        "review_status": "APPROVED",
                        "author_name": "qa2",
                        "reviewer_name": "lead2",
                    }
                ],
                "reviews": [],
                "runs": [
                    {
                        "id": 20,
                        "project_id": 1,
                        "stage_id": 1,
                        "name": "Android Run",
                        "env_label": "android-14",
                        "created_by": "qa2",
                    }
                ],
                "results": [
                    {
                        "id": 200,
                        "run_id": 20,
                        "tc_id": 1,
                        "tc_key": "TC-JAPP-001",
                        "status": "BLOCKED",
                        "actual_device": "pixel-8",
                        "executor_name": "qa2",
                    }
                ],
            }
        ),
        encoding="utf-8",
    )

    trk_json.write_text(
        json.dumps(
            {
                "projects": [{"id": 1, "code": "JAPP", "name": "Json App"}],
                "stages": [{"id": 1, "project_id": 1, "code": "P2", "name": "Phase 2"}],
                "issues": [
                    {
                        "id": 1,
                        "project_id": 1,
                        "stage_id": 1,
                        "issue_key": "JAPP-1",
                        "title": "Reconnect backoff",
                        "severity": "P1",
                        "area": "sync",
                        "status": "DEV_DONE",
                        "reporter_id": "qa2",
                        "assignee_id": "dev2",
                        "commit_sha": "deadbeef",
                        "dev_evidence": "implemented exponential backoff",
                    }
                ],
                "audit_log": [],
            }
        ),
        encoding="utf-8",
    )
    return doc_json, tc_json, trk_json


def run_migrator(args: list[str]) -> dict:
    proc = subprocess.run(
        [sys.executable, str(SCRIPT_PATH), *args],
        capture_output=True,
        text=True,
        check=True,
    )
    return json.loads(proc.stdout)


def count_jsonl_lines(data_dir: Path) -> int:
    total = 0
    for path in data_dir.rglob("*.jsonl"):
        total += len(path.read_text(encoding="utf-8").splitlines())
    return total


def main() -> int:
    dao_bin = os.environ.get("DAO_CODE_BIN") or (sys.argv[1] if len(sys.argv) > 1 else None)
    with tempfile.TemporaryDirectory(prefix="dc_mig_test_") as tmp:
        root = Path(tmp)
        sql_dir = root / "sql_src"
        json_dir = root / "json_src"
        sql_dir.mkdir()
        json_dir.mkdir()

        doc_db, tc_db, trk_db = build_sqlite_fixtures(sql_dir)
        doc_js, tc_js, trk_js = build_json_fallback_fixtures(json_dir)

        data_dir = root / "target_data"
        bin_args = ["--dao-code-bin", dao_bin] if dao_bin else []

        # 1. Dry-run must not create data_dir
        dry = run_migrator(
            [
                *bin_args,
                "--data-dir",
                str(data_dir),
                "--default-project",
                "DEMO",
                "--doc-review",
                str(doc_db),
                "--testcases",
                str(tc_db),
                "--tracker",
                str(trk_db),
                "--dry-run",
            ]
        )
        assert dry["ok"] is True
        assert dry["summary"]["dry_run"] is True
        assert not data_dir.exists(), "dry-run must not create target data_dir"
        assert dry["summary"]["docs"]["imported"] == 1
        assert dry["summary"]["cases"]["imported"] == 3
        assert dry["summary"]["issues"]["imported"] == 4

        # 2. First SQLite import
        first = run_migrator(
            [
                *bin_args,
                "--data-dir",
                str(data_dir),
                "--default-project",
                "DEMO",
                "--doc-review",
                str(doc_db),
                "--testcases",
                str(tc_db),
                "--tracker",
                str(trk_db),
            ]
        )
        assert first["ok"] is True
        s1 = first["summary"]
        assert s1["docs"]["imported"] == 1
        assert s1["threads"]["imported"] == 1
        assert s1["replies"]["imported"] == 1
        assert s1["archives"]["imported"] == 1
        assert s1["cases"]["imported"] == 3
        assert s1["runs"]["imported"] == 1
        assert s1["results"]["imported"] == 1
        assert s1["issues"]["imported"] == 4
        lines_after_first = count_jsonl_lines(data_dir)
        assert lines_after_first > 0

        # 3. Second SQLite import must be 100% idempotent (0 new writes)
        second = run_migrator(
            [
                *bin_args,
                "--data-dir",
                str(data_dir),
                "--default-project",
                "DEMO",
                "--doc-review",
                str(doc_db),
                "--testcases",
                str(tc_db),
                "--tracker",
                str(trk_db),
            ]
        )
        s2 = second["summary"]
        for bucket in ("projects", "stages", "docs", "threads", "archives", "cases", "runs", "results", "issues"):
            assert s2[bucket]["imported"] == 0, f"expected 0 imported for {bucket}, got {s2[bucket]}"
        assert count_jsonl_lines(data_dir) == lines_after_first, "second run must not append JSONL"

        # 4. JSON fallback import + idempotent rerun
        j1 = run_migrator(
            [
                *bin_args,
                "--data-dir",
                str(data_dir),
                "--default-project",
                "JAPP",
                "--doc-review",
                str(doc_js),
                "--testcases",
                str(tc_js),
                "--tracker",
                str(trk_js),
            ]
        )
        js1 = j1["summary"]
        assert js1["docs"]["imported"] == 1
        assert js1["threads"]["imported"] == 1
        assert js1["cases"]["imported"] == 1
        assert js1["runs"]["imported"] == 1
        assert js1["issues"]["imported"] == 1
        lines_after_json = count_jsonl_lines(data_dir)

        j2 = run_migrator(
            [
                *bin_args,
                "--data-dir",
                str(data_dir),
                "--default-project",
                "JAPP",
                "--doc-review",
                str(doc_js),
                "--testcases",
                str(tc_js),
                "--tracker",
                str(trk_js),
            ]
        )
        js2 = j2["summary"]
        for bucket in ("projects", "stages", "docs", "threads", "cases", "runs", "issues"):
            assert js2[bucket]["imported"] == 0, f"json rerun imported non-zero for {bucket}"
        assert count_jsonl_lines(data_dir) == lines_after_json

        # 5. Verify imported state via dao-code bootstrap
        bin_path = dao_bin or str(Path(__file__).resolve().parent.parent / "build-dbg" / "dao-code")
        boot_proc = subprocess.run(
            [bin_path, "--data-dir", str(data_dir), "scope", "bootstrap", "project_code=DEMO", "stage_id=P1"],
            capture_output=True,
            text=True,
            check=True,
        )
        boot = json.loads(boot_proc.stdout)
        assert len(boot["projects"]) == 2
        assert len(boot["docs"]) == 1
        assert len(boot["cases"]) == 3
        assert len(boot["runs"]) == 1
        assert len(boot["issues"]) == 4
        case_status = {c["tc_key"]: c["status"] for c in boot["cases"]}
        assert case_status["TC-DEMO-P1-003"] == "REJECTED"
        issue_keys = {i["issue_key"] for i in boot["issues"]}
        assert {"DEMO-1", "DEMO-2", "DEMO-3", "DEMO-4"}.issubset(issue_keys)

    print("test_migrate_legacy: ALL PASSED (SQLite + JSON fallback + dry-run + idempotent rerun)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
