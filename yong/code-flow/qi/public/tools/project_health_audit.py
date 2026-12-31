#!/usr/bin/env python3
"""Read-only cross-stack project codebase health audit runner (DAO-192).

Zero third-party dependencies (Python >= 3.9 stdlib only).
Enforces WT_DIRTY=0 pre/post git guard, canonical 4-modality gating,
bounded [5, 10] anti-fake-green spot-check (plan-only or external mkdtemp sandbox),
4-bucket triage (Act on / Consider / Noted / Dismissed), and EX1..EX5 exclusions.
"""

from __future__ import annotations

import argparse
import ast
import datetime
import importlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Any, Dict, List, Optional, Sequence, Set, Tuple

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import project_health_checks as phc

SCHEMA_VERSION = "dao-code-project-audit-v1"
CANONICAL_MODALITIES = ("backend_cli", "ui_visible", "device_hw", "docs_rules")
MODALITY_ALIASES = {
    "backend_cli": "backend_cli", "ui_visible": "ui_visible", "ui": "ui_visible",
    "device_hw": "device_hw", "hw_device": "device_hw", "docs_rules": "docs_rules",
}
EXCLUSIONS_ENFORCED = [
    "EX1_NO_STYLE_FORMAT_LINT", "EX2_NO_ARBITRARY_COVERAGE_PCT",
    "EX3_NO_UNTOUCHED_DRY_REFACTOR", "EX4_NO_UNBOUNDED_MUTATION_FUZZ", "EX5_NO_WRITES_DURING_AUDIT",
]
BUCKETS_ORDER = ("Act on", "Consider", "Noted", "Dismissed")
BUCKET_RANK = {b: i for i, b in enumerate(BUCKETS_ORDER)}
SEV_RANK = {"P0": 0, "P1": 1, "P2": 2}
BUCKET_LABELS_ZH = {
    "Act on": "必须处理 (Act on)", "Consider": "建议评估 (Consider)",
    "Noted": "记录备查 (Noted)", "Dismissed": "已排除 (Dismissed)",
}
MAX_DISMISSAL_TTL_DAYS = 90
MAX_SEAM_TIMEOUT_SEC = 30
MAX_SPOT_CHECK_TIMEOUT_SEC = MAX_SEAM_TIMEOUT_SEC
DENSITY_RATIO_KEY = "mock" + "_density_ratio"
_PERTURB_ERR_RE = re.compile(
    r"\b(SyntaxError|IndentationError|TabError|ImportError|ModuleNotFoundError|NameError)\b"
)
_UNITTEST_ERR_ONLY_RE = re.compile(r"FAILED\s*\(\s*errors=[1-9]\d*\s*\)", re.M)
_ASSERT_PROOF_RE = re.compile(
    r"(?:^FAIL:|AssertionError|\bfailures=[1-9]\d*\b|Assertion failed|assertion failed|---\s+FAIL:)",
    re.M,
)


class AuditToolError(Exception):
    def __init__(self, code: str, message: str) -> None:
        super().__init__(message)
        self.code = code
        self.message = message


def _parse_flat_toml(text: str) -> Dict[str, Any]:
    """Minimal flat-TOML fallback parser for Python 3.9/3.10."""
    try:
        tomllib = importlib.import_module("tomllib")
        return tomllib.loads(text)
    except ImportError:
        pass
    out: Dict[str, Any] = {}
    cur = out
    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            sec = line[1:-1].strip()
            cur = out.setdefault(sec, {})
            continue
        if "=" not in line:
            continue
        k, v = [p.strip() for p in line.split("=", 1)]
        if v.startswith("[") and v.endswith("]"):
            cur[k] = [x.strip().strip('"').strip("'") for x in v[1:-1].split(",") if x.strip()]
        elif v.lower() in ("true", "false"):
            cur[k] = v.lower() == "true"
        elif re.fullmatch(r"-?\d+", v):
            cur[k] = int(v)
        else:
            cur[k] = v.strip('"').strip("'")
    return out


def _load_repo_config(repo: str, explicit_path: Optional[str]) -> Tuple[Dict[str, Any], List[Dict[str, Any]]]:
    cfg: Dict[str, Any] = {}
    candidates = [explicit_path] if explicit_path else [
        os.path.join(repo, ".dao-project-audit.toml"),
        os.path.join(repo, ".dao-project-audit.json"),
    ]
    for path in candidates:
        if not path or not os.path.isfile(path):
            if explicit_path:
                raise AuditToolError("ERR_INVALID_CONFIG", f"config file not found: {path}")
            continue
        raw = phc.read_text_safe(path)
        if raw is None:
            raise AuditToolError("ERR_INVALID_CONFIG", f"unreadable config: {path}")
        try:
            cfg = json.loads(raw) if path.endswith(".json") else _parse_flat_toml(raw)
        except Exception as exc:
            raise AuditToolError("ERR_INVALID_CONFIG", f"invalid config syntax: {exc}")
        break
    dismissed: List[Dict[str, Any]] = []
    if isinstance(cfg.get("dismissed"), list):
        dismissed.extend(cfg["dismissed"])
    dpath = os.path.join(repo, ".dao-project-audit-dismissed.json")
    if os.path.isfile(dpath):
        raw_d = phc.read_text_safe(dpath)
        try:
            parsed = json.loads(raw_d or "[]")
            items = parsed if isinstance(parsed, list) else parsed.get("dismissed", [])
            if isinstance(items, list):
                dismissed.extend(items)
        except json.JSONDecodeError as exc:
            raise AuditToolError("ERR_INVALID_CONFIG", f"invalid dismissed json: {exc}")
    _validate_dismissals(dismissed)
    return cfg, dismissed


def _validate_dismissals(items: List[Dict[str, Any]]) -> None:
    today = datetime.date.today()
    for it in items:
        if not isinstance(it, dict):
            raise AuditToolError("ERR_INVALID_CONFIG", "dismissed entry must be object")
        for req in ("fingerprint", "reason", "owner", "expires_on"):
            if not str(it.get(req, "")).strip():
                raise AuditToolError("ERR_INVALID_CONFIG", f"dismissed entry missing {req}")
        try:
            exp = datetime.date.fromisoformat(str(it["expires_on"]))
        except ValueError:
            raise AuditToolError("ERR_INVALID_CONFIG", f"invalid expires_on: {it['expires_on']}")
        if (exp - today).days > MAX_DISMISSAL_TTL_DAYS:
            raise AuditToolError(
                "ERR_DISMISSAL_TTL_EXCEEDED",
                f"dismissal {it['fingerprint']} expires_on exceeds {MAX_DISMISSAL_TTL_DAYS}d cap",
            )


def _git_info(repo: str) -> Tuple[bool, str, bytes]:
    try:
        top = subprocess.run(
            ["git", "-C", repo, "rev-parse", "--show-toplevel"],
            capture_output=True, text=True, timeout=10, check=False,
        )
        if top.returncode != 0:
            return False, "non-git", b""
        head = subprocess.run(
            ["git", "-C", repo, "rev-parse", "--short=12", "HEAD"],
            capture_output=True, text=True, timeout=10, check=False,
        )
        sha = head.stdout.strip() if head.returncode == 0 else "unborn"
        st = subprocess.run(
            ["git", "-C", repo, "-c", "core.quotepath=false", "status", "--porcelain=v1", "-z", "-uall"],
            capture_output=True, timeout=15, check=False,
        )
        if st.returncode != 0:
            raise AuditToolError("ERR_GIT_STATUS", "git status failed")
        return True, sha, st.stdout
    except OSError:
        return False, "non-git", b""


def _ensure_outside_repo(repo: str, out_path: Optional[str]) -> None:
    if not out_path:
        return
    r_repo = os.path.realpath(repo)
    r_out = os.path.realpath(os.path.abspath(out_path))
    if r_out == r_repo or r_out.startswith(r_repo + os.sep):
        raise AuditToolError("ERR_OUTPUT_INSIDE_TARGET_REPO", f"output path inside target repo: {out_path}")


def _normalize_modalities(raw_list: Sequence[str], files: List[str], cfg: Dict[str, Any]) -> Tuple[List[str], List[str], Dict[str, List[str]]]:
    tokens: List[str] = []
    for item in raw_list:
        for tok in item.split(","):
            t = tok.strip().lower()
            if t:
                tokens.append(t)
    if not tokens:
        tokens = ["auto"]
    evidence: Dict[str, List[str]] = {}
    if "all" in tokens:
        run_list = list(CANONICAL_MODALITIES)
        evidence = {m: ["explicit:all"] for m in run_list}
    elif "auto" in tokens:
        if isinstance(cfg.get("modalities"), list) and cfg["modalities"]:
            run_list = []
            for m in cfg["modalities"]:
                key = MODALITY_ALIASES.get(str(m).strip().lower())
                if not key:
                    raise AuditToolError("ERR_UNKNOWN_MODALITY", f"unknown modality in config: {m}")
                if key not in run_list:
                    run_list.append(key)
            evidence = {m: ["config:modalities"] for m in run_list}
        else:
            run_list, evidence = _detect_modalities(files, cfg)
    else:
        run_list = []
        for t in tokens:
            if t not in MODALITY_ALIASES:
                raise AuditToolError("ERR_UNKNOWN_MODALITY", f"unknown modality: {t}")
            canon = MODALITY_ALIASES[t]
            if canon not in run_list:
                run_list.append(canon)
                evidence[canon] = [f"explicit:{t}"]
    skipped = [m for m in CANONICAL_MODALITIES if m not in run_list]
    return run_list, skipped, evidence


def _detect_modalities(files: List[str], cfg: Dict[str, Any]) -> Tuple[List[str], Dict[str, List[str]]]:
    ev: Dict[str, List[str]] = {m: [] for m in CANONICAL_MODALITIES}
    for rel in files:
        low = rel.lower()
        base = os.path.basename(rel)
        ext = os.path.splitext(rel)[1].lower()
        if base in ("CMakeLists.txt", "Makefile", "Cargo.toml", "go.mod", "pyproject.toml", "setup.py") or (
            low.startswith("src/") and ext in (".c", ".cc", ".cpp", ".h", ".hpp", ".go", ".rs", ".py")
        ):
            if len(ev["backend_cli"]) < 5:
                ev["backend_cli"].append(rel)
        if ext in (".svelte", ".tsx", ".jsx", ".vue", ".css", ".scss") or (
            low.startswith("lib/") and ext == ".dart"
        ):
            if len(ev["ui_visible"]) < 5:
                ev["ui_visible"].append(rel)
        if base in ("AndroidManifest.xml", "Info.plist") or ext in (".entitlements", ".iss", ".nsi", ".wxs", ".kt", ".swift", ".m", ".mm") or low.startswith(("android/", "ios/", "ohos/")):
            if len(ev["device_hw"]) < 5:
                ev["device_hw"].append(rel)
        if base in ("CONSTRAINTS.md", "AGENTS.md", "README.md") or low.startswith(("docs/", "docx/")):
            if len(ev["docs_rules"]) < 5:
                ev["docs_rules"].append(rel)
    run_list = [m for m in CANONICAL_MODALITIES if ev[m]]
    if not run_list:
        run_list = ["docs_rules"]
    return run_list, {m: ev[m] for m in run_list if ev[m]}


def _py_module_matches(imp_parts: List[str], prod_parts: List[str], stem: str) -> bool:
    if not imp_parts or imp_parts[-1] != stem or len(imp_parts) > len(prod_parts):
        return False
    return prod_parts[-len(imp_parts):] == imp_parts


def _strip_comments_non_py(txt: str) -> str:
    txt = re.sub(r"/\*.*?\*/", " ", txt, flags=re.S)
    txt = re.sub(r"(?m)//[^\n]*$", "", txt)
    return re.sub(r"(?m)^\s*#[^\n]*$", "", txt)


def _attr_chain(node: ast.AST) -> Optional[str]:
    parts: List[str] = []
    cur: ast.AST = node
    while isinstance(cur, ast.Attribute):
        parts.append(cur.attr)
        cur = cur.value
    if not isinstance(cur, ast.Name):
        return None
    parts.append(cur.id)
    return ".".join(reversed(parts))


def _py_scope_binds(
    stmts: Sequence[ast.stmt], sym: str, prod_parts: List[str], stem: str,
    direct: Set[str], mods: Set[str],
) -> bool:
    d, m = set(direct), set(mods)
    for st in stmts:
        if isinstance(st, ast.Import):
            for a in st.names:
                key = a.asname or a.name
                if _py_module_matches(a.name.split("."), prod_parts, stem):
                    m.add(key)
                else:
                    d.discard(a.asname or a.name.split(".")[0])
                    m.discard(key)
        elif isinstance(st, ast.ImportFrom):
            base = st.module.split(".") if st.module else []
            fm = _py_module_matches(base, prod_parts, stem)
            for a in st.names:
                loc = a.asname or a.name
                if fm and (a.name == sym or a.name == "*"):
                    d.add(sym if a.name == "*" else loc)
                elif not fm and _py_module_matches(base + [a.name], prod_parts, stem):
                    m.add(loc)
                    d.discard(loc)
                else:
                    d.discard(loc)
                    m.discard(loc)
        elif isinstance(st, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
            if _py_scope_binds(st.body, sym, prod_parts, stem, d, m):
                return True
        else:
            for node in ast.walk(st):
                if isinstance(node, ast.Name) and node.id in d:
                    return True
                if isinstance(node, ast.Attribute) and node.attr == sym and _attr_chain(node.value) in m:
                    return True
            subs = [getattr(st, k, None) for k in ("body", "orelse", "finalbody")]
            subs.extend(h.body for h in getattr(st, "handlers", []))
            for sub in subs:
                if isinstance(sub, list) and sub and isinstance(sub[0], ast.stmt):
                    if _py_scope_binds(sub, sym, prod_parts, stem, d, m):
                        return True
    return False


def _test_binds_symbol(test_txt: str, sym: str, prod_rel: str, test_rel: str = "") -> bool:
    """Verify non-comment symbol reference AND target module qualifier binding (AST for Python)."""
    if len(sym) < 3:
        return False
    norm_prod = prod_rel.replace("\\", "/")
    stem = os.path.splitext(os.path.basename(norm_prod))[0]
    is_py = test_rel.endswith(".py") or (not test_rel and norm_prod.endswith(".py"))
    if is_py:
        try:
            tree = ast.parse(test_txt)
        except SyntaxError:
            return False
        prod_parts = [p for p in os.path.splitext(norm_prod)[0].split("/") if p]
        return _py_scope_binds(tree.body, sym, prod_parts, stem, set(), set())
    cleaned = _strip_comments_non_py(test_txt)
    esc = re.escape(sym)
    has_sym = bool(
        re.search(rf"\b{esc}\s*\(", cleaned)
        or re.search(rf"\bimport\b[^\n]*\b{esc}\b", cleaned)
        or re.search(rf"\.{esc}\b", cleaned)
    )
    if not has_sym:
        return False
    if norm_prod.endswith((".js", ".ts", ".mjs", ".cjs")) and stem:
        return bool(re.search(rf"\b(?:import|require)\b[^\n]*\b{re.escape(stem)}\b", cleaned))
    return True


def _classify_sandbox_failure(combined_out: str) -> str:
    """Classify KILLED only on explicit assertion failure; errors/exceptions -> PERTURBATION_ERROR."""
    if _PERTURB_ERR_RE.search(combined_out) or _UNITTEST_ERR_ONLY_RE.search(combined_out):
        return "PERTURBATION_ERROR"
    if _ASSERT_PROOF_RE.search(combined_out):
        return "KILLED"
    return "PERTURBATION_ERROR"


def _plan_anti_fake_green(repo: str, files: List[str], active_slots: Set[str], cfg: Dict[str, Any], budget: int) -> List[Dict[str, Any]]:
    """Build deterministic ranked [5, 10] critical-seam spot-check plan."""
    budget = max(5, min(10, budget))
    plan: List[Dict[str, Any]] = []
    cfg_seams = cfg.get("spot_check_seams", [])
    if isinstance(cfg_seams, list):
        for idx, s in enumerate(cfg_seams[:budget], 1):
            if not isinstance(s, dict):
                continue
            plan.append({
                "seam_id": f"AFG-{idx:02d}",
                "file": str(s.get("file", "")),
                "line": int(s.get("line", 1)),
                "symbol": str(s.get("symbol", "seam")),
                "modality_slot": MODALITY_ALIASES.get(str(s.get("modality_slot", "backend_cli")), "backend_cli"),
                DENSITY_RATIO_KEY: float(s.get(DENSITY_RATIO_KEY, 0.5)),
                "proposed_1line_perturbation": str(s.get("perturbation", "Invert guard condition to early-return")),
                "replace_from": s.get("replace_from"),
                "replace_to": s.get("replace_to"),
                "covering_test_cmd": str(s.get("test_cmd", "")),
                "status": "PLANNED",
            })
        if plan:
            return plan
    candidates: List[Tuple[float, str, int, str, str, str]] = []
    seam_re = re.compile(r"^\s*(?:def\s+|export\s+function\s+|(?:int|bool|bool_t)\s+)([A-Za-z0-9_]*(?:auth|guard|purge|sync|dispatch|verify|pack|emit|check)[A-Za-z0-9_]*)\s*\(", re.I | re.M)
    double_re = re.compile(r"\b(mock|Mock|patch|stub|vi\.fn|jest\.fn|MagicMock)\b")
    test_blobs: Dict[str, str] = {}
    for rel in sorted(files):
        if phc.is_test_path(rel) and os.path.splitext(rel)[1].lower() in phc.CODE_EXTS:
            test_blobs[rel] = phc.read_text_safe(os.path.join(repo, rel)) or ""
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if ext not in phc.CODE_EXTS or phc.is_test_path(rel):
            continue
        slot = "ui_visible" if ext in phc.UI_EXTS else "backend_cli"
        if slot not in active_slots:
            continue
        txt = phc.read_text_safe(os.path.join(repo, rel)) or ""
        for m in seam_re.finditer(txt):
            sym = m.group(1)
            lno = txt.count("\n", 0, m.start()) + 1
            best_test, best_ratio = "", -1.0
            for t_rel, t_txt in test_blobs.items():
                if _test_binds_symbol(t_txt, sym, rel, t_rel):
                    lines_n = max(1, len(t_txt.splitlines()))
                    ratio = min(1.0, round(len(double_re.findall(t_txt)) / max(1, lines_n / 10.0), 2))
                    if ratio > best_ratio:
                        best_ratio, best_test = ratio, t_rel
            cmd = _infer_test_cmd(best_test) if best_test else ""
            candidates.append((max(0.0, best_ratio), rel, lno, sym, slot, cmd))
    candidates.sort(key=lambda x: (-x[0], x[1], x[2], x[3]))
    for idx, (ratio, rel, lno, sym, slot, cmd) in enumerate(candidates[:budget], 1):
        plan.append({
            "seam_id": f"AFG-{idx:02d}",
            "file": rel,
            "line": lno,
            "symbol": sym,
            "modality_slot": slot,
            DENSITY_RATIO_KEY: ratio,
            "proposed_1line_perturbation": "Invert guard condition or return sentinel on entry",
            "covering_test_cmd": cmd,
            "status": "PLANNED",
        })
    return plan


def _infer_test_cmd(test_rel: str) -> str:
    if test_rel.endswith(".py"):
        t_dir = os.path.dirname(test_rel) or "."
        t_base = os.path.basename(test_rel)
        return f'"{sys.executable}" -B -m unittest discover -s "{t_dir}" -p "{t_base}"'
    if test_rel.endswith((".ts", ".js", ".mjs")):
        return f"node --test {test_rel}"
    return ""


def _apply_sandbox_breakage(fpath: str, item: Dict[str, Any]) -> bool:
    raw = phc.read_text_safe(fpath)
    if raw is None:
        return False
    r_from, r_to = item.get("replace_from"), item.get("replace_to")
    if r_from is not None and r_to is not None:
        if str(r_from) not in raw:
            return False
        mutated = raw.replace(str(r_from), str(r_to), 1)
    else:
        lines = raw.splitlines(True)
        if not lines:
            return False
        idx = max(0, min(len(lines) - 1, int(item.get("line", 1)) - 1))
        if fpath.endswith(".py"):
            base_indent = re.match(r"^(\s*)", lines[idx]).group(1)
            while idx < len(lines) - 1 and not lines[idx].rstrip().endswith(":"):
                idx += 1
            indent = base_indent + "    "
            lines.insert(idx + 1, f"{indent}return None  # sandbox breakage\n")
        elif fpath.endswith((".js", ".ts", ".mjs", ".c", ".cpp")):
            while idx < len(lines) - 1 and "{" not in lines[idx]:
                idx += 1
            lines.insert(idx + 1, "  return 0; /* sandbox breakage */\n")
        else:
            return False
        mutated = "".join(lines)
    if mutated == raw:
        return False
    with open(fpath, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(mutated)
    return True


def _run_one_sandbox_seam(
    sb_repo: str, sb_env: Dict[str, str], item: Dict[str, Any], seam_budget_s: float,
) -> Tuple[bool, Optional[Dict[str, Any]], Optional[Dict[str, Any]]]:
    """Run one seam with a single shared <=30s deadline across baseline + perturbation."""
    item["baseline_passed"] = False
    item["perturbation_applied"] = False
    cmd, rel = str(item.get("covering_test_cmd", "")).strip(), str(item.get("file", ""))
    if not cmd or not rel:
        item["status"] = "UNVERIFIABLE"
        return False, None, None
    target = os.path.join(sb_repo, rel)
    orig = phc.read_text_safe(target)
    if orig is None:
        item["status"] = "UNVERIFIABLE"
        return False, None, None
    deadline = time.monotonic() + seam_budget_s
    rem_base = deadline - time.monotonic()
    if rem_base <= 0.1:
        item["status"] = "TIMEOUT"
        return False, None, None
    try:
        base_proc = subprocess.run(cmd, cwd=sb_repo, env=sb_env, shell=True, capture_output=True, text=True, timeout=rem_base, check=False)
    except subprocess.TimeoutExpired:
        item["status"] = "TIMEOUT"
        return False, None, None
    except OSError:
        item["status"] = "BASELINE_FAIL"
        return False, None, None
    if base_proc.returncode != 0:
        item["status"] = "BASELINE_FAIL"
        return False, None, None
    item["baseline_passed"] = True
    try:
        if not _apply_sandbox_breakage(target, item) or (phc.read_text_safe(target) or orig) == orig:
            item["status"] = "UNVERIFIABLE"
            return False, None, None
        item["perturbation_applied"] = True
        rem_pert = deadline - time.monotonic()
        if rem_pert <= 0.1:
            item["status"] = "TIMEOUT"
            return True, None, None
        proc = subprocess.run(cmd, cwd=sb_repo, env=sb_env, shell=True, capture_output=True, text=True, timeout=rem_pert, check=False)
        if proc.returncode == 0:
            item["status"] = "FAKE_GREEN_MOCK_MASKED"
            fg = {"seam_id": item["seam_id"], "file": rel, "line": item["line"], "symbol": item["symbol"], "test_cmd": cmd}
            finding = phc.make_finding(
                phc.ROT5, item["modality_slot"], "P0", "PHA-AFG-01", rel, int(item["line"]), str(item["symbol"]),
                f"关键接缝 {item['symbol']} 注入语义破坏后声明测试仍通过（FAKE_GREEN_MOCK_MASKED）",
                "Act on", {"seam_id": item["seam_id"], "code": "FAKE_GREEN_MOCK_MASKED"}, repro_cmd=cmd,
            )
            return True, fg, finding
        item["status"] = _classify_sandbox_failure((proc.stderr or "") + "\n" + (proc.stdout or ""))
        return True, None, None
    except subprocess.TimeoutExpired:
        item["status"] = "TIMEOUT"
        return True, None, None
    except OSError:
        item["status"] = "UNVERIFIABLE"
        return True, None, None
    finally:
        with open(target, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(orig)


def _run_sandbox_spot_check(
    repo: str, plan: List[Dict[str, Any]], timeout_sec: int,
) -> Tuple[int, List[Dict[str, Any]], List[Dict[str, Any]]]:
    """Execute bounded spot-checks strictly inside an external mkdtemp copy outside --repo."""
    tested, fake_green, findings = 0, [], []
    seam_budget_s = float(max(1, min(MAX_SEAM_TIMEOUT_SEC, int(timeout_sec))))
    ignore = shutil.ignore_patterns(".git", "node_modules", "__pycache__", "build*", ".venv", "target")
    with tempfile.TemporaryDirectory(prefix="dao_pha_sandbox_") as tmp_dir:
        sb_repo = os.path.join(tmp_dir, "repo")
        shutil.copytree(repo, sb_repo, symlinks=False, ignore=ignore)
        sb_env = {**os.environ, "PYTHONPATH": sb_repo}
        for item in plan:
            did_test, fg, finding = _run_one_sandbox_seam(sb_repo, sb_env, item, seam_budget_s)
            if did_test:
                tested += 1
            if fg:
                fake_green.append(fg)
            if finding:
                findings.append(finding)
    return tested, fake_green, findings


def _apply_triage(findings: List[Dict[str, Any]], dismissed: List[Dict[str, Any]]) -> Tuple[List[Dict[str, Any]], Dict[str, List[str]], Dict[str, int]]:
    today = datetime.date.today()
    dmap = {str(d["fingerprint"]): d for d in dismissed}
    for f in findings:
        fp = f["fingerprint"]
        if fp in dmap:
            entry = dmap[fp]
            exp = datetime.date.fromisoformat(str(entry["expires_on"]))
            expired = today > exp
            f["bucket"] = f["suggested_bucket"] if expired else "Dismissed"
            f["disposition"] = {
                "reason": entry["reason"], "owner": entry["owner"],
                "expires_on": entry["expires_on"], "expired_dismissal": expired,
            }
        else:
            f["bucket"] = f["suggested_bucket"]
    findings.sort(key=lambda x: (
        BUCKET_RANK.get(x["bucket"], 9), SEV_RANK.get(x["severity"], 9),
        x["modality_slot"], x["rot_class"], x["rule_id"], x["file"], x["line"],
    ))
    buckets: Dict[str, List[str]] = {b: [] for b in BUCKETS_ORDER}
    for idx, f in enumerate(findings, 1):
        f["id"] = f"F-{idx:03d}"
        buckets[f["bucket"]].append(f["id"])
    counts = {
        "act_on": len(buckets["Act on"]), "consider": len(buckets["Consider"]),
        "noted": len(buckets["Noted"]), "dismissed": len(buckets["Dismissed"]),
    }
    return findings, buckets, counts


def render_markdown(report: Dict[str, Any]) -> str:
    tc = report["triage_counts"]
    act_n = tc["act_on"]
    verdict = "通过（无必须处理项）" if act_n == 0 else f"发现 {act_n} 项必须处理病灶"
    lines = [
        "# 项目代码库只读健康体检报告",
        "",
        f"- 结论：{verdict}",
        f"- 仓库：`{report['repo']}`（HEAD `{report['head_sha']}`）",
        f"- 只读守卫：`readonly_verified={report['readonly_verified']}`，`WT_DIRTY` 前={report['wt_dirty_before']} / 后={report['wt_dirty_after']}",
        f"- 模态：已跑 `{','.join(report['modalities_run'])}`｜跳过 `{','.join(report['modalities_skipped']) or '无'}`",
        f"- 4 桶汇总：必须处理 {tc['act_on']}｜建议评估 {tc['consider']}｜记录备查 {tc['noted']}｜已排除 {tc['dismissed']}",
        "",
    ]
    by_id = {f["id"]: f for f in report["findings"]}
    for b in BUCKETS_ORDER:
        lines.append(f"## {BUCKET_LABELS_ZH[b]}")
        ids = report["buckets"][b]
        if not ids:
            lines.extend(["", "无。", ""])
            continue
        lines.extend(["", "| 编号 | 规则 / 病灶 | 位置 | 说明与只读复现命令 |", "| --- | --- | --- | --- |"])
        for fid in ids:
            f = by_id[fid]
            lines.append(
                f"| {fid} | `{f['rule_id']}` / `{f['rot_class']}` ({f['severity']}) | `{f['file']}:{f['line']}` | {f['message']} (`{f['repro_cmd']}`) |"
            )
        lines.append("")
    sc = report["spot_check"]
    lines.extend([
        f"## 反假绿关键接缝抽查（模式：`{sc['mode']}`，预算：`{sc['budget']}`，已测：`{sc['tested']}`）",
        "",
    ])
    if sc["plan"]:
        lines.extend(["| 接缝 | 位置与符号 | 模态 | 状态 |", "| --- | --- | --- | --- |"])
        for it in sc["plan"]:
            lines.append(f"| {it['seam_id']} | `{it['file']}:{it['line']}` `{it['symbol']}` | `{it['modality_slot']}` | `{it['status']}` |")
    else:
        lines.append("无匹配关键接缝。")
    lines.extend(["", f"已强制执行的 5 项硬排除：`{', '.join(report['exclusions_enforced'])}`", ""])
    return "\n".join(lines)


def _build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog="project_health_audit.py", description="Read-only cross-stack project health audit (DAO-192)")
    p.add_argument("--repo", required=True, help="Target repository directory")
    p.add_argument("--modality", "--modalities", dest="modalities", action="append", default=[], help="auto|all|backend_cli,ui_visible,device_hw,docs_rules")
    p.add_argument("--seams-budget", "--spot-check-budget", dest="seams_budget", type=int, default=8, help="Critical seam budget [5..10]")
    p.add_argument("--spot-check-mode", choices=["plan-only", "sandbox"], default="plan-only")
    p.add_argument("--spot-check-timeout-sec", type=int, default=30)
    p.add_argument("--enable-bombadil", "--exploratory-ui", dest="enable_bombadil", action="store_true")
    p.add_argument("--cdp-url", default="")
    p.add_argument("--app-url", default="")
    p.add_argument("--exploratory-timeout-sec", type=int, default=90)
    p.add_argument("--device-probe", action="store_true")
    p.add_argument("--dao-code-bin", default="")
    p.add_argument("--config", "--manifest", dest="config", default="")
    p.add_argument("--allow-dirty-baseline", action="store_true")
    p.add_argument("--strict", action="store_true")
    p.add_argument("--json", action="store_true")
    p.add_argument("--json-out", default="")
    p.add_argument("--md-out", default="")
    return p


def _emit_error(code: str, msg: str, as_json: bool, extra: Optional[Dict[str, Any]] = None) -> int:
    payload: Dict[str, Any] = {"ok": False, "schema_version": SCHEMA_VERSION, "error_code": code, "message": msg}
    if extra:
        payload.update(extra)
    if as_json:
        print(json.dumps(payload, ensure_ascii=False))
    else:
        print(f"error[{code}]: {msg}", file=sys.stderr)
    return 2


def run_audit(args: argparse.Namespace) -> Tuple[int, Dict[str, Any]]:
    repo = os.path.abspath(args.repo)
    if not os.path.isdir(repo):
        raise AuditToolError("ERR_REPO_NOT_FOUND", f"target repo not found: {repo}")
    _ensure_outside_repo(repo, args.json_out or None)
    _ensure_outside_repo(repo, args.md_out or None)
    cfg, dismissed = _load_repo_config(repo, args.config or None)
    is_git, head_sha, pre_status = _git_info(repo)
    wt_dirty_before = bool(pre_status)
    if wt_dirty_before and not args.allow_dirty_baseline:
        raise AuditToolError("WT_DIRTY_BEFORE_AUDIT", "target repo working tree is dirty before audit (pass --allow-dirty-baseline to allow read-only delta check)")
    files, truncated = phc.walk_repo_files(repo)
    run_mods, skip_mods, mod_ev = _normalize_modalities(args.modalities, files, cfg)
    active_slots = set(run_mods)
    ctx: Dict[str, Any] = {
        "repo": repo, "files": files, "config": cfg, "active_slots": active_slots,
        "enable_bombadil": bool(args.enable_bombadil), "cdp_url": args.cdp_url, "app_url": args.app_url,
        "exploratory_timeout_sec": args.exploratory_timeout_sec, "device_probe": bool(args.device_probe),
        "dao_code_bin": args.dao_code_bin or shutil.which("dao-code") or "",
    }
    findings: List[Dict[str, Any]] = []
    if truncated:
        findings.append(phc.make_finding(
            phc.ROT5, run_mods[0], "P2", "PHA-SCAN-TRUNCATED", ".", 1, "SCAN_TRUNCATED",
            f"仓库文件数达到扫描上限 ({phc.MAX_FILES})，后续文件已截断",
            "Noted", {"max_files": phc.MAX_FILES}, repro_cmd="git ls-files | wc -l",
        ))
    for fn in phc.CHECK_REGISTRY["_core"]:
        findings.extend(fn(ctx))
    for m in run_mods:
        for fn in phc.CHECK_REGISTRY.get(m, []):
            findings.extend(fn(ctx))
    budget = max(5, min(10, int(args.seams_budget)))
    timeout_s = max(1, min(MAX_SEAM_TIMEOUT_SEC, int(args.spot_check_timeout_sec)))
    plan = _plan_anti_fake_green(repo, files, active_slots, cfg, budget)
    tested, fake_green = 0, []
    if args.spot_check_mode == "sandbox" and plan:
        tested, fake_green, afg_findings = _run_sandbox_spot_check(repo, plan, timeout_s)
        findings.extend(afg_findings)
    findings, buckets, triage_counts = _apply_triage(findings, dismissed)
    _, _, post_status = _git_info(repo) if is_git else (False, head_sha, b"")
    delta_dirty = post_status != pre_status
    wt_dirty_after = bool(post_status)
    readonly_verified = not delta_dirty
    if delta_dirty:
        raise AuditToolError("WT_DIRTY_AFTER_AUDIT", "target repo working tree mutated during audit")
    summary = {
        "p0": sum(1 for f in findings if f["severity"] == "P0" and f["bucket"] != "Dismissed"),
        "p1": sum(1 for f in findings if f["severity"] == "P1" and f["bucket"] != "Dismissed"),
        "p2": sum(1 for f in findings if f["severity"] == "P2" and f["bucket"] != "Dismissed"),
        "fake_green_seams": len(fake_green),
        "comment_sicko_hits": sum(1 for f in findings if f["rule_id"] == "PHA-CORE-02"),
        "ratchet_near_cap": sum(1 for f in findings if f["rule_id"] == "PHA-CORE-01"),
    }
    clean = triage_counts["act_on"] == 0 and (not args.strict or triage_counts["consider"] == 0)
    report: Dict[str, Any] = {
        "ok": clean, "schema_version": SCHEMA_VERSION, "repo": repo.replace("\\", "/"),
        "head_sha": head_sha, "wt_dirty_before": wt_dirty_before, "wt_dirty_after": wt_dirty_after,
        "readonly_verified": readonly_verified, "modalities_run": run_mods,
        "modalities_skipped": skip_mods, "modality_detection_evidence": mod_ev,
        "exclusions_enforced": list(EXCLUSIONS_ENFORCED), "summary": summary,
        "findings": findings, "buckets": buckets,
        "spot_check": {
            "mode": args.spot_check_mode, "budget": budget, "timeout_sec": timeout_s,
            "tested": tested, "fake_green": fake_green,
            "plan": [{k: v for k, v in it.items() if k not in ("replace_from", "replace_to")} for it in plan],
        },
        "triage_counts": triage_counts,
    }
    return (0 if clean else 1), report


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = _build_parser()
    args = parser.parse_args(argv)
    try:
        rc, report = run_audit(args)
    except AuditToolError as exc:
        extra = {"wt_dirty_before": exc.code == "WT_DIRTY_BEFORE_AUDIT", "readonly_verified": exc.code != "WT_DIRTY_AFTER_AUDIT"}
        return _emit_error(exc.code, exc.message, args.json, extra)
    if args.json_out:
        os.makedirs(os.path.dirname(os.path.abspath(args.json_out)), exist_ok=True)
        with open(args.json_out, "w", encoding="utf-8", newline="\n") as fh:
            json.dump(report, fh, ensure_ascii=False, indent=2)
    if args.md_out:
        os.makedirs(os.path.dirname(os.path.abspath(args.md_out)), exist_ok=True)
        with open(args.md_out, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(render_markdown(report))
    if args.json:
        print(json.dumps(report, ensure_ascii=False))
    else:
        print(render_markdown(report))
    return rc


if __name__ == "__main__":
    sys.exit(main())
