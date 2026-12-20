#!/usr/bin/env python3
"""Idempotent migration tool from legacy review/testcase/tracker databases to dao-code.

Supports both SQLite (.db) and JSON fallback (.db.json / .json) legacy stores using
only the Python 3 standard library. Legacy source files are always opened read-only.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any


SQLITE_MAGIC = b"SQLite format 3\x00"
HEX_COMMIT_RE = re.compile(r"^[0-9a-fA-F]{7,40}$")
VALID_PRIORITIES = {"P0", "P1", "P2", "P3"}
VALID_DOC_TYPES = {"SOW", "PRD", "HLD", "LLD", "OTHER"}
VALID_RES_STATUSES = {"PENDING", "PASS", "FAIL", "BLOCKED", "SKIP"}


def sanitize_scope_id(raw: Any, fallback: str) -> str:
    text = str(raw or "").strip()
    cleaned = re.sub(r"[^A-Za-z0-9_-]+", "_", text).strip("_")
    if not cleaned:
        cleaned = fallback
    return cleaned[:48]


def sanitize_entity_id(raw: Any, prefix: str) -> str:
    text = str(raw or "").strip()
    cleaned = re.sub(r"[^A-Za-z0-9_.-]+", "_", text)
    while ".." in cleaned:
        cleaned = cleaned.replace("..", "_")
    cleaned = cleaned.lstrip(".")
    if not cleaned:
        digest = hashlib.sha256(text.encode("utf-8", errors="replace")).hexdigest()[:12]
        cleaned = f"{prefix}-{digest}"
    return cleaned[:64]


def sanitize_rel_path(raw: Any) -> str:
    text = str(raw or "").strip().replace("\\", "/")
    parts = [p for p in text.split("/") if p and p not in (".", "..")]
    if not parts:
        return "docx/migrated.md"
    return "/".join(parts)[:256]


def is_sqlite_file(path: Path) -> bool:
    if not path.is_file():
        return False
    try:
        with path.open("rb") as fh:
            return fh.read(16) == SQLITE_MAGIC
    except OSError:
        return False


def _safe_int(val: Any, default: int = 0) -> int:
    if val is None or isinstance(val, bool):
        return default
    try:
        return int(val)
    except (TypeError, ValueError):
        return default


def read_sqlite_tables(path: Path, tables: list[str]) -> dict[str, list[dict[str, Any]]]:
    uri = f"{path.resolve().as_uri()}?mode=ro"
    conn = sqlite3.connect(uri, uri=True)
    conn.row_factory = sqlite3.Row
    result: dict[str, list[dict[str, Any]]] = {}
    try:
        cur = conn.cursor()
        existing = {
            row[0]
            for row in cur.execute(
                "SELECT name FROM sqlite_master WHERE type='table'"
            ).fetchall()
        }
        for tbl in tables:
            if tbl in existing:
                safe_tbl = tbl.replace('"', '""')
                rows = cur.execute(f'SELECT * FROM "{safe_tbl}"').fetchall()
                result[tbl] = [dict(r) for r in rows]
            else:
                result[tbl] = []
    finally:
        conn.close()
    return result


def read_json_file(path: Path) -> dict[str, Any]:
    with path.open("r", encoding="utf-8") as fh:
        data = json.load(fh)
    return data if isinstance(data, dict) else {}


def load_doc_review_source(path: Path) -> dict[str, list[dict[str, Any]]]:
    tables = [
        "project_stages",
        "doc_registry",
        "anchors",
        "threads",
        "replies",
        "doc_archives",
    ]
    if is_sqlite_file(path):
        data = read_sqlite_tables(path, tables)
        data["stages"] = data.pop("project_stages")
        return data
    raw = read_json_file(path)
    return {
        "stages": list(raw.get("stages") or raw.get("project_stages") or []),
        "doc_registry": list(raw.get("doc_registry") or []),
        "anchors": list(raw.get("anchors") or []),
        "threads": list(raw.get("threads") or []),
        "replies": list(raw.get("replies") or []),
        "doc_archives": list(raw.get("doc_archives") or []),
    }


def load_testcases_source(path: Path) -> dict[str, list[dict[str, Any]]]:
    tables = [
        "projects",
        "project_stages",
        "test_cases",
        "tc_reviews",
        "test_runs",
        "test_results",
    ]
    if is_sqlite_file(path):
        data = read_sqlite_tables(path, tables)
        return {
            "projects": data["projects"],
            "stages": data["project_stages"],
            "test_cases": data["test_cases"],
            "reviews": data["tc_reviews"],
            "runs": data["test_runs"],
            "results": data["test_results"],
        }
    raw = read_json_file(path)
    return {
        "projects": list(raw.get("projects") or []),
        "stages": list(raw.get("stages") or raw.get("project_stages") or []),
        "test_cases": list(raw.get("testCases") or raw.get("test_cases") or []),
        "reviews": list(raw.get("reviews") or raw.get("tc_reviews") or []),
        "runs": list(raw.get("runs") or raw.get("test_runs") or []),
        "results": list(raw.get("results") or raw.get("test_results") or []),
    }


def load_tracker_source(path: Path) -> dict[str, list[dict[str, Any]]]:
    tables = ["projects", "project_stages", "issues", "audit_log"]
    if is_sqlite_file(path):
        data = read_sqlite_tables(path, tables)
        return {
            "projects": data["projects"],
            "stages": data["project_stages"],
            "issues": data["issues"],
            "audit_log": data["audit_log"],
        }
    raw = read_json_file(path)
    return {
        "projects": list(raw.get("projects") or []),
        "stages": list(raw.get("stages") or raw.get("project_stages") or []),
        "issues": list(raw.get("issues") or []),
        "audit_log": list(raw.get("audit_log") or []),
    }


class DaoCodeCli:
    """Thin wrapper over the dao-code CLI executable."""

    def __init__(self, binary: str, data_dir: Path, dry_run: bool) -> None:
        self.binary = binary
        self.data_dir = data_dir
        self.dry_run = dry_run

    def call(
        self,
        mod: str,
        subcmd: str,
        args: dict[str, Any],
        actor: str = "migrator",
        allow_fail: bool = False,
    ) -> tuple[bool, dict[str, Any]]:
        cmd = [
            self.binary,
            "--data-dir",
            str(self.data_dir),
            "--actor",
            actor or "migrator",
            "--json",
            mod,
            subcmd,
            "--args",
            json.dumps(args, ensure_ascii=False),
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=False)
        out_text = (proc.stdout or "").strip()
        parsed: dict[str, Any] = {}
        if out_text:
            try:
                parsed = json.loads(out_text)
            except json.JSONDecodeError:
                parsed = {"raw": out_text}
        if proc.returncode == 0:
            return True, parsed
        if allow_fail:
            return False, parsed
        raise RuntimeError(
            f"dao-code {mod} {subcmd} failed (rc={proc.returncode}): {out_text or proc.stderr}"
        )


class LegacyMigrator:
    """Coordinates idempotent migration across doc-review, testcases and tracker."""

    def __init__(
        self,
        cli: DaoCodeCli,
        default_project: str,
        repo_root: str,
        dry_run: bool,
    ) -> None:
        self.cli = cli
        self.default_project = sanitize_scope_id(default_project, "PROJ")
        self.repo_root = repo_root or "."
        self.dry_run = dry_run
        self.projects: set[str] = set()
        self.stages: set[tuple[str, str]] = set()
        self.docs_by_id: dict[tuple[str, str], set[str]] = {}
        self.docs_by_rel: dict[tuple[str, str], dict[str, str]] = {}
        self.threads_by_id: dict[tuple[str, str], set[str]] = {}
        self.cases_by_key: dict[tuple[str, str], dict[str, str]] = {}
        self.runs_by_id: dict[tuple[str, str], set[str]] = {}
        self.issues_by_key: dict[tuple[str, str], set[str]] = {}
        self.stats: dict[str, Any] = {
            "dry_run": dry_run,
            "data_dir": str(cli.data_dir),
            "projects": {"imported": 0, "skipped": 0},
            "stages": {"imported": 0, "skipped": 0},
            "docs": {"imported": 0, "skipped": 0},
            "threads": {"imported": 0, "skipped": 0},
            "replies": {"imported": 0, "skipped": 0},
            "archives": {"imported": 0, "skipped": 0},
            "cases": {"imported": 0, "skipped": 0},
            "runs": {"imported": 0, "skipped": 0},
            "results": {"imported": 0, "skipped": 0},
            "issues": {"imported": 0, "skipped": 0},
            "warnings": [],
        }

    def preload_existing(self) -> None:
        if not self.cli.data_dir.exists():
            return
        ok, boot = self.cli.call("scope", "bootstrap", {}, allow_fail=True)
        if not ok:
            return
        for proj in boot.get("projects") or []:
            pcode = str(proj.get("project_code") or "")
            if not pcode:
                continue
            self.projects.add(pcode)
            for st in proj.get("stages") or []:
                sid = str(st.get("stage_id") or "")
                if not sid:
                    continue
                self.stages.add((pcode, sid))
                self._preload_stage(pcode, sid)

    def _preload_stage(self, pcode: str, sid: str) -> None:
        key = (pcode, sid)
        self.docs_by_id.setdefault(key, set())
        self.docs_by_rel.setdefault(key, {})
        self.threads_by_id.setdefault(key, set())
        self.cases_by_key.setdefault(key, {})
        self.runs_by_id.setdefault(key, set())
        self.issues_by_key.setdefault(key, set())

        ok, dresp = self.cli.call(
            "doc", "list", {"project_code": pcode, "stage_id": sid}, allow_fail=True
        )
        if ok:
            for doc in dresp.get("docs") or []:
                did = str(doc.get("doc_id") or "")
                rel = str(doc.get("rel_path") or "")
                if did:
                    self.docs_by_id[key].add(did)
                if rel and did:
                    self.docs_by_rel[key][rel] = did

        ok, tresp = self.cli.call(
            "doc", "thread_list", {"project_code": pcode, "stage_id": sid}, allow_fail=True
        )
        if ok:
            for thr in tresp.get("threads") or []:
                tid = str(thr.get("thread_id") or "")
                if tid:
                    self.threads_by_id[key].add(tid)

        ok, cresp = self.cli.call(
            "tc", "list", {"project_code": pcode, "stage_id": sid}, allow_fail=True
        )
        if ok:
            for tc in cresp.get("cases") or []:
                tkey = str(tc.get("tc_key") or "")
                if tkey:
                    self.cases_by_key[key][tkey] = str(tc.get("status") or "DRAFT")

        ok, rresp = self.cli.call(
            "tc", "run_list", {"project_code": pcode, "stage_id": sid}, allow_fail=True
        )
        if ok:
            for run in rresp.get("runs") or []:
                rid = str(run.get("run_id") or "")
                if rid:
                    self.runs_by_id[key].add(rid)

        ok, iresp = self.cli.call(
            "tracker", "list", {"project_code": pcode, "stage_id": sid}, allow_fail=True
        )
        if ok:
            for iss in iresp.get("issues") or []:
                ikey = str(iss.get("issue_key") or "")
                if ikey:
                    self.issues_by_key[key].add(ikey)

    def ensure_project(self, code: str, name: str, repo_root: str = "") -> str:
        pcode = sanitize_scope_id(code, self.default_project)
        if pcode in self.projects:
            self.stats["projects"]["skipped"] += 1
            return pcode
        self.projects.add(pcode)
        self.stats["projects"]["imported"] += 1
        if not self.dry_run:
            self.cli.call(
                "scope",
                "project_create",
                {
                    "project_code": pcode,
                    "name": (name or pcode).strip()[:120] or pcode,
                    "repo_root": (repo_root or self.repo_root).strip(),
                },
            )
        return pcode

    def ensure_stage(self, pcode: str, stage_code: str, title: str) -> str:
        sid = sanitize_scope_id(stage_code, "P1")
        key = (pcode, sid)
        if key in self.stages:
            self.stats["stages"]["skipped"] += 1
            return sid
        self.stages.add(key)
        self.docs_by_id.setdefault(key, set())
        self.docs_by_rel.setdefault(key, {})
        self.threads_by_id.setdefault(key, set())
        self.cases_by_key.setdefault(key, {})
        self.runs_by_id.setdefault(key, set())
        self.issues_by_key.setdefault(key, set())
        self.stats["stages"]["imported"] += 1
        if not self.dry_run:
            self.cli.call(
                "scope",
                "stage_create",
                {
                    "project_code": pcode,
                    "stage_id": sid,
                    "title": (title or sid).strip()[:120] or sid,
                },
            )
        return sid

    def migrate_doc_review(self, path: Path) -> None:
        src = load_doc_review_source(path)
        pcode = self.ensure_project(self.default_project, self.default_project, self.repo_root)
        for st in src["stages"]:
            self.ensure_stage(pcode, str(st.get("code") or "P1"), str(st.get("name") or "P1"))
        self.ensure_stage(pcode, "P1", "Phase 1")

        anchor_by_id = {str(a.get("anchor_id") or ""): a for a in src["anchors"]}
        replies_by_thr: dict[str, list[dict[str, Any]]] = {}
        for rep in src["replies"]:
            replies_by_thr.setdefault(str(rep.get("thread_id") or ""), []).append(rep)

        doc_stage_map: dict[str, tuple[str, str]] = {}
        doc_life_target: dict[tuple[str, str], str] = {}
        for doc in src["doc_registry"]:
            sid = self.ensure_stage(
                pcode,
                str(doc.get("stage_code") or "P1"),
                str(doc.get("stage_code") or "P1"),
            )
            key = (pcode, sid)
            rel = sanitize_rel_path(doc.get("doc_rel_path") or doc.get("rel_path"))
            did = sanitize_entity_id(doc.get("doc_id") or rel, "DOC")
            doc_stage_map[rel] = (sid, did)
            if did in self.docs_by_id[key] or rel in self.docs_by_rel[key]:
                existing_id = self.docs_by_rel[key].get(rel, did)
                doc_stage_map[rel] = (sid, existing_id)
                self.stats["docs"]["skipped"] += 1
                continue
            dtype = str(doc.get("doc_type") or "OTHER").upper()
            if dtype not in VALID_DOC_TYPES:
                dtype = "OTHER"
            title = str(doc.get("title") or Path(rel).stem or did).strip()[:160]
            self.docs_by_id[key].add(did)
            self.docs_by_rel[key][rel] = did
            self.stats["docs"]["imported"] += 1
            if not self.dry_run:
                self.cli.call(
                    "doc",
                    "register",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "doc_id": did,
                        "doc_type": dtype,
                        "rel_path": rel,
                        "title": title,
                    },
                )
            life = str(doc.get("lifecycle_status") or "DRAFT").upper()
            if life in ("IN_REVIEW", "APPROVED", "ARCHIVED"):
                doc_life_target[(sid, did)] = life

        for thr in src["threads"]:
            rel = sanitize_rel_path(thr.get("doc_rel_path"))
            sid, did = doc_stage_map.get(rel, ("P1", ""))
            key = (pcode, sid)
            if not did:
                did = self.docs_by_rel[key].get(rel, "")
            if not did:
                did = sanitize_entity_id(rel, "DOC")
                self.docs_by_id[key].add(did)
                self.docs_by_rel[key][rel] = did
                doc_stage_map[rel] = (sid, did)
                self.stats["docs"]["imported"] += 1
                if not self.dry_run:
                    self.cli.call(
                        "doc",
                        "register",
                        {
                            "project_code": pcode,
                            "stage_id": sid,
                            "doc_id": did,
                            "doc_type": "OTHER",
                            "rel_path": rel,
                            "title": Path(rel).stem or did,
                        },
                    )
            tid = sanitize_entity_id(thr.get("thread_id"), "THR")
            if tid in self.threads_by_id[key]:
                self.stats["threads"]["skipped"] += 1
                continue
            anc = anchor_by_id.get(str(thr.get("anchor_id") or ""), {})
            line_start = max(1, _safe_int(anc.get("line_start"), 1))
            line_end = max(line_start, _safe_int(anc.get("line_end"), line_start))
            quote = str(anc.get("quote") or "(migrated anchor)").strip() or "(migrated anchor)"
            comment = str(thr.get("body") or "(migrated comment)").strip() or "(migrated comment)"
            actor = str(thr.get("author_name") or "migrator").strip() or "migrator"
            self.threads_by_id[key].add(tid)
            self.stats["threads"]["imported"] += 1
            if not self.dry_run:
                self.cli.call(
                    "doc",
                    "thread_open",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "doc_id": did,
                        "thread_id": tid,
                        "quote": quote,
                        "prefix": str(anc.get("prefix") or ""),
                        "suffix": str(anc.get("suffix") or ""),
                        "occurrence_index": max(0, _safe_int(anc.get("occurrence_index"), 0)),
                        "doc_hash": str(anc.get("doc_hash") or ""),
                        "line_start": line_start,
                        "line_end": line_end,
                        "comment": comment,
                    },
                    actor=actor,
                )
            for rep in replies_by_thr.get(str(thr.get("thread_id") or ""), []):
                rbody = str(rep.get("body") or "").strip()
                if not rbody:
                    continue
                self.stats["replies"]["imported"] += 1
                if not self.dry_run:
                    self.cli.call(
                        "doc",
                        "thread_reply",
                        {
                            "project_code": pcode,
                            "stage_id": sid,
                            "thread_id": tid,
                            "comment": rbody,
                        },
                        actor=str(rep.get("author_name") or "migrator"),
                    )
            tstatus = str(thr.get("status") or "OPEN").upper()
            if tstatus in ("RESOLVED", "VERIFIED") and not self.dry_run:
                self.cli.call(
                    "doc",
                    "thread_status",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "thread_id": tid,
                        "status": tstatus,
                    },
                    actor=actor,
                )

        if not self.dry_run:
            for (sid, did), life in doc_life_target.items():
                self.cli.call(
                    "doc",
                    "lifecycle",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "doc_id": did,
                        "lifecycle": "IN_REVIEW",
                    },
                    allow_fail=True,
                )
                if life in ("APPROVED", "ARCHIVED"):
                    self.cli.call(
                        "doc",
                        "lifecycle",
                        {
                            "project_code": pcode,
                            "stage_id": sid,
                            "doc_id": did,
                            "lifecycle": "APPROVED",
                        },
                        allow_fail=True,
                    )

        for arc in src["doc_archives"]:
            rel = sanitize_rel_path(arc.get("doc_rel_path"))
            sid, did = doc_stage_map.get(rel, (str(arc.get("stage_code") or "P1"), ""))
            sid = sanitize_scope_id(sid, "P1")
            if not did:
                did = sanitize_entity_id(arc.get("doc_id") or rel, "DOC")
            snap = str(arc.get("snapshot_text") or "")
            if not snap:
                self.stats["archives"]["skipped"] += 1
                continue
            if self.dry_run:
                self.stats["archives"]["imported"] += 1
                continue
            ok_ex, ex_arcs = self.cli.call(
                "doc",
                "archives",
                {"project_code": pcode, "stage_id": sid, "doc_id": did},
                allow_fail=True,
            )
            if ok_ex and len(ex_arcs.get("archives") or []) > 0:
                self.stats["archives"]["skipped"] += 1
                continue
            with tempfile.NamedTemporaryFile(
                mode="w", encoding="utf-8", suffix=".md", delete=False
            ) as tmpf:
                tmpf.write(snap)
                tmp_path = tmpf.name
            try:
                ok_a, _ = self.cli.call(
                    "doc",
                    "archive",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "doc_id": did,
                        "source_path": tmp_path,
                        "note": str(arc.get("note") or ""),
                    },
                    actor=str(arc.get("archived_by") or "migrator"),
                    allow_fail=True,
                )
                if ok_a:
                    self.stats["archives"]["imported"] += 1
                else:
                    self.stats["archives"]["skipped"] += 1
                    self.stats["warnings"].append(
                        f"archive skipped for {did}: doc not APPROVED or has OPEN threads"
                    )
            finally:
                try:
                    os.unlink(tmp_path)
                except OSError:
                    pass

    def _write_evidence_file(self, run_id: str, tc_key: str, text: str) -> str:
        ev_dir = self.cli.data_dir / "migrated-evidence"
        ev_dir.mkdir(parents=True, exist_ok=True)
        fname = sanitize_entity_id(f"ev-{run_id}-{tc_key}.txt", "EV")
        fpath = ev_dir / fname
        if not fpath.exists():
            fpath.write_text(text or "migrated evidence\n", encoding="utf-8")
        return str(fpath)

    def migrate_testcases(self, path: Path) -> None:
        src = load_testcases_source(path)
        proj_by_id: dict[Any, str] = {}
        for proj in src["projects"]:
            pcode = self.ensure_project(
                str(proj.get("code") or self.default_project),
                str(proj.get("name") or proj.get("code") or self.default_project),
                self.repo_root,
            )
            proj_by_id[proj.get("id")] = pcode
        if not proj_by_id:
            proj_by_id[1] = self.ensure_project(
                self.default_project, self.default_project, self.repo_root
            )

        stage_by_id: dict[Any, tuple[str, str]] = {}
        for st in src["stages"]:
            pcode = proj_by_id.get(st.get("project_id"), next(iter(proj_by_id.values())))
            sid = self.ensure_stage(pcode, str(st.get("code") or "P1"), str(st.get("name") or "P1"))
            stage_by_id[st.get("id")] = (pcode, sid)

        reviews_by_tc: dict[Any, list[dict[str, Any]]] = {}
        for rev in src["reviews"]:
            reviews_by_tc.setdefault(rev.get("tc_id"), []).append(rev)

        for tc in src["test_cases"]:
            pcode, sid = stage_by_id.get(
                tc.get("stage_id"),
                (proj_by_id.get(tc.get("project_id"), next(iter(proj_by_id.values()))), "P1"),
            )
            self.ensure_stage(pcode, sid, sid)
            key = (pcode, sid)
            tkey = sanitize_entity_id(tc.get("tc_key"), "TC")
            if tkey in self.cases_by_key[key]:
                self.stats["cases"]["skipped"] += 1
                continue
            prio = str(tc.get("priority") or "P1").upper()
            if prio not in VALID_PRIORITIES:
                prio = "P1"
            steps = str(tc.get("steps_text") or tc.get("steps") or "1. Execute").strip() or "1. Execute"
            expected = str(tc.get("expected") or "Expected result").strip() or "Expected result"
            title = str(tc.get("title") or tkey).strip() or tkey
            author = str(tc.get("author_name") or "migrator").strip() or "migrator"
            target_status = str(tc.get("review_status") or tc.get("status") or "DRAFT").upper()
            self.cases_by_key[key][tkey] = target_status
            self.stats["cases"]["imported"] += 1
            if not self.dry_run:
                self.cli.call(
                    "tc",
                    "create",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "tc_key": tkey,
                        "title": title,
                        "suite": str(tc.get("suite") or "general"),
                        "target_device": str(tc.get("target_device") or "cross-device"),
                        "priority": prio,
                        "author_name": author,
                        "reviewer_name": str(tc.get("reviewer_name") or ""),
                        "linked_doc_id": str(tc.get("linked_doc_id") or ""),
                        "preconditions": str(tc.get("preconditions") or ""),
                        "steps": steps,
                        "expected": expected,
                    },
                    actor=author,
                )
                reviewer = str(tc.get("reviewer_name") or "reviewer")
                if target_status == "IN_REVIEW":
                    self.cli.call(
                        "tc",
                        "review",
                        {"project_code": pcode, "stage_id": sid, "tc_key": tkey, "status": "IN_REVIEW"},
                        actor=author,
                    )
                elif target_status == "APPROVED":
                    self.cli.call(
                        "tc",
                        "review",
                        {"project_code": pcode, "stage_id": sid, "tc_key": tkey, "status": "IN_REVIEW"},
                        actor=author,
                    )
                    self.cli.call(
                        "tc",
                        "review",
                        {
                            "project_code": pcode,
                            "stage_id": sid,
                            "tc_key": tkey,
                            "status": "APPROVED",
                            "reviewer_name": reviewer,
                        },
                        actor=reviewer,
                    )
                elif target_status == "REJECTED":
                    rej_note = ""
                    for rev in reversed(reviews_by_tc.get(tc.get("id"), [])):
                        if str(rev.get("decision") or "").upper() in ("REJECT", "REJECTED"):
                            rej_note = str(rev.get("comment") or "").strip()
                            if rej_note:
                                break
                    self.cli.call(
                        "tc",
                        "review",
                        {"project_code": pcode, "stage_id": sid, "tc_key": tkey, "status": "IN_REVIEW"},
                        actor=author,
                    )
                    self.cli.call(
                        "tc",
                        "review",
                        {
                            "project_code": pcode,
                            "stage_id": sid,
                            "tc_key": tkey,
                            "status": "REJECTED",
                            "review_note": rej_note or "migrated rejected",
                            "reviewer_name": reviewer,
                        },
                        actor=reviewer,
                    )
                elif target_status == "DEPRECATED":
                    self.cli.call(
                        "tc",
                        "review",
                        {"project_code": pcode, "stage_id": sid, "tc_key": tkey, "status": "DEPRECATED"},
                        actor=reviewer,
                    )
                for rev in reviews_by_tc.get(tc.get("id"), []):
                    if str(rev.get("decision") or "").upper() == "COMMENT":
                        cm = str(rev.get("comment") or "").strip()
                        if cm:
                            self.cli.call(
                                "tc",
                                "review",
                                {
                                    "project_code": pcode,
                                    "stage_id": sid,
                                    "tc_key": tkey,
                                    "status": "COMMENT",
                                    "review_note": cm,
                                },
                                actor=str(rev.get("actor_name") or "reviewer"),
                            )

        results_by_run: dict[Any, list[dict[str, Any]]] = {}
        for res in src["results"]:
            results_by_run.setdefault(res.get("run_id"), []).append(res)

        for run in src["runs"]:
            pcode, sid = stage_by_id.get(
                run.get("stage_id"),
                (proj_by_id.get(run.get("project_id"), next(iter(proj_by_id.values()))), "P1"),
            )
            self.ensure_stage(pcode, sid, sid)
            key = (pcode, sid)
            rid = sanitize_entity_id(f"RUN-LEG-{run.get('id')}", "RUN")
            run_results = results_by_run.get(run.get("id"), [])
            if rid in self.runs_by_id[key]:
                self.stats["runs"]["skipped"] += 1
                self.stats["results"]["skipped"] += len(run_results)
                continue
            approved_keys = []
            for res in run_results:
                tk = sanitize_entity_id(res.get("tc_key"), "TC")
                if self.cases_by_key[key].get(tk) == "APPROVED" and tk not in approved_keys:
                    approved_keys.append(tk)
            if not approved_keys:
                self.stats["runs"]["skipped"] += 1
                self.stats["warnings"].append(f"run {rid} skipped: no APPROVED cases")
                continue
            self.runs_by_id[key].add(rid)
            self.stats["runs"]["imported"] += 1
            if not self.dry_run:
                self.cli.call(
                    "tc",
                    "run_create",
                    {
                        "project_code": pcode,
                        "stage_id": sid,
                        "run_id": rid,
                        "title": str(run.get("name") or rid).strip() or rid,
                        "env_label": str(run.get("env_label") or ""),
                        "tc_keys": approved_keys,
                    },
                    actor=str(run.get("created_by") or "migrator"),
                )
            for res in run_results:
                tk = sanitize_entity_id(res.get("tc_key"), "TC")
                if tk not in approved_keys:
                    self.stats["results"]["skipped"] += 1
                    continue
                rst = str(res.get("status") or "PENDING").upper()
                if rst not in VALID_RES_STATUSES:
                    rst = "PENDING"
                if rst == "PENDING":
                    self.stats["results"]["imported"] += 1
                    continue
                self.stats["results"]["imported"] += 1
                if self.dry_run:
                    continue
                ev_text = str(res.get("evidence") or "").strip() or f"migrated {rst} result"
                payload: dict[str, Any] = {
                    "project_code": pcode,
                    "stage_id": sid,
                    "run_id": rid,
                    "tc_key": tk,
                    "status": rst,
                    "evidence_summary": ev_text[:1000],
                    "actual_device": str(res.get("actual_device") or ""),
                }
                if rst in ("PASS", "FAIL"):
                    ev_file = (
                        ev_text
                        if os.path.isfile(ev_text)
                        else self._write_evidence_file(rid, tk, ev_text)
                    )
                    payload["evidence_paths"] = [ev_file]
                if rst == "FAIL":
                    linked = str(res.get("linked_issue_key") or "").strip()
                    if linked and linked in self.issues_by_key.get(key, set()):
                        payload["linked_issue_key"] = linked
                    else:
                        payload["auto_file_issue"] = True
                self.cli.call(
                    "tc",
                    "result_set",
                    payload,
                    actor=str(res.get("executor_name") or "migrator"),
                )

    def migrate_tracker(self, path: Path) -> None:
        src = load_tracker_source(path)
        proj_by_id: dict[Any, str] = {}
        for proj in src["projects"]:
            pcode = self.ensure_project(
                str(proj.get("code") or self.default_project),
                str(proj.get("name") or proj.get("code") or self.default_project),
                str(proj.get("repo_path") or self.repo_root),
            )
            proj_by_id[proj.get("id")] = pcode
        if not proj_by_id:
            proj_by_id[1] = self.ensure_project(
                self.default_project, self.default_project, self.repo_root
            )

        stage_by_id: dict[Any, tuple[str, str]] = {}
        for st in src["stages"]:
            pcode = proj_by_id.get(st.get("project_id"), next(iter(proj_by_id.values())))
            sid = self.ensure_stage(pcode, str(st.get("code") or "P1"), str(st.get("name") or "P1"))
            stage_by_id[st.get("id")] = (pcode, sid)

        ordered_issues = sorted(
            src["issues"],
            key=lambda item: (
                0 if str(item.get("status") or "").upper() in ("CLOSED", "WONTFIX") else 1
            ),
        )
        for iss in ordered_issues:
            pcode, sid = stage_by_id.get(
                iss.get("stage_id"),
                (proj_by_id.get(iss.get("project_id"), next(iter(proj_by_id.values()))), "P1"),
            )
            self.ensure_stage(pcode, sid, sid)
            key = (pcode, sid)
            ikey = sanitize_entity_id(iss.get("issue_key"), "ISS")
            if ikey in self.issues_by_key[key]:
                self.stats["issues"]["skipped"] += 1
                continue

            raw_att = iss.get("attachments")
            if raw_att is None and isinstance(iss.get("attachments_json"), str):
                try:
                    raw_att = json.loads(iss["attachments_json"])
                except json.JSONDecodeError:
                    raw_att = []
            attachments: list[str] = []
            if isinstance(raw_att, list):
                for item in raw_att:
                    if isinstance(item, str) and item.strip():
                        attachments.append(item.strip()[:256])
                    elif isinstance(item, dict) and str(item.get("url") or "").strip():
                        attachments.append(str(item["url"]).strip()[:256])

            self.issues_by_key[key].add(ikey)
            self.stats["issues"]["imported"] += 1
            if self.dry_run:
                continue

            reporter = str(iss.get("reporter_id") or "migrator").strip() or "migrator"
            title = str(iss.get("title") or ikey).strip() or ikey
            payload = {
                "project_code": pcode,
                "stage_id": sid,
                "issue_key": ikey,
                "title": title,
                "severity": str(iss.get("severity") or "P1"),
                "area": str(iss.get("area") or "general"),
                "description": str(iss.get("description") or ""),
                "assignee_id": str(iss.get("assignee_id") or ""),
                "linked_tc_key": str(iss.get("linked_tc_key") or ""),
                "linked_doc_id": str(iss.get("linked_doc_id") or ""),
                "attachments": attachments,
            }
            ok_c, resp_c = self.cli.call(
                "tracker", "create", payload, actor=reporter, allow_fail=True
            )
            if not ok_c and resp_c.get("code") == "conflict":
                payload["title"] = f"{title} [{ikey}]"
                self.stats["warnings"].append(
                    f"issue {ikey} title disambiguated to preserve duplicate-title legacy record"
                )
                self.cli.call("tracker", "create", payload, actor=reporter)
            elif not ok_c:
                raise RuntimeError(f"dao-code tracker create failed for {ikey}: {resp_c}")
            self._advance_issue_status(pcode, sid, ikey, iss)

    def _advance_issue_status(
        self, pcode: str, sid: str, ikey: str, iss: dict[str, Any]
    ) -> None:
        legacy_st = str(iss.get("status") or "OPEN").upper()
        raw_commit = str(iss.get("commit_sha") or "").strip()
        commit = raw_commit if HEX_COMMIT_RE.match(raw_commit) else "0000000"
        dev_note = str(iss.get("dev_evidence") or iss.get("root_cause") or "migrated fix").strip()
        if not dev_note:
            dev_note = "migrated fix"
        verify_note = str(iss.get("verify_note") or iss.get("qa_evidence") or "migrated").strip()
        if not verify_note:
            verify_note = "migrated"

        if legacy_st == "WONTFIX":
            self.cli.call(
                "tracker",
                "transition",
                {
                    "project_code": pcode,
                    "stage_id": sid,
                    "issue_key": ikey,
                    "action": "wontfix",
                    "note": verify_note,
                },
                actor="migrator",
                allow_fail=True,
            )
            return

        steps: list[dict[str, Any]] = []
        if legacy_st in ("DEV_DONE", "FIXED", "COMMITTED", "IN_QA", "IN_REVIEW_QA"):
            steps = [{"action": "submit_dev", "commit": commit, "note": dev_note}]
        elif legacy_st == "VERIFIED":
            steps = [
                {"action": "submit_dev", "commit": commit, "note": dev_note},
                {"action": "reporter_pass", "note": verify_note},
            ]
        elif legacy_st == "CLOSED":
            steps = [
                {"action": "submit_dev", "commit": commit, "note": dev_note},
                {"action": "reporter_pass", "note": verify_note},
                {"action": "mark_committed", "note": verify_note},
            ]
        for step in steps:
            payload = {"project_code": pcode, "stage_id": sid, "issue_key": ikey, **step}
            self.cli.call("tracker", "transition", payload, actor="migrator", allow_fail=True)


def find_dao_code_bin(explicit: str | None) -> str:
    if explicit:
        return explicit
    env_bin = os.environ.get("DAO_CODE_BIN")
    if env_bin and os.path.isfile(env_bin):
        return env_bin
    in_path = shutil.which("dao-code")
    if in_path:
        return in_path
    root = Path(__file__).resolve().parent.parent
    for sub in ("build-rel", "build-dbg", "build", "build-asan"):
        cand = root / sub / "dao-code"
        if cand.is_file():
            return str(cand)
    raise FileNotFoundError("dao-code binary not found; pass --dao-code-bin <path>")


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Idempotently migrate legacy review/testcase/tracker data into dao-code."
    )
    parser.add_argument("--data-dir", required=True, help="Target dao-code --data-dir path")
    parser.add_argument("--dao-code-bin", default=None, help="Path to dao-code executable")
    parser.add_argument("--doc-review", default=None, help="Legacy doc-review .db or .db.json")
    parser.add_argument("--testcases", default=None, help="Legacy testcases .db or .json")
    parser.add_argument("--tracker", default=None, help="Legacy tracker .db or .db.json")
    parser.add_argument(
        "--default-project",
        default="PROJ",
        help="Default project_code for legacy stores without projects table",
    )
    parser.add_argument("--repo-root", default=".", help="Default repo_root for imported projects")
    parser.add_argument("--dry-run", action="store_true", help="Simulate without writing target data")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv if argv is not None else sys.argv[1:])
    if not (args.doc_review or args.testcases or args.tracker):
        print(
            json.dumps({"ok": False, "error": "at least one legacy source path is required"}),
            file=sys.stderr,
        )
        return 1
    binary = find_dao_code_bin(args.dao_code_bin)
    cli = DaoCodeCli(binary=binary, data_dir=Path(args.data_dir), dry_run=args.dry_run)
    migrator = LegacyMigrator(
        cli=cli,
        default_project=args.default_project,
        repo_root=args.repo_root,
        dry_run=args.dry_run,
    )
    migrator.preload_existing()
    if args.tracker:
        migrator.migrate_tracker(Path(args.tracker))
    if args.doc_review:
        migrator.migrate_doc_review(Path(args.doc_review))
    if args.testcases:
        migrator.migrate_testcases(Path(args.testcases))
    print(json.dumps({"ok": True, "summary": migrator.stats}, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
