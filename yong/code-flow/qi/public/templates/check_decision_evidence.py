#!/usr/bin/env python3
"""Deterministic structural checker for dao-decision-v1 registries & evidence.

Validates R01-R17 using Python >= 3.9 stdlib only (read-only, zero subprocess,
eval, exec, or network). P0 structural invariants run here; P1 semantic clarity
(no VAGUE word-list) and prototype/build-manifest isolation (QA-B1) belong to
independent QC/QA and human review.
"""
import argparse, datetime, hashlib, json, math, re, sys
from pathlib import Path

SCHEMA_VERSION = "dao-decision-v1"
PR_RE = re.compile(r"^principle:PR-[0-9]{2,4}$")
O_RE = re.compile(r"^goal:O-[0-9]{2,4}$")
GJ_RE = re.compile(r"^journey:GJ-[0-9]{2,4}$")
INLINE_ID_RE = re.compile(r"(?<![A-Za-z0-9_])(principle:PR-[0-9]{2,4}|goal:O-[0-9]{2,4}|journey:GJ-[0-9]{2,4})(?![A-Za-z0-9_-])")
SHA_RE, DATE_RE = re.compile(r"^[0-9a-f]{64}$"), re.compile(r"^[0-9]{4}-[0-9]{2}-[0-9]{2}$")
TODO_RE = re.compile(r"(?<![A-Za-z0-9_])(?:TODO|TBD|FIXME)(?![A-Za-z0-9_])", re.IGNORECASE)
DEC_FENCE_RE = re.compile(r"(?m)^[ \t]*([`~]{3,})[ \t]*(?:json[ \t]+)?dao-decision-v1[ \t]*\r?\n([\s\S]*?)^[ \t]*\1[ \t]*$")
STRIP_RES = (
    re.compile(r"(?m)^[ \t]*([`~]{3,})[^\n]*\n[\s\S]*?^[ \t]*\1[ \t]*$"),
    re.compile(r"<!--[\s\S]*?-->"),
    re.compile(r"`[^`\n]+`"),
    re.compile(r"(?m)^[ \t]*[-*+][ \t]+\[[ \t]\][ \t]+.*$"),
)

PH_SET = frozenset({"", "...", "\u2026", "-", "?", "none", "n/a", "na", "tbd", "todo", "fixme", "yyyy-mm-dd", "\u65e0", "\u6682\u65e0", "\u5f85\u5b9a"})
PR_ST, O_ST, GJ_ST = frozenset({"active", "retired", "superseded"}), frozenset({"active", "baseline_pending", "met", "retired", "superseded"}), frozenset({"active", "retired_approved"})
DIRS, VERDICTS = frozenset({"up", "down"}), frozenset({"adopt", "adapt", "reject", "ask"})
MODES = frozenset({"none", "greenfield_fact_only", "desk_principle_reject", "reversible_cleanup_no_direct_goal"})

E_AMB, E_ID, E_DUP, E_UNK, E_RET = "AMBIGUOUS_REGISTRY_SOURCE", "INVALID_TYPED_ID", "DUPLICATE_ID", "UNKNOWN_TYPED_ID", "RETIRED_ID_REUSED"
E_PH, E_NUM, E_DATE, E_GR, E_ORD = "UNFILLED_PLACEHOLDER", "NON_FINITE_NUMBER", "INVALID_DATE", "MISSING_GUARDRAIL", "PRE_TASK_ORDER_VIOLATION"
E_SNAP, E_REV, E_TH, E_GJ, E_MODE = "REGISTRY_SNAPSHOT_MISMATCH", "INVALID_APPROVED_REVISION", "PRE_REGISTERED_THRESHOLD_MISSING_OR_TAMPERED", "UNAPPROVED_JOURNEY_REMOVAL", "INVALID_EXEMPTION_COMBINATION"


def compute_canonical_sha256(obj) -> str:
    return hashlib.sha256(json.dumps(obj, sort_keys=True, ensure_ascii=False, separators=(",", ":")).encode("utf-8")).hexdigest()


compute_registry_sha256 = compute_canonical_sha256


def extract_inline_typed_ids(text: str) -> set:
    if not isinstance(text, str) or not text:
        return set()
    for rx in STRIP_RES:
        text = rx.sub("", text)
    return set(INLINE_ID_RE.findall(text))


def _is_int(v): return isinstance(v, int) and not isinstance(v, bool)
def _is_num(v): return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(v)
def _is_ph(v): return not isinstance(v, str) or v.strip().lower() in PH_SET
def _has_todo(v): return isinstance(v, str) and bool(TODO_RE.search(v))


def _parse_date(v):
    if not isinstance(v, str) or not DATE_RE.match(v):
        return None
    try:
        return datetime.date.fromisoformat(v)
    except ValueError:
        return None


class _Col:
    def __init__(self, as_of):
        self.as_of, self.errors, self.warnings = as_of, [], []
        self.unverifiable = self.pending_human = False
        self.delivery_cleared = True

    def err(self, code, path, msg="invalid"):
        self.errors.append({"code": code, "path": path, "message": msg})

    def warn(self, code, path, msg):
        self.warnings.append({"code": code, "path": path, "message": msg})

    def unv(self, path, msg):
        self.unverifiable = True
        self.err("UNVERIFIABLE_INPUT", path, msg)

    def req_text(self, val, path, code=E_PH):
        if _is_ph(val):
            self.err(code, path, "placeholder")
            return False
        if _has_todo(val):
            self.err(E_PH, path, "TODO")
            return False
        return True

    def req_pos(self, val, path):
        if not _is_int(val) or val < 1:
            self.err(E_NUM, path, "int>=1")
            return False
        return True


def _read_json(path, label, col):
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        col.unv(label, str(exc))
        return None
    if not isinstance(data, dict) or data.get("schema") != SCHEMA_VERSION:
        col.unv(label + ".schema", "schema!=dao-decision-v1")
        return None
    return data


def _load_doc(doc_p, allow_ext, col):
    try:
        text = doc_p.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as exc:
        col.unv("--doc", str(exc))
        return None, None, None, ""
    blocks = DEC_FENCE_RE.findall(text)
    if len(blocks) != 1:
        col.err(E_AMB, "--doc", "multiple") if len(blocks) >= 2 else col.unv("--doc", "missing")
        return None, None, None, text
    try:
        data = json.loads(blocks[0][1])
    except json.JSONDecodeError as exc:
        col.unv("--doc", str(exc))
        return None, None, None, text
    if not isinstance(data, dict) or data.get("schema") != SCHEMA_VERSION:
        col.unv("--doc.schema", "invalid")
        return None, None, None, text
    if "registry_ref" in data:
        ref = data["registry_ref"]
        if _is_ph(ref):
            col.err(E_PH, "doc.registry_ref")
            return None, None, None, text
        rp, base = Path(ref), doc_p.parent.resolve()
        target = (base / rp).resolve()
        if not allow_ext and (rp.is_absolute() or ".." in rp.parts or base not in (target, *target.parents)):
            col.err(E_AMB, "doc.registry_ref", "traversal")
            return None, None, None, text
        return _read_json(target, "doc.registry_ref", col), data.get("pre_task"), data.get("evidence"), text
    if "registry" in data:
        return (data["registry"], data.get("pre_task"), data.get("evidence"), text) if isinstance(data["registry"], dict) else (col.unv("--doc.registry", "object"), None, None, text)
    return data, None, None, text


def _load_inputs(args, col):
    reg = pre = ev = None
    prose, srcs = "", 0
    if args.bundle:
        b = _read_json(Path(args.bundle), "--bundle", col)
        if b is not None:
            if "registry" in b:
                srcs += 1
                reg = b["registry"] if isinstance(b["registry"], dict) else col.unv("--bundle.registry", "object")
            pre, ev = b.get("pre_task"), b.get("evidence")
            prose = b["doc_prose"] if isinstance(b.get("doc_prose"), str) else prose
    if args.doc:
        dr, dp, de, prose = _load_doc(Path(args.doc), args.allow_external_ref, col)
        if dr is not None:
            srcs += 1
            reg = reg or dr
        pre, ev = (dp if pre is None else pre), (de if ev is None else ev)
    if args.registry:
        srcs += 1
        reg = reg or _read_json(Path(args.registry), "--registry", col)
    if srcs >= 2:
        col.err(E_AMB, "inputs", "conflicting")
    if args.pre_task:
        pre = _read_json(Path(args.pre_task), "--pre-task", col)
    if args.evidence:
        ev = _read_json(Path(args.evidence), "--evidence", col)
    if ev is not None and (pre is None or reg is None):
        col.unv("--evidence", "needs registry+pre_task")
    if reg is None and not col.errors:
        col.unv("inputs", "no registry")
    return reg, pre, ev, prose


def _iter_objs(items, path, code, col):
    if not isinstance(items, list):
        col.err(code, path, "list")
        return []
    out = []
    for i, it in enumerate(items):
        out.append((f"{path}[{i}]", it)) if isinstance(it, dict) else col.err(code, f"{path}[{i}]", "object")
    return out


def _reg_id(it, rx, seen, path, col):
    eid = it.get("id")
    if not isinstance(eid, str) or not rx.match(eid):
        col.err(E_ID, path + ".id")
        return None
    if eid in seen:
        col.err(E_DUP, path + ".id", eid)
        return None
    seen[eid] = it
    return eid


def _check_sup(imap, rx, pfx, col):
    for eid, it in imap.items():
        if it.get("status") == "superseded":
            sup = it.get("superseded_by")
            if not isinstance(sup, str) or not rx.match(sup) or sup not in imap or sup == eid:
                col.err(E_UNK, f"{pfx}[{eid}].superseded_by")


def _val_principles(items, pfx, col):
    pmap, orders = {}, set()
    for p, it in _iter_objs(items, pfx + ".principles", E_PH, col):
        _reg_id(it, PR_RE, pmap, p, col)
        for k in ("version", "approved_seq"):
            col.req_pos(it.get(k), f"{p}.{k}")
        st = it.get("status")
        if col.req_pos(it.get("order"), p + ".order") and st == "active":
            if it["order"] in orders:
                col.err(E_DUP, p + ".order")
            orders.add(it["order"])
        for k in ("title", "statement", "approved_by"):
            col.req_text(it.get(k), f"{p}.{k}")
        if st not in PR_ST:
            col.err(E_ID, p + ".status")
        if _parse_date(it.get("approved_at")) is None:
            col.err(E_DATE, p + ".approved_at")
    _check_sup(pmap, PR_RE, pfx + ".principles", col)
    return pmap


def _val_guardrail(g, path, req, col):
    if g is None:
        if req:
            col.err(E_GR, path)
        return
    if not isinstance(g, dict):
        col.err(E_GR, path)
        return
    for k in ("metric", "unit"):
        v = g.get(k)
        if v is None:
            col.err(E_GR, f"{path}.{k}")
        elif _is_ph(v) or _has_todo(v):
            col.err(E_PH, f"{path}.{k}")
    if g.get("direction") not in DIRS:
        col.err(E_GR, path + ".direction")
    if g.get("limit") is None:
        col.err(E_GR, path + ".limit")
    elif not _is_num(g.get("limit")):
        col.err(E_NUM, path + ".limit")


def _val_goals(items, pfx, col):
    gmap, ages = {}, {}
    for p, it in _iter_objs(items, pfx + ".goals", E_PH, col):
        gid = _reg_id(it, O_RE, gmap, p, col)
        for k in ("title", "metric", "unit", "method_ref"):
            col.req_text(it.get(k), f"{p}.{k}")
        if it.get("direction") not in DIRS:
            col.err(E_ID, p + ".direction")
        st = it.get("status")
        if st not in O_ST:
            col.err(E_ID, p + ".status")
        act = st == "active"
        for nk in ("baseline", "target"):
            if (act or it.get(nk) is not None) and not _is_num(it.get(nk)):
                col.err(E_NUM, f"{p}.{nk}")
        if act or it.get("baseline_date") is not None:
            bd = _parse_date(it.get("baseline_date"))
            if bd is None:
                col.err(E_DATE, p + ".baseline_date")
            elif gid is not None:
                age = (col.as_of - bd).days
                ages[gid] = age
                if act and age < 0:
                    col.warn("FUTURE_BASELINE_DATE", p + ".baseline_date", "future")
                elif act and age > 90:
                    col.warn("STALE_BASELINE", p + ".baseline_date", f"age={age}d")
        _val_guardrail(it.get("guardrail"), p + ".guardrail", act, col)
    for gid, it in gmap.items():
        par = it.get("parent_goal_id")
        if par is not None:
            if not isinstance(par, str) or not O_RE.match(par) or par not in gmap:
                col.err("BROKEN_PARENT_GOAL_REF", f"{pfx}.goals[{gid}].parent_goal_id")
            elif par == gid:
                col.err("GOAL_PARENT_CYCLE", f"{pfx}.goals[{gid}].parent_goal_id")
    _check_sup(gmap, O_RE, pfx + ".goals", col)
    vis = {}
    for gid in gmap:
        if vis.get(gid):
            continue
        chain, cur = [], gid
        while cur and cur in gmap:
            if vis.get(cur):
                if vis[cur] == 1:
                    col.err("GOAL_PARENT_CYCLE", f"{pfx}.goals[{cur}].parent_goal_id")
                break
            vis[cur] = 1
            chain.append(cur)
            nxt = gmap[cur].get("parent_goal_id")
            cur = nxt if isinstance(nxt, str) and nxt != cur else None
        for n in chain:
            vis[n] = 2
    return gmap, ages


def _val_registry(reg, pfx, col):
    if reg.get("schema") != SCHEMA_VERSION:
        col.err("UNVERIFIABLE_INPUT", pfx + ".schema")
    col.req_text(reg.get("project"), pfx + ".project")
    col.req_pos(reg.get("registry_version"), pfx + ".registry_version")
    col.req_pos(reg.get("revision_seq"), pfx + ".revision_seq")
    if _parse_date(reg.get("updated_at")) is None:
        col.err(E_DATE, pfx + ".updated_at")
    pm = _val_principles(reg.get("principles"), pfx, col)
    gm, ages = _val_goals(reg.get("goals"), pfx, col)
    jm = {}
    for p, it in _iter_objs(reg.get("journeys"), pfx + ".journeys", E_PH, col):
        _reg_id(it, GJ_RE, jm, p, col)
        for k in ("title", "owner"):
            col.req_text(it.get(k), f"{p}.{k}")
        st = it.get("status")
        if st not in GJ_ST:
            col.err(E_ID, p + ".status")
        elif st == "retired_approved":
            if _is_ph(it.get("approved_by")) or _is_ph(it.get("retirement_reason")):
                col.err(E_GJ, p)
            if _has_todo(it.get("approved_by")) or _has_todo(it.get("retirement_reason")):
                col.err(E_PH, p)
    return {"principles": pm, "goals": gm, "journeys": jm, "ages": ages}


def _audit_revs(revs, before_seq, col):
    rp = "pre_task.approved_revisions"
    if revs is None:
        return True, None, set(), set()
    if not isinstance(revs, list):
        col.err(E_REV, rp)
        return False, None, set(), set()
    all_ok, prev, last_sha, nprs, rgjs = True, before_seq, None, set(), set()
    for p, rev in _iter_objs(revs, rp, E_REV, col):
        ok = True
        for k in ("approved_by", "reason"):
            if _is_ph(rev.get(k)) or _has_todo(rev.get(k)):
                col.err(E_REV, f"{p}.{k}")
                ok = False
        if _parse_date(rev.get("approved_at")) is None:
            col.err(E_REV, p + ".approved_at")
            ok = False
        rseq = rev.get("revision_seq")
        if not _is_int(rseq) or rseq <= prev:
            col.err(E_REV, p + ".revision_seq")
            ok = False
        else:
            prev = rseq
        sha = rev.get("new_registry_sha256")
        if not isinstance(sha, str) or not SHA_RE.match(sha):
            col.err(E_REV, p + ".new_registry_sha256")
            ok = False
        if ok:
            last_sha = sha
            nprs.update(x for x in (rev.get("new_principle_ids") or []) if isinstance(x, str))
            rgjs.update(x for x in (rev.get("retired_journey_ids") or []) if isinstance(x, str))
        else:
            all_ok = False
    return (all_ok and len(revs) == sum(isinstance(x, dict) for x in revs)), last_sha, nprs, rgjs


def _val_pre_task(pre, reg, rsha, ridx, replay, mode, col):
    pt = "pre_task."
    for k in ("task_id", "project", "approved_by", "claim"):
        col.req_text(pre.get(k), pt + k)
    if pre.get("project") != reg.get("project"):
        col.err(E_ORD, pt + "project")
    tseq, aseq = pre.get("task_start_seq"), pre.get("approved_before_task_seq")
    if not _is_int(tseq) or not _is_int(aseq) or aseq > tseq:
        col.err(E_ORD, pt + "approved_before_task_seq")
    col.req_pos(pre.get("registry_version"), pt + "registry_version")
    if pre.get("cut_off") is not None and _parse_date(pre.get("cut_off")) is None:
        col.err(E_DATE, pt + "cut_off")
    if pre.get("exemption_mode") not in MODES:
        col.err(E_MODE, pt + "exemption_mode")
    revs_ok, last_sha, nprs, rgjs = _audit_revs(pre.get("approved_revisions"), aseq if _is_int(aseq) else 0, col)
    snap, idx = pre.get("registry_sha256"), ridx
    if not isinstance(snap, str) or not SHA_RE.match(snap):
        col.err(E_SNAP, pt + "registry_sha256")
    elif replay:
        frz = pre.get("frozen_registry")
        if not isinstance(frz, dict) or compute_registry_sha256(frz) != snap:
            col.err(E_SNAP, pt + "frozen_registry")
        else:
            idx = _val_registry(frz, pt + "frozen_registry", col)
    elif rsha not in ({snap} | ({last_sha} if revs_ok and last_sha else set())):
        col.err(E_SNAP, pt + "registry_sha256")
    gjs = pre.get("active_journey_ids")
    if not isinstance(gjs, list):
        col.err(E_PH, pt + "active_journey_ids")
    else:
        for i, jid in enumerate(gjs):
            jp = f"{pt}active_journey_ids[{i}]"
            if not isinstance(jid, str) or not GJ_RE.match(jid):
                col.err(E_ID, jp)
            elif jid not in idx["journeys"] or (not replay and idx["journeys"][jid].get("status") == "retired_approved" and jid not in rgjs):
                col.err(E_GJ, jp, jid)
    if mode == "none":
        th = pre.get("thresholds")
        if not isinstance(th, dict):
            col.err(E_TH, pt + "thresholds")
        else:
            for b in ("adopt", "adapt", "reject"):
                col.req_text(th.get(b), f"{pt}thresholds.{b}", E_TH)
    return idx, nprs


def _val_meas(pre, ev, tgoal, verdict, gain, col) -> None:
    ep, mp_pfx = "evidence.", "evidence.measurements."
    tsha = ev.get("thresholds_sha256")
    if tsha is not None and isinstance(pre.get("thresholds"), dict) and tsha != compute_canonical_sha256(pre["thresholds"]):
        col.err(E_TH, ep + "thresholds_sha256")
    for pk, ek in (("baseline_method_version", "method_version"), ("dataset_ref", "dataset_ref")):
        if _is_ph(pre.get(pk)) or _is_ph(ev.get(ek)) or pre.get(pk) != ev.get(ek):
            col.err("METHOD_OR_DATASET_DRIFT", ep + ek)
    meas = ev.get("measurements")
    if not isinstance(meas, dict):
        col.err("INCOMPLETE_MEASUREMENTS", ep + "measurements")
        return
    rd = {}
    for k in ("observed_before", "observed_after", "guardrail_before", "guardrail_after"):
        if meas.get(k) is None:
            col.err("INCOMPLETE_MEASUREMENTS", mp_pfx + k)
        elif not _is_num(meas[k]):
            col.err(E_NUM, mp_pfx + k)
        else:
            rd[k] = float(meas[k])
    if not isinstance(tgoal, dict) or len(rd) < 4:
        return
    g = tgoal.get("guardrail")
    if isinstance(g, dict) and _is_num(g.get("limit")) and g.get("direction") in DIRS:
        lim = float(g["limit"])
        if ((g["direction"] == "down" and rd["guardrail_after"] > lim) or (g["direction"] == "up" and rd["guardrail_after"] < lim)) and (verdict == "adopt" or gain):
            col.err("GUARDRAIL_BREACHED", mp_pfx + "guardrail_after")
    gd = tgoal.get("direction")
    if verdict == "adopt" and gd in DIRS and ((gd == "up" and rd["observed_after"] < rd["observed_before"]) or (gd == "down" and rd["observed_after"] > rd["observed_before"])):
        col.err("TARGET_REGRESSED_ON_ADOPT", mp_pfx + "observed_after")


def _val_cited(pre, ev, idx, nprs, replay, col) -> int:
    cited = ev.get("cited_ids")
    if not isinstance(cited, list):
        col.err(E_PH, "evidence.cited_ids")
        return 0
    prs, aseq, tseq = 0, (pre["approved_before_task_seq"] if _is_int(pre.get("approved_before_task_seq")) else 0), (pre["task_start_seq"] if _is_int(pre.get("task_start_seq")) else 0)
    for i, cid in enumerate(cited):
        cp = f"evidence.cited_ids[{i}]"
        if not isinstance(cid, str):
            col.err(E_ID, cp)
        elif PR_RE.match(cid):
            prs += 1
            po = idx["principles"].get(cid)
            if po is None:
                col.err(E_UNK, cp, cid)
            elif not replay:
                if po.get("status") in {"retired", "superseded"}:
                    col.err(E_RET, cp, cid)
                ps = po.get("approved_seq")
                if _is_int(ps) and (ps > aseq or ps >= tseq) and cid not in nprs:
                    col.err("SELF_CERTIFIED_PRINCIPLE", cp, cid)
        elif O_RE.match(cid):
            go = idx["goals"].get(cid)
            if go is None:
                col.err(E_UNK, cp, cid)
            elif not replay and go.get("status") in {"retired", "superseded"}:
                col.err(E_RET, cp, cid)
        elif GJ_RE.match(cid):
            if cid not in idx["journeys"]:
                col.err(E_UNK, cp, cid)
        else:
            col.err(E_ID, cp, cid)
    return prs


def _val_verdict(ev, mode, tgoal, prs, req_dec, col):
    ep, rv = "evidence.", ev.get("verdict")
    v = rv if (isinstance(rv, str) and rv in VERDICTS) else None
    if v is None:
        col.err("INVALID_VERDICT", ep + "verdict")
    if col.req_text(ev.get("observation"), ep + "observation") & col.req_text(ev.get("interpretation"), ep + "interpretation"):
        if ev["observation"].strip() == ev["interpretation"].strip():
            col.err("INVALID_VERDICT", ep + "interpretation")
    if v == "reject":
        col.req_text(ev.get("reopening_criterion"), ep + "reopening_criterion", "MISSING_REOPENING_CRITERION")
    elif v == "adapt":
        ad = ev.get("adapt_details")
        if not isinstance(ad, dict):
            col.err("INCOMPLETE_ADAPT", ep + "adapt_details")
        else:
            for k in ("kept_part", "changed_part", "forcing_fact"):
                col.req_text(ad.get(k), f"{ep}adapt_details.{k}", "INCOMPLETE_ADAPT")
    elif v == "ask":
        col.req_text(ev.get("ask_question"), ep + "ask_question", "MISSING_ASK_QUESTION")
        col.pending_human, col.delivery_cleared = True, False
        if req_dec:
            col.err("PENDING_HUMAN_DECISION", ep + "verdict")
    gain = ev.get("claims_measured_gain")
    if not isinstance(gain, bool):
        col.err(E_MODE, ep + "claims_measured_gain")
        gain = False
    if mode == "desk_principle_reject":
        if v != "reject" or prs < 1 or gain:
            col.err(E_MODE, ep + "exemption_mode")
        col.req_text(ev.get("rejection_reason"), ep + "rejection_reason", E_MODE)
    elif mode == "greenfield_fact_only" and (gain or v == "adopt"):
        col.err("GAIN_WITHOUT_BASELINE", ep + "verdict")
    elif mode == "reversible_cleanup_no_direct_goal":
        if gain:
            col.err(E_MODE, ep + "claims_measured_gain")
        col.req_text(ev.get("scope_note"), ep + "scope_note", E_MODE)
    if isinstance(tgoal, dict) and tgoal.get("status") == "baseline_pending" and (mode != "greenfield_fact_only" or gain or v == "adopt"):
        col.err("GAIN_WITHOUT_BASELINE", ep + "target_goal_id")
    return v, gain


def _val_evidence(pre, ev, idx, nprs, req_dec, col):
    ep = "evidence."
    if ev.get("task_id") != pre.get("task_id") or ev.get("project") != pre.get("project"):
        col.err(E_ORD, ep + "task_id")
    col.req_text(ev.get("candidate_ref"), ep + "candidate_ref")
    replay, pm, em = ev.get("snapshot_replay") is True, pre.get("exemption_mode"), ev.get("exemption_mode")
    if em not in MODES or (em != pm and not (pm == "none" and em == "desk_principle_reject")):
        col.err(E_MODE, ep + "exemption_mode")
    mode = em if em in MODES else "none"
    tgid, tgoal = ev.get("target_goal_id"), None
    if tgid != pre.get("target_goal_id") and mode != "desk_principle_reject":
        col.err(E_ORD, ep + "target_goal_id")
    if tgid is None:
        if mode == "none":
            col.err(E_MODE, ep + "target_goal_id")
    elif not isinstance(tgid, str) or not O_RE.match(tgid):
        col.err(E_ID, ep + "target_goal_id")
    elif tgid not in idx["goals"]:
        col.err(E_UNK, ep + "target_goal_id", tgid)
    else:
        tgoal = idx["goals"][tgid]
        if not replay and tgoal.get("status") in {"retired", "superseded"}:
            col.err(E_RET, ep + "target_goal_id")
    prs = _val_cited(pre, ev, idx, nprs, replay, col)
    v, gain = _val_verdict(ev, mode, tgoal, prs, req_dec, col)
    if mode == "none":
        _val_meas(pre, ev, tgoal, v, gain, col)
    if isinstance(tgid, str) and idx["ages"].get(tgid, 0) < 0 and (gain or (v in {"adopt", "adapt"} and isinstance(ev.get("measurements"), dict))):
        col.err("FUTURE_BASELINE_FOR_GAIN", ep + "target_goal_id")
    cmap = {}
    if isinstance(ev.get("journey_checks"), list):
        for i, it in enumerate(ev["journey_checks"]):
            if not isinstance(it, dict) or not isinstance(it.get("id"), str):
                col.err(E_ID, f"{ep}journey_checks[{i}]")
                continue
            if it["id"] not in idx["journeys"]:
                col.err(E_UNK, f"{ep}journey_checks[{i}].id", it["id"])
            cmap[it["id"]] = str(it.get("status", ""))
    if v in {"adopt", "adapt"} or mode == "reversible_cleanup_no_direct_goal":
        for jid, jobj in idx["journeys"].items():
            if jobj.get("status") == "active" and cmap.get(jid) != "pass":
                col.err("JOURNEY_CHECK_FAILED_ON_ADOPT", ep + "journey_checks", jid)


def evaluate_bundle(registry, pre_task=None, evidence=None, as_of=None, strict=False, require_decided=False, doc_prose=""):
    col = _Col(as_of or datetime.date.today())
    if registry is None or (evidence is not None and pre_task is None):
        col.unv("inputs", "registry/pre_task missing")
        return _report(col, None, strict)
    rsha, idx = compute_registry_sha256(registry), _val_registry(registry, "registry", col)
    if pre_task is not None:
        replay = isinstance(evidence, dict) and evidence.get("snapshot_replay") is True
        em = str(evidence["exemption_mode"]) if isinstance(evidence, dict) and evidence.get("exemption_mode") in MODES else str(pre_task.get("exemption_mode", "none"))
        idx, nprs = _val_pre_task(pre_task, registry, rsha, idx, replay, em, col)
        if evidence is not None:
            _val_evidence(pre_task, evidence, idx, nprs, require_decided, col)
    known = set(idx["principles"]) | set(idx["goals"]) | set(idx["journeys"])
    texts = [("doc.prose", doc_prose)]
    if isinstance(pre_task, dict):
        texts.append(("pre_task.claim", pre_task.get("claim")))
    if isinstance(evidence, dict):
        texts.extend((f"evidence.{f}", evidence.get(f)) for f in ("observation", "interpretation", "reopening_criterion", "ask_question", "rejection_reason", "scope_note"))
    for path, txt in texts:
        if isinstance(txt, str):
            for rid in sorted(extract_inline_typed_ids(txt)):
                if rid not in known:
                    col.err(E_UNK, path, rid)
    return _report(col, rsha, strict)


def _report(col, rsha, strict):
    code, status = (2, "UNVERIFIABLE") if col.unverifiable else ((1, "VIOLATION") if (col.errors or (strict and col.warnings)) else (0, "PASS"))
    return {
        "schema": SCHEMA_VERSION, "status": status, "exit_code": code, "as_of": col.as_of.isoformat(),
        "delivery_gate_cleared": col.delivery_cleared and code == 0, "pending_human_decision": col.pending_human,
        "registry_sha256": rsha, "errors": col.errors, "warnings": col.warnings,
    }


def main(argv=None) -> int:
    p = argparse.ArgumentParser(description="Deterministic checker for dao-decision-v1.")
    for f in ("--registry", "--doc", "--evidence"):
        p.add_argument(f)
    p.add_argument("--pre-task", dest="pre_task")
    p.add_argument("--bundle", "--record", dest="bundle")
    p.add_argument("--as-of", dest="as_of")
    for f in ("--allow-external-ref", "--strict", "--require-decided"):
        p.add_argument(f, action="store_true")
    p.add_argument("--json", action="store_true", dest="as_json")
    try:
        args = p.parse_args(argv)
    except SystemExit as exc:
        return 2 if exc.code != 0 else 0
    as_of = datetime.date.today()
    col = _Col(as_of)
    if args.as_of is not None:
        parsed = _parse_date(args.as_of)
        if parsed is None:
            col.unv("--as-of", "YYYY-MM-DD")
        else:
            as_of = col.as_of = parsed
    if col.unverifiable:
        rep = _report(col, None, args.strict)
    else:
        reg, pre, ev, prose = _load_inputs(args, col)
        rep = _report(col, compute_registry_sha256(reg) if isinstance(reg, dict) else None, args.strict) if (col.unverifiable or col.errors) else evaluate_bundle(reg, pre, ev, as_of, args.strict, args.require_decided, prose)
    if args.as_json:
        sys.stdout.write(json.dumps(rep, ensure_ascii=False, indent=2) + "\n")
    else:
        sys.stdout.write(f"[{rep['status']}] exit={rep['exit_code']} errors={len(rep['errors'])} warnings={len(rep['warnings'])} cleared={rep['delivery_gate_cleared']}\n")
        for tag, items in (("ERROR", rep["errors"]), ("WARN ", rep["warnings"])):
            for it in items:
                sys.stdout.write(f"  {tag} {it['code']} ({it['path']}): {it['message']}\n")
    return int(rep["exit_code"])


if __name__ == "__main__":
    sys.exit(main())
