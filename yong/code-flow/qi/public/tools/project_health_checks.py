#!/usr/bin/env python3
"""Read-only static check implementations for dao-code project-audit (DAO-192).

Zero write APIs are imported or invoked in this module (verified via AST test).
"""

from __future__ import annotations

import fnmatch
import hashlib
import json
import os
import re
import subprocess
from typing import Any, Callable, Dict, List, Optional, Sequence, Set, Tuple

ROT1 = "ROT1_DEAD_WIRE_ORPHAN"
ROT2 = "ROT2_BOUNDARY_STATE_DRIFT"
ROT3 = "ROT3_SILENT_SWALLOW_FAIL_OPEN"
ROT4 = "ROT4_UI_THERMAL_BUILD_DIVERGENCE"
ROT5 = "ROT5_FAKE_GREEN_RATCHET_EXHAUST"

MAX_FILE_BYTES = 2 * 1024 * 1024
MAX_FILES = 15000

SKIP_DIRS = frozenset({
    ".git", "node_modules", "dist", "target", ".venv", "venv", ".dart_tool",
    "__pycache__", ".idea", ".vscode", ".gradle", "Pods", ".mypy_cache",
    ".pytest_cache", ".next", ".svelte-kit",
})
VENDOR_DIRS = frozenset({"vendor", "third_party", "libs", "extern", "external"})
TEST_HINTS = ("test", "tests", "__tests__", "spec", "specs", "fixtures")
CODE_EXTS = frozenset({
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".hh", ".m", ".mm", ".py", ".js",
    ".mjs", ".cjs", ".ts", ".tsx", ".jsx", ".svelte", ".vue", ".dart", ".go",
    ".rs", ".java", ".kt", ".swift", ".css", ".scss",
})
C_EXTS = frozenset({".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".hh", ".m", ".mm"})
UI_EXTS = frozenset({".svelte", ".tsx", ".jsx", ".vue", ".ts", ".js", ".dart", ".css", ".scss"})

UNSAFE_C_APIS: Dict[str, str] = {
    "localtime": "localtime_r/localtime_s", "gmtime": "gmtime_r/gmtime_s",
    "strtok": "strtok_r/strtok_s", "asctime": "strftime", "ctime": "strftime",
    "strerror": "strerror_r/strerror_s", "gethostbyname": "getaddrinfo",
    "readdir": "readdir_r or locked loop", "gets": "fgets",
    "strcpy": "snprintf/strlcpy", "strcat": "snprintf/strlcat",
    "sprintf": "snprintf", "vsprintf": "vsnprintf",
}
FIVE_TIER_CEILINGS: Dict[str, int] = {
    ".js": 800, ".mjs": 800, ".cjs": 800, ".ts": 800, ".tsx": 800, ".jsx": 800,
    ".svelte": 800, ".vue": 800, ".css": 1200, ".scss": 1200,
    ".dart": 1000, ".swift": 1000, ".kt": 1000, ".m": 2000, ".mm": 2000,
    ".py": 1000, ".go": 1000, ".java": 1000, ".rs": 1000,
    ".c": 2200, ".cc": 2200, ".cpp": 2200, ".cxx": 2200, ".h": 2200, ".hpp": 2200,
}
GENERIC_CSS = (".modal", ".overlay", ".header", ".btn", ".card", ".tooltip", ".dialog", ".dropdown")
BOMB_DENY = ("delete", "remove", "publish", "pay", "checkout", "reset")


def rel_posix(repo: str, full_path: str) -> str:
    return os.path.relpath(full_path, repo).replace("\\", "/")


def is_test_path(rel: str) -> bool:
    parts = [p.lower() for p in rel.split("/")]
    base = parts[-1] if parts else ""
    if any(p in TEST_HINTS for p in parts[:-1]):
        return True
    return (
        base.startswith("test_") or "_test." in base or ".test." in base
        or ".spec." in base or base.endswith(("_test.c", "_test.py"))
    )


def matches_any_glob(rel: str, globs: Sequence[str]) -> bool:
    for pat in globs:
        clean = pat.rstrip("/")
        if rel == clean or rel.startswith(clean + "/") or fnmatch.fnmatch(rel, pat):
            return True
    return False


def is_vendor_path(rel: str, extra_globs: Sequence[str]) -> bool:
    if any(p.lower() in VENDOR_DIRS for p in rel.split("/")[:-1]):
        return True
    return matches_any_glob(rel, extra_globs)


def read_text_safe(path: str) -> Optional[str]:
    try:
        if os.path.getsize(path) > MAX_FILE_BYTES:
            return None
        with open(path, "r", encoding="utf-8", errors="ignore") as fh:
            return fh.read()
    except OSError:
        return None


def walk_repo_files(repo: str) -> Tuple[List[str], bool]:
    out: List[str] = []
    for dirpath, dirnames, filenames in os.walk(repo):
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS and not d.startswith("build"))
        for fn in sorted(filenames):
            full = os.path.join(dirpath, fn)
            if os.path.islink(full):
                continue
            out.append(rel_posix(repo, full))
            if len(out) >= MAX_FILES:
                return out, True
    return out, False


def make_finding(
    rot_class: str, modality_slot: str, severity: str, rule_id: str,
    rel_file: str, line: int, symbol: str, message: str,
    suggested_bucket: str, evidence_metric: Dict[str, Any],
    repro_cmd: Optional[str] = None,
) -> Dict[str, Any]:
    fp = hashlib.sha256(f"{rule_id}|{rot_class}|{modality_slot}|{rel_file}|{symbol}|{line}".encode("utf-8")).hexdigest()[:12]
    cmd = repro_cmd or f"nl -ba {rel_file} | sed -n '{max(1, line - 4)},{line + 6}p'"
    return {
        "id": "", "fingerprint": fp, "rot_class": rot_class, "modality_slot": modality_slot,
        "severity": severity, "rule_id": rule_id, "file": rel_file, "line": line,
        "symbol": symbol, "message": message, "repro_cmd": cmd,
        "suggested_bucket": suggested_bucket, "bucket": suggested_bucket,
        "evidence_metric": evidence_metric, "disposition": None,
    }


def strip_c_comments_and_strings(text: str) -> str:
    out: List[str] = []
    i, n = 0, len(text)
    while i < n:
        ch, nxt = text[i], (text[i + 1] if i + 1 < n else "")
        if ch == "/" and nxt == "/":
            while i < n and text[i] != "\n":
                out.append(" ")
                i += 1
        elif ch == "/" and nxt == "*":
            out.extend((" ", " "))
            i += 2
            while i < n and not (text[i] == "*" and i + 1 < n and text[i + 1] == "/"):
                out.append("\n" if text[i] == "\n" else " ")
                i += 1
            if i < n:
                out.extend((" ", " "))
                i += 2
        elif ch in ('"', "'"):
            q = ch
            out.append(" ")
            i += 1
            while i < n and text[i] != q:
                if text[i] == "\\" and i + 1 < n:
                    out.extend(("\n" if text[i + 1] == "\n" else " ", " "))
                    i += 2
                else:
                    out.append("\n" if text[i] == "\n" else " ")
                    i += 1
            if i < n:
                out.append(" ")
                i += 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def _load_whitelist_ceilings(repo: str) -> Dict[str, int]:
    out: Dict[str, int] = {}
    for cand in ("arch_line_whitelist.json", "tools/arch_line_whitelist.json"):
        raw = read_text_safe(os.path.join(repo, cand))
        if not raw:
            continue
        try:
            data = json.loads(raw)
        except json.JSONDecodeError:
            continue
        items = data if isinstance(data, list) else data.get("files", data.get("entries", []))
        for it in (items if isinstance(items, list) else []):
            if isinstance(it, dict):
                p = str(it.get("path", "")).replace("\\", "/")
                ceil = it.get("audited_ceiling", it.get("max_lines"))
                if p and isinstance(ceil, int) and ceil > 0:
                    out[p] = ceil
    return out


def check_pha_core_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-CORE-01: Ratchet headroom exhaustion & >95% sibling cluster."""
    repo, files, cfg, active = ctx["repo"], ctx["files"], ctx["config"], ctx["active_slots"]
    lim = int(cfg.get("ratchet_headroom_lines", 10))
    wl, vend = _load_whitelist_ceilings(repo), cfg.get("vendored_paths", [])
    out: List[Dict[str, Any]] = []
    near: Dict[str, List[str]] = {}
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if ext not in FIVE_TIER_CEILINGS or is_test_path(rel) or is_vendor_path(rel, vend):
            continue
        slot = "ui_visible" if ext in UI_EXTS else "backend_cli"
        if slot not in active:
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if txt is None:
            continue
        loc = txt.count("\n") + (0 if txt.endswith("\n") or not txt else 1)
        ceil = wl.get(rel, FIVE_TIER_CEILINGS[ext])
        hr = ceil - loc
        if hr < 0:
            out.append(make_finding(
                ROT5, slot, "P1", "PHA-CORE-01", rel, loc, os.path.basename(rel),
                f"文件行数 {loc} 超出上限 {ceil}（超标 {-hr} 行）", "Act on",
                {"loc": loc, "ceiling": ceil, "headroom": hr},
            ))
        elif hr < lim:
            out.append(make_finding(
                ROT5, slot, "P2", "PHA-CORE-01", rel, loc, os.path.basename(rel),
                f"文件行数 {loc}/{ceil} 距棘轮上限不足 {lim} 行（余量 {hr}）", "Consider",
                {"loc": loc, "ceiling": ceil, "headroom": hr},
            ))
        if ceil > 0 and (loc / ceil) > 0.95:
            near.setdefault(os.path.dirname(rel) or ".", []).append(rel)
    for d, items in sorted(near.items()):
        if len(items) >= 3:
            slot = "ui_visible" if "ui_visible" in active and "backend_cli" not in active else "backend_cli"
            out.append(make_finding(
                ROT5, slot, "P2", "PHA-CORE-01", items[0], 1, d,
                f"目录 {d} 有 {len(items)} 个同级文件超过上限 95%，存在擦线集群风险", "Consider",
                {"dir": d, "files_above_95pct": len(items)}, repro_cmd=f"wc -l {' '.join(items[:5])}",
            ))
    return out


def check_pha_core_02(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-CORE-02: Structural comment-sicko contradictions (CS-1..CS-4)."""
    repo, files, active = ctx["repo"], ctx["files"], ctx["active_slots"]
    out: List[Dict[str, Any]] = []
    cs_specs = [
        ("CS-1", "P1", "Act on", re.compile(r"(thread-safe|reentrant|lock-free|线程安全)", re.I),
         re.compile(r"\b(localtime|gmtime|strtok|asctime|ctime|strerror|rand)\s*\("),
         "注释宣称线程安全/可重入，但紧邻代码调用非线程安全函数（CS-1）"),
        ("CS-2", "P2", "Consider", re.compile(r"\b(paused|stopped|disabled|idle)\b|已暂停", re.I),
         re.compile(r"\b(setInterval|requestAnimationFrame)\s*\(|\.\s*repeat\s*\(|animation\s*:[^;\n]*infinite"),
         "注释宣称已暂停/空闲，但紧邻代码仍存在无门控高频定时器或无限动画（CS-2）"),
        ("CS-3", "P1", "Act on", re.compile(r"(guarded|fail-closed|fatal|never\s+null|禁止吞错)", re.I),
         re.compile(r"catch\s*\([^)]*\)\s*\{\s*\}|except[^:]*:\s*pass\b"),
         "注释宣称严格防护/禁止吞错，但紧邻代码存在空异常吞错块（CS-3）"),
    ]
    re_cs4 = re.compile(r"\bsee\s+([A-Za-z0-9_./-]+\.[A-Za-z0-9]+):(\d+)")
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if ext not in CODE_EXTS or is_test_path(rel):
            continue
        slot = "ui_visible" if ext in UI_EXTS else "backend_cli"
        if slot not in active:
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt:
            continue
        lines = txt.splitlines()
        py_like = ext in (".py", ".sh")
        for idx, ln in enumerate(lines, 1):
            s = ln.strip()
            if py_like and s.startswith("#"):
                cmt = s.lstrip("#").strip()
            elif not py_like and s.startswith(("//", "/*", "*")):
                cmt = s.lstrip("/*").rstrip("*/").strip()
            else:
                continue
            nxt = "\n".join(x for x in lines[idx:idx + 25] if x.strip())
            for rcode, sev, bkt, rc_pat, bad_pat, msg in cs_specs:
                if rc_pat.search(cmt) and bad_pat.search(nxt):
                    out.append(make_finding(ROT2, slot, sev, "PHA-CORE-02", rel, idx, "COMMENT_CODE_CONTRADICTION", msg, bkt, {"rule": rcode, "code": "COMMENT_CODE_CONTRADICTION"}))
            for m in re_cs4.finditer(cmt):
                trel, tln = m.group(1), int(m.group(2))
                tfp = os.path.join(repo, trel)
                if not os.path.isfile(tfp):
                    out.append(make_finding(ROT2, slot, "P2", "PHA-CORE-02", rel, idx, "COMMENT_CODE_CONTRADICTION", f"注释引用路径不存在：{trel}:{tln}（CS-4）", "Noted", {"rule": "CS-4", "missing_ref": f"{trel}:{tln}"}))
                elif tln > len((read_text_safe(tfp) or "").splitlines()):
                    out.append(make_finding(ROT2, slot, "P2", "PHA-CORE-02", rel, idx, "COMMENT_CODE_CONTRADICTION", f"注释引用行号越界：{trel}:{tln}（CS-4）", "Noted", {"rule": "CS-4", "oob_ref": f"{trel}:{tln}"}))
    return out


def check_pha_be_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-BE-01: 0-caller production producers / test-only dead-wire scan."""
    repo, files, cfg = ctx["repo"], ctx["files"], ctx["config"]
    pub_globs, vend = cfg.get("public_api_globs", []), cfg.get("vendored_paths", [])
    be_exts = {".c", ".cc", ".cpp", ".py", ".go", ".rs", ".ts", ".js", ".mjs"}
    def_re = re.compile(r"^(?:export\s+(?:async\s+)?function\s+|def\s+|func\s+|(?:int|void|bool|bool_t|size_t)\s+)((?:ingest|emit|publish|dispatch|handle)[A-Za-z0-9_]{2,})\s*\(", re.M)
    defs: List[Tuple[str, int, str]] = []
    prod_parts: List[Tuple[str, str]] = []
    test_parts: List[str] = []
    for rel in files:
        if os.path.splitext(rel)[1].lower() not in be_exts or is_vendor_path(rel, vend):
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt:
            continue
        if is_test_path(rel):
            test_parts.append(txt)
            continue
        prod_parts.append((rel, txt))
        if matches_any_glob(rel, pub_globs):
            continue
        for m in def_re.finditer(txt):
            sym = m.group(1)
            if sym != "main" and not sym.startswith("_"):
                defs.append((rel, txt.count("\n", 0, m.start()) + 1, sym))
    test_blob = "\n".join(test_parts)
    out: List[Dict[str, Any]] = []
    for rel, lno, sym in defs:
        sre = re.compile(r"\b" + re.escape(sym) + r"\b")
        p_hits = sum(max(0, len(sre.findall(t)) - (1 if r == rel else 0)) for r, t in prod_parts)
        t_hits = len(sre.findall(test_blob))
        if p_hits == 0 and t_hits > 0:
            out.append(make_finding(ROT1, "backend_cli", "P1", "PHA-BE-01", rel, lno, sym, f"函数 {sym} 仅被测试调用（生产调用方=0，测试调用={t_hits}），存在假活死线风险", "Act on", {"prod_callers": 0, "test_callers": t_hits}))
        elif p_hits == 0:
            out.append(make_finding(ROT1, "backend_cli", "P2", "PHA-BE-01", rel, lno, sym, f"函数 {sym} 生产与测试调用方均为 0，疑似孤儿入口", "Consider", {"prod_callers": 0, "test_callers": 0}))
    return out


def check_pha_be_02(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-BE-02: Non-reentrant & unsafe C/C++ APIs across src + vendored."""
    repo, files, vend_globs = ctx["repo"], ctx["files"], ctx["config"].get("vendored_paths", [])
    api_re = re.compile(r"\b(" + "|".join(UNSAFE_C_APIS) + r")\s*\(")
    out: List[Dict[str, Any]] = []
    for rel in files:
        if os.path.splitext(rel)[1].lower() not in C_EXTS or is_test_path(rel):
            continue
        raw = read_text_safe(os.path.join(repo, rel))
        if not raw:
            continue
        cleaned = strip_c_comments_and_strings(raw)
        vend = is_vendor_path(rel, vend_globs)
        for m in api_re.finditer(cleaned):
            api = m.group(1)
            lno = cleaned.count("\n", 0, m.start()) + 1
            sev = "P0" if api in ("localtime", "gmtime", "strtok", "gets", "strcpy") else "P1"
            out.append(make_finding(
                ROT2, "backend_cli", sev, "PHA-BE-02", rel, lno, api,
                f"{'自带/三方库' if vend else '源码'}调用不安全或非线程安全函数 {api}()，建议替换为 {UNSAFE_C_APIS[api]}",
                "Act on", {"api": api, "vendored": vend, "safe_alt": UNSAFE_C_APIS[api]},
            ))
    return out


def check_pha_be_03(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-BE-03: Fail-open packaging scripts, pipefail SIGPIPE, missing sidecars."""
    repo, files, sidecars = ctx["repo"], ctx["files"], list(ctx["config"].get("sidecar_binaries", []))
    pkg_exts = {".sh", ".ps1", ".iss", ".nsi", ".wxs", ".yml", ".yaml"}
    re_or = re.compile(r"\b(cp|install|Copy-Item)\b[^\n]*\|\|\s*true\b")
    re_if = re.compile(r"if\s*\[\s*-f\s+[^\]]+\]\s*;?\s*then\b")
    re_pipe = re.compile(r"<<-?\s*['\"]?[A-Za-z_]+['\"]?[^\n]*\|\s*(head|grep\s+-q)\b")
    out: List[Dict[str, Any]] = []
    manifests: List[str] = []
    for rel in files:
        ext, low = os.path.splitext(rel)[1].lower(), rel.lower()
        if ext not in pkg_exts and not low.endswith(".entitlements"):
            continue
        is_pkg = ext in (".iss", ".nsi", ".wxs") or low.startswith(".github/workflows/") or any(k in low for k in ("pack", "build", "release", "install", "sign", "firewall", "entitlement"))
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt or not (is_pkg or low.endswith(".entitlements")):
            continue
        manifests.append(txt)
        if not is_pkg:
            continue
        for m in re_or.finditer(txt):
            or_true_tok = "||" + " true"
            out.append(make_finding(ROT3, "backend_cli", "P0", "PHA-BE-03", rel, txt.count("\n", 0, m.start()) + 1, "FP-1", f"打包/安装脚本使用 {or_true_tok} 吞掉产物复制失败（开环放行风险）", "Act on", {"rule": "FP-1"}))
        if ext == ".sh":
            if "set -euo pipefail" not in txt and "set -e" not in txt:
                out.append(make_finding(ROT3, "backend_cli", "P2", "PHA-BE-03", rel, 1, "FP-2", "Shell 打包/构建脚本缺少 set -euo pipefail 严格失败保护", "Consider", {"rule": "FP-2", "kind": "missing_pipefail"}))
            elif "pipefail" in txt:
                for m in re_pipe.finditer(txt):
                    out.append(make_finding(ROT3, "backend_cli", "P2", "PHA-BE-03", rel, txt.count("\n", 0, m.start()) + 1, "FP-2", "pipefail 下 heredoc 直连 head/grep -q 可能触发 SIGPIPE(141) 误断", "Consider", {"rule": "FP-2", "kind": "sigpipe_risk"}))
            for m in re_if.finditer(txt):
                if "cp " in txt[m.start():m.start() + 300] and "exit 1" not in txt[m.start():m.start() + 300]:
                    out.append(make_finding(ROT3, "backend_cli", "P1", "PHA-BE-03", rel, txt.count("\n", 0, m.start()) + 1, "FP-1", "条件复制产物缺少缺失时 fail-closed（else exit 1）保护", "Act on", {"rule": "FP-1", "kind": "optional_copy"}))
    mblob = "\n".join(manifests)
    for sc in sidecars:
        if sc and sc not in mblob:
            out.append(make_finding(ROT3, "backend_cli", "P0", "PHA-BE-03", ".dao-project-audit", 1, sc, f"声明的副进程/辅助二进制 {sc} 未出现在打包/防火墙/签名清单中（FP-3）", "Act on", {"rule": "FP-3", "sidecar": sc}, repro_cmd=f"git grep -n '{sc}'"))
    return out


def check_pha_be_04(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-BE-04: Silent error swallow / BUSY early-return without log or propagate."""
    repo, files, vend = ctx["repo"], ctx["files"], ctx["config"].get("vendored_paths", [])
    re_empty = re.compile(r"catch\s*\([^)]*\)\s*\{\s*\}|except(?:\s+[^:]+)?:\s*pass\b")
    re_busy = re.compile(r"if\s*\(([^\n]*(?:BUSY|EAGAIN|TIMEOUT|ERR_)[^\n]*)\)\s*\{\s*(?:return\s*(?:0|true|DM_OK|void)?\s*;|continue\s*;)\s*\}")
    re_ok_guard = re.compile(
        r"(?:==\s*(?:[A-Z0-9_]*_OK|DM_OK|DC_ERR_OK|0|true|True|DM_TRUE)\b"
        r"|\b(?:[A-Z0-9_]*_OK|DM_OK|DC_ERR_OK|0|true|True|DM_TRUE)\s*==)"
    )
    out: List[Dict[str, Any]] = []
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if ext not in CODE_EXTS or ext in (".css", ".scss") or is_test_path(rel) or is_vendor_path(rel, vend):
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt:
            continue
        for m in re_busy.finditer(txt):
            if re_ok_guard.search(m.group(1)):
                continue
            out.append(make_finding(ROT3, "backend_cli", "P1", "PHA-BE-04", rel, txt.count("\n", 0, m.start()) + 1, "silent_busy_return", "命中 BUSY/EAGAIN/TIMEOUT/ERR 分支后静默返回或跳过，未记录日志、重入队或上抛错误", "Act on", {"kind": "busy_silent_swallow"}))
        for m in re_empty.finditer(txt):
            out.append(make_finding(ROT3, "backend_cli", "P2", "PHA-BE-04", rel, txt.count("\n", 0, m.start()) + 1, "empty_catch", "存在空异常捕获块（静默吞错），请确认是否应记录日志或向上传播", "Consider", {"kind": "empty_catch"}))
    return out


def check_pha_be_05(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-BE-05: Raw local numeric PK serialized in sync/cluster/wire payloads."""
    repo, files, cfg = ctx["repo"], ctx["files"], ctx["config"]
    sync_globs = cfg.get("sync_payload_globs", [])
    pk_fields = list(cfg.get("forbidden_local_pk_fields", ["local_id", "rowid", "sqlite_id"]))
    from_cfg = "forbidden_local_pk_fields" in cfg or bool(sync_globs)
    pk_re = re.compile(r'["\'](' + "|".join(re.escape(k) for k in pk_fields) + r')["\']')
    canon_re = re.compile(r'["\'](?:uid|uuid|global_id|canonical_id)["\']')
    out: List[Dict[str, Any]] = []
    for rel in files:
        if is_test_path(rel) or os.path.splitext(rel)[1].lower() not in CODE_EXTS:
            continue
        is_sync = matches_any_glob(rel, sync_globs) if sync_globs else any(k in rel.lower() for k in ("sync", "cluster", "proto", "wire"))
        if not is_sync:
            continue
        txt = read_text_safe(os.path.join(repo, rel)) or ""
        for m in pk_re.finditer(txt):
            if not canon_re.search(txt[max(0, m.start() - 160):m.end() + 160]):
                out.append(make_finding(
                    ROT2, "backend_cli", "P1" if from_cfg else "P2", "PHA-BE-05", rel,
                    txt.count("\n", 0, m.start()) + 1, m.group(1),
                    f"同步/协议载荷序列化本地主键字段 {m.group(1)} 且邻近缺少规范全局 ID（uid/uuid/global_id）",
                    "Act on" if from_cfg else "Consider", {"pk_field": m.group(1), "configured": from_cfg},
                ))
    return out


def check_pha_ui_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-01: 0-listener native->UI bridge events & 0-consumer UI stores."""
    repo, files = ctx["repo"], ctx["files"]
    emit_re = re.compile(r"(?:emit[A-Za-z0-9_]*ToJS|webContents\.send|invokeMethod|EventChannel)\s*\(\s*['\"]([A-Za-z0-9_.:/-]+)['\"]")
    store_re = re.compile(r"export\s+(?:const|let|function)\s+([A-Za-z0-9_]*Store|create[A-Za-z0-9_]*Store)\b")
    emits: List[Tuple[str, int, str]] = []
    stores: List[Tuple[str, int, str]] = []
    ui_texts: List[Tuple[str, str]] = []
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if is_test_path(rel) or ext not in CODE_EXTS:
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt:
            continue
        for m in emit_re.finditer(txt):
            emits.append((rel, txt.count("\n", 0, m.start()) + 1, m.group(1)))
        if ext in UI_EXTS:
            ui_texts.append((rel, txt))
            for m in store_re.finditer(txt):
                stores.append((rel, txt.count("\n", 0, m.start()) + 1, m.group(1)))
    ui_all = "\n".join(t for _, t in ui_texts)
    out: List[Dict[str, Any]] = []
    for rel, lno, ch in emits:
        if not re.search(r"(?:ipcRenderer\.on|addEventListener|setMethodCallHandler|on\s*\()[^\n]*['\"]" + re.escape(ch) + r"['\"]", ui_all):
            out.append(make_finding(ROT1, "ui_visible", "P1", "PHA-UI-01", rel, lno, ch, f"原生/后端向 UI 派发事件 {ch}，但前端未发现对应监听方（0-listener 断桥）", "Act on", {"channel": ch, "listeners": 0}))
    for rel, lno, sn in stores:
        pat = re.compile(r"\b" + re.escape(sn) + r"\b")
        if sum(len(pat.findall(t)) for r, t in ui_texts if r != rel) == 0:
            out.append(make_finding(ROT1, "ui_visible", "P2", "PHA-UI-01", rel, lno, sn, f"导出 UI 状态仓 {sn} 未在其他前端生产文件中被消费", "Consider", {"store": sn, "consumers": 0}))
    return out


def check_pha_ui_02(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-02: Stateful UI store registration in account-switch/logout purge hook."""
    repo, files, cfg = ctx["repo"], ctx["files"], ctx["config"]
    decl_re = re.compile(r"(?:export\s+(?:const|let)\s+([A-Za-z0-9_]+)\s*=\s*(?:writable|defineStore|create)\s*\(|class\s+([A-Za-z0-9_]+)\s+extends\s+(?:ChangeNotifier|StateNotifier)\b)")
    purge = cfg.get("purge_registry_file", "")
    stores: List[Tuple[str, int, str]] = []
    for rel in files:
        if is_test_path(rel) or os.path.splitext(rel)[1].lower() not in UI_EXTS:
            continue
        if not purge and any(k in rel.lower() for k in ("purge", "resetall", "logout")):
            purge = rel
        txt = read_text_safe(os.path.join(repo, rel)) or ""
        for m in decl_re.finditer(txt):
            stores.append((rel, txt.count("\n", 0, m.start()) + 1, m.group(1) or m.group(2)))
    if not stores:
        return []
    if not purge or not os.path.isfile(os.path.join(repo, purge)):
        return [make_finding(ROT2, "ui_visible", "P2", "PHA-UI-02", stores[0][0], stores[0][1], "purge_registry", f"检测到 {len(stores)} 个前端状态仓，但未发现切号/登出集中清理注册表（单用户应用可记备查）", "Noted", {"store_count": len(stores), "purge_registry": None})]
    ptxt = read_text_safe(os.path.join(repo, purge)) or ""
    return [
        make_finding(ROT2, "ui_visible", "P1", "PHA-UI-02", rel, lno, sym, f"状态仓 {sym} 未在切号/登出清理注册表 {purge} 中登记，存在跨账号串数据风险", "Act on", {"store": sym, "purge_registry_file": purge})
        for rel, lno, sym in stores if rel != purge and not re.search(r"\b" + re.escape(sym) + r"\b", ptxt)
    ]


def check_pha_ui_03(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-03: Unscoped global CSS collisions, z-index>=9000, title over popover."""
    repo, files = ctx["repo"], ctx["files"]
    sel_files: Dict[str, List[Tuple[str, int]]] = {}
    z_re = re.compile(r"z-index\s*:\s*(\d+)")
    pop_re = re.compile(r"<[^>]*(?:popover|tooltip)[^>]*\btitle\s*=", re.I)
    out: List[Dict[str, Any]] = []
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if is_test_path(rel) or ext not in UI_EXTS:
            continue
        txt = read_text_safe(os.path.join(repo, rel))
        if not txt:
            continue
        if ext in (".css", ".scss") or ":global(" in txt:
            for sel in GENERIC_CSS:
                m = re.search(r"(?:^|[\s,{])" + re.escape(sel) + r"(?=\s*[{,:])", txt, re.M)
                if m:
                    sel_files.setdefault(sel, []).append((rel, txt.count("\n", 0, m.start()) + 1))
        for m in z_re.finditer(txt):
            zv = int(m.group(1))
            if zv >= 9000:
                out.append(make_finding(ROT4, "ui_visible", "P2", "PHA-UI-03", rel, txt.count("\n", 0, m.start()) + 1, f"z-index:{zv}", f"发现未分层超高 z-index ({zv})，易导致弹窗与浮层互相遮挡", "Consider", {"z_index": zv}))
        for m in pop_re.finditer(txt):
            out.append(make_finding(ROT4, "ui_visible", "P2", "PHA-UI-03", rel, txt.count("\n", 0, m.start()) + 1, "native_title_popover", "自定义浮层/提示组件混用原生 HTML title 属性，易触发双浮层重叠", "Consider", {"kind": "title_over_popover"}))
    for sel, locs in sorted(sel_files.items()):
        if len(locs) >= 2:
            bkt = "Act on" if sel in (".modal", ".overlay") else "Consider"
            out.append(make_finding(ROT4, "ui_visible", "P1" if bkt == "Act on" else "P2", "PHA-UI-03", locs[0][0], locs[0][1], sel, f"无作用域通用 CSS 选择器 {sel} 在 {len(locs)} 个文件中重复定义，存在全局样式串扰", bkt, {"selector": sel, "files": [f for f, _ in locs[:5]]}))
    return out


def check_pha_ui_04(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-04: Idle 60fps infinite animations / unpaused Flutter repeat / tight timers."""
    repo, files = ctx["repo"], ctx["files"]
    re_anim = re.compile(r"animation\s*:[^;\n]*\binfinite\b")
    re_flut = re.compile(r"AnimationController\b[\s\S]{0,200}\.repeat\s*\(")
    re_tmr = re.compile(r"setInterval\s*\([^,]+,\s*(\d+)\s*\)")
    out: List[Dict[str, Any]] = []
    for rel in files:
        ext = os.path.splitext(rel)[1].lower()
        if is_test_path(rel) or ext not in UI_EXTS:
            continue
        txt = read_text_safe(os.path.join(repo, rel)) or ""
        if "prefers-reduced-motion" not in txt:
            for m in re_anim.finditer(txt):
                out.append(make_finding(ROT4, "ui_visible", "P1", "PHA-UI-04", rel, txt.count("\n", 0, m.start()) + 1, "infinite_css_animation", "存在无条件 infinite CSS 动画且缺少 prefers-reduced-motion 降载守卫，空载持续消耗合成帧", "Act on", {"kind": "css_infinite"}))
        if ext == ".dart" and "WidgetsBindingObserver" not in txt and "TickerMode" not in txt:
            for m in re_flut.finditer(txt):
                out.append(make_finding(ROT4, "ui_visible", "P1", "PHA-UI-04", rel, txt.count("\n", 0, m.start()) + 1, "flutter_unpaused_repeat", "Flutter AnimationController.repeat() 缺少生命周期/可见性暂停守卫，易致空载发热", "Act on", {"kind": "flutter_repeat"}))
        for m in re_tmr.finditer(txt):
            ms = int(m.group(1))
            if ms < 50:
                out.append(make_finding(ROT4, "ui_visible", "P1", "PHA-UI-04", rel, txt.count("\n", 0, m.start()) + 1, f"setInterval_{ms}ms", f"前端存在高频 {ms}ms (<50ms) 定时器循环，空载可能引发 CPU/合成器高占用", "Act on", {"interval_ms": ms}))
    return out


def _flatten_keys(obj: Any, prefix: str = "") -> Set[str]:
    keys: Set[str] = set()
    if isinstance(obj, dict):
        for k, v in obj.items():
            if not k.startswith("@"):
                full = f"{prefix}.{k}" if prefix else str(k)
                keys |= (_flatten_keys(v, full) if isinstance(v, dict) else {full})
    return keys


def check_pha_ui_05(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-05: Locale/i18n JSON/ARB key parity across locales."""
    repo, files = ctx["repo"], ctx["files"]
    locs: List[Tuple[str, Set[str]]] = []
    for rel in files:
        low = rel.lower()
        if is_test_path(rel) or not ((low.endswith(".json") and any(k in low for k in ("locales/", "i18n/"))) or low.endswith(".arb")):
            continue
        raw = read_text_safe(os.path.join(repo, rel))
        if not raw:
            continue
        try:
            parsed = json.loads(raw)
        except json.JSONDecodeError:
            continue
        if isinstance(parsed, dict):
            locs.append((rel, _flatten_keys(parsed)))
    if len(locs) < 2:
        return []
    union = set().union(*(ks for _, ks in locs))
    out: List[Dict[str, Any]] = []
    for idx, (rel, ks) in enumerate(locs):
        miss = sorted(union - ks)
        if miss:
            is_def = idx == 0 or "en" in os.path.basename(rel).lower()
            out.append(make_finding(ROT2, "ui_visible", "P1" if is_def else "P2", "PHA-UI-05", rel, 1, os.path.basename(rel), f"多语言资源 {rel} 缺失 {len(miss)} 个键（示例：{', '.join(miss[:3])}）", "Act on" if is_def else "Consider", {"missing_count": len(miss), "sample_missing": miss[:5]}))
    return out


def check_pha_ui_opt_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-UI-OPT-01: Opt-in P2 Bombadil CDP crawl (OFF by default)."""
    if not ctx.get("enable_bombadil"):
        return []
    url = ctx.get("cdp_url") or ctx.get("app_url")
    if not url:
        return [make_finding(ROT4, "ui_visible", "P2", "PHA-UI-OPT-01", ".", 1, "bombadil_missing_url", "已启用 --enable-bombadil 但未提供 --cdp-url 或 --app-url，跳过桌面/Web CDP 探索", "Noted", {"status": "SKIPPED_MISSING_URL", "blindspot": "desktop/web CDP only"}, repro_cmd="dao-code project-audit --repo . --enable-bombadil --cdp-url http://127.0.0.1:9222")]
    try:
        found = subprocess.run(["bombadil", "--version"], capture_output=True, text=True, timeout=5, check=False).returncode == 0
    except OSError:
        found = False
    if not found:
        return [make_finding(ROT4, "ui_visible", "P2", "PHA-UI-OPT-01", ".", 1, "SKIPPED_TOOL_MISSING", "本机未安装 bombadil，已按优雅降级跳过（仅覆盖桌面/Web CDP，不覆盖原生移动与多机集群）", "Noted", {"status": "SKIPPED_TOOL_MISSING", "deny_selectors": list(BOMB_DENY)}, repro_cmd="bombadil --version")]
    ts = min(90, max(5, int(ctx.get("exploratory_timeout_sec", 90))))
    deny = "|".join(BOMB_DENY)
    try:
        res = subprocess.run(["bombadil", "--url", str(url), "--deny-selectors", deny, "--timeout", str(ts)], capture_output=True, text=True, timeout=ts + 5, check=False)
        if res.returncode != 0:
            return [make_finding(ROT4, "ui_visible", "P2", "PHA-UI-OPT-01", ".", 1, "bombadil_issue", f"Bombadil 有界探索检出未处理前端异常或死控件（exit={res.returncode}），请 QC 复现", "Consider", {"exit_code": res.returncode, "timeout_sec": ts}, repro_cmd=f"bombadil --url {url} --timeout {ts}")]
    except (OSError, subprocess.TimeoutExpired):
        return [make_finding(ROT4, "ui_visible", "P2", "PHA-UI-OPT-01", ".", 1, "bombadil_timeout", f"Bombadil 探索超时（>{ts}s）已自动止损", "Noted", {"status": "TIMEOUT", "timeout_sec": ts}, repro_cmd=f"bombadil --url {url} --timeout {ts}")]
    return []


def check_pha_hw_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-HW-01: Debug-vs-Release build-variant parity & side-effecting assert."""
    repo, files = ctx["repo"], ctx["files"]
    dbg, rel_set, out = {}, set(), []
    re_sa = re.compile(r"\bassert\s*\([^;\n]*(?:\+\+|--|=[^=]|write|delete|send|enqueue)")
    for rel in files:
        if "/src/debug/" in "/" + rel:
            dbg[("/" + rel).split("/src/debug/", 1)[1]] = rel
        elif "/src/release/" in "/" + rel:
            rel_set.add(("/" + rel).split("/src/release/", 1)[1])
        if os.path.splitext(rel)[1].lower() in (".kt", ".java", ".swift", ".m", ".mm", ".dart", ".c", ".cpp") and not is_test_path(rel):
            txt = read_text_safe(os.path.join(repo, rel)) or ""
            for m in re_sa.finditer(txt):
                out.append(make_finding(ROT4, "device_hw", "P1", "PHA-HW-01", rel, txt.count("\n", 0, m.start()) + 1, "assert_side_effect", "assert() 表达式含副作用调用，Release 构建关闭断言后行为将静默分叉", "Act on", {"kind": "assert_side_effect"}))
    for suf, drel in sorted(dbg.items()):
        if suf not in rel_set:
            out.append(make_finding(ROT4, "device_hw", "P1", "PHA-HW-01", drel, 1, os.path.basename(drel), f"Debug 专属覆盖文件 {drel} 缺少对应 src/release/{suf} 对等实现", "Act on", {"debug_file": drel, "expected_release": f"src/release/{suf}"}))
    return out


def check_pha_hw_02(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-HW-02: Native media/surface acquire-release pairing & OS permission manifests."""
    repo, files = ctx["repo"], ctx["files"]
    pairs = [
        ("MediaCodec.create", "release", "MediaCodec"), ("SurfaceTexture", "release", "SurfaceTexture"),
        ("CVPixelBufferLockBaseAddress", "CVPixelBufferUnlockBaseAddress", "CVPixelBuffer"),
        ("startRunning", "stopRunning", "AVCaptureSession"),
    ]
    mtxt = "\n".join(read_text_safe(os.path.join(repo, r)) or "" for r in files if os.path.basename(r) in ("AndroidManifest.xml", "Info.plist") or r.endswith(".entitlements"))
    out: List[Dict[str, Any]] = []
    for rel in files:
        if os.path.splitext(rel)[1].lower() not in (".kt", ".java", ".swift", ".m", ".mm") or is_test_path(rel):
            continue
        txt = read_text_safe(os.path.join(repo, rel)) or ""
        for acq, rtok, lbl in pairs:
            if acq in txt and rtok not in txt:
                out.append(make_finding(ROT3, "device_hw", "P1", "PHA-HW-02", rel, txt.count("\n", 0, txt.find(acq)) + 1, lbl, f"原生硬件/媒体句柄 {lbl} 仅见获取（{acq}）未见配对释放（{rtok}）", "Act on", {"acquire": acq, "missing_release": rtok}))
        if "AVCaptureDevice" in txt and mtxt and "NSCameraUsageDescription" not in mtxt:
            out.append(make_finding(ROT3, "device_hw", "P1", "PHA-HW-02", rel, 1, "NSCameraUsageDescription", "调用原生相机接口但 Info.plist 缺少 NSCameraUsageDescription 权限声明", "Act on", {"missing_permission": "NSCameraUsageDescription"}))
    return out


def check_pha_hw_03(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-HW-03: Static hardware checklist or bounded --device-probe (honest BLOCKED_HW)."""
    if not ctx.get("device_probe"):
        return [make_finding(ROT4, "device_hw", "P2", "PHA-HW-03", ".", 1, "hw_runtime_checklist", "静态模式未执行实机探针；需实机核验时请加 --device-probe（空载/忙时 CPU、帧率、温升与退出后 0 孤儿进程）", "Noted", {"status": "STATIC_ONLY"}, repro_cmd="dao-code project-audit --repo . --modality device_hw --device-probe --json")]
    try:
        res = subprocess.run(["adb", "devices"], capture_output=True, text=True, timeout=15, check=False)
        devs = [ln for ln in res.stdout.splitlines()[1:] if ln.strip() and "\tdevice" in ln]
        if res.returncode != 0 or not devs:
            return [make_finding(ROT4, "device_hw", "P2", "PHA-HW-03", ".", 1, "BLOCKED_HW", "未检测到在线真机设备（BLOCKED_HW），禁止伪造真机通过", "Noted", {"status": "BLOCKED_HW", "attached_devices": 0}, repro_cmd="adb devices")]
    except (OSError, subprocess.TimeoutExpired):
        return [make_finding(ROT4, "device_hw", "P2", "PHA-HW-03", ".", 1, "BLOCKED_HW", "真机探针工具不可用或超时（BLOCKED_HW），禁止伪造真机通过", "Noted", {"status": "BLOCKED_HW"}, repro_cmd="adb devices")]
    return []


def check_pha_doc_01(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-DOC-01: Broken file:line citations in docs (dao-code drift-check or stdlib fallback)."""
    repo, files, cfg = ctx["repo"], ctx["files"], ctx["config"]
    dpaths = cfg.get("doc_paths", ["README.md", "CONSTRAINTS.md", "AGENTS.md", "docs"])
    docs = [r for r in files if r.endswith(".md") and any(r == p or r.startswith(p.rstrip("/") + "/") for p in dpaths)]
    if not docs:
        return []
    dc_bin = ctx.get("dao_code_bin")
    if dc_bin:
        cmd = [dc_bin, "--json", "drift-check", "--repo", repo]
        for d in docs[:20]:
            cmd.extend(["--doc", os.path.join(repo, d)])
        try:
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=15, check=False)
            if proc.returncode in (0, 1) and proc.stdout.strip().startswith("{"):
                parsed = json.loads(proc.stdout)
                return [
                    make_finding(
                        ROT2, "docs_rules", "P1" if str(it.get("doc", "")).endswith(("CONSTRAINTS.md", "AGENTS.md")) else "P2",
                        "PHA-DOC-01", str(it.get("doc", docs[0])).replace("\\", "/"),
                        int(it.get("doc_line", it.get("line", 1))),
                        str(it.get("target", "doc_ref")),
                        str(it.get("detail", it.get("message", "文档引用路径或行号已失效"))),
                        "Act on" if str(it.get("doc", "")).endswith(("CONSTRAINTS.md", "AGENTS.md")) else "Consider",
                        {"delegated": "dao-code drift-check"},
                    )
                    for it in parsed.get("findings", parsed.get("drifts", []))
                ]
        except (OSError, subprocess.TimeoutExpired, json.JSONDecodeError):
            pass
    ref_re = re.compile(r"`([A-Za-z0-9_./-]+\.[A-Za-z0-9]+):(\d+)`")
    out: List[Dict[str, Any]] = []
    for rel in docs:
        txt = read_text_safe(os.path.join(repo, rel)) or ""
        is_rule = rel.endswith(("CONSTRAINTS.md", "AGENTS.md"))
        sev, bkt = ("P1", "Act on") if is_rule else ("P2", "Consider")
        for m in ref_re.finditer(txt):
            tgt, tln = m.group(1), int(m.group(2))
            if tgt.startswith(("http", "file", "<")):
                continue
            tfp, lno = os.path.join(repo, tgt), txt.count("\n", 0, m.start()) + 1
            if not os.path.isfile(tfp):
                out.append(make_finding(ROT2, "docs_rules", sev, "PHA-DOC-01", rel, lno, f"{tgt}:{tln}", f"文档引用的目标文件不存在：{tgt}:{tln}", bkt, {"missing_file": tgt}))
            elif tln > len((read_text_safe(tfp) or "").splitlines()):
                out.append(make_finding(ROT2, "docs_rules", sev, "PHA-DOC-01", rel, lno, f"{tgt}:{tln}", f"文档引用行号超出目标文件总行数：{tgt}:{tln}", bkt, {"oob_line": tln}))
    return out


def check_pha_doc_02(ctx: Dict[str, Any]) -> List[Dict[str, Any]]:
    """PHA-DOC-02: Stale documented --flags & CONSTRAINTS vs whitelist ceiling conflict."""
    repo, files, cfg = ctx["repo"], ctx["files"], ctx["config"]
    dpaths = cfg.get("doc_paths", ["README.md", "CONSTRAINTS.md", "docs"])
    code_blob = "\n".join(read_text_safe(os.path.join(repo, r)) or "" for r in files if os.path.splitext(r)[1].lower() in CODE_EXTS and not is_test_path(r))
    flag_re = re.compile(r"`(--[a-z][a-z0-9-]{2,})`")
    out: List[Dict[str, Any]] = []
    if code_blob:
        for rel in files:
            if not rel.endswith(".md") or not any(rel == p or rel.startswith(p.rstrip("/") + "/") for p in dpaths):
                continue
            txt, seen = read_text_safe(os.path.join(repo, rel)) or "", set()
            for m in flag_re.finditer(txt):
                fl = m.group(1)
                if fl not in seen and fl not in ("--help", "--version", "--json") and fl not in code_blob:
                    seen.add(fl)
                    out.append(make_finding(ROT2, "docs_rules", "P2", "PHA-DOC-02", rel, txt.count("\n", 0, m.start()) + 1, fl, f"文档记录参数 {fl} 未在仓库源码中找到定义，可能已过期", "Consider", {"stale_flag": fl}))
    wl, cfp = _load_whitelist_ceilings(repo), os.path.join(repo, "CONSTRAINTS.md")
    if wl and os.path.isfile(cfp):
        ctxt = read_text_safe(cfp) or ""
        for p, ceil in wl.items():
            m = re.search(re.escape(p) + r"[^\n]{0,40}?(\d{3,4})\s*(?:L|行|lines)", ctxt)
            if m and int(m.group(1)) != ceil:
                out.append(make_finding(ROT2, "docs_rules", "P2", "PHA-DOC-02", "CONSTRAINTS.md", ctxt.count("\n", 0, m.start()) + 1, p, f"CONSTRAINTS.md 行数上限 ({m.group(1)}) 与白名单配置 ({ceil}) 不一致", "Consider", {"doc_cap": int(m.group(1)), "whitelist_cap": ceil}))
    return out


CHECK_REGISTRY: Dict[str, List[Callable[[Dict[str, Any]], List[Dict[str, Any]]]]] = {
    "_core": [check_pha_core_01, check_pha_core_02],
    "backend_cli": [check_pha_be_01, check_pha_be_02, check_pha_be_03, check_pha_be_04, check_pha_be_05],
    "ui_visible": [check_pha_ui_01, check_pha_ui_02, check_pha_ui_03, check_pha_ui_04, check_pha_ui_05, check_pha_ui_opt_01],
    "device_hw": [check_pha_hw_01, check_pha_hw_02, check_pha_hw_03],
    "docs_rules": [check_pha_doc_01, check_pha_doc_02],
}
