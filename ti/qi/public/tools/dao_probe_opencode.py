#!/usr/bin/env python3
"""Read-only OpenCode SQLite context probe adapter for dao 0.2.1 (DAO-046).

Zero external dependencies (Python 3 stdlib only). Opens opencode.db strictly
in read-only URI mode (?mode=ro) and prints one clean JSON line conforming to
dao's unified probe_adapter contract.
"""

import argparse
import json
import os
import sqlite3
import sys
import urllib.parse


def _norm_dir(path: str) -> str:
    if not path:
        return ""
    try:
        return os.path.realpath(path).rstrip(os.sep) or os.sep
    except OSError:
        return os.path.normpath(path).rstrip(os.sep) or os.sep


def _extract_model_name(val) -> str:
    if not val:
        return ""
    if isinstance(val, dict):
        return str(val.get("id") or val.get("modelID") or val.get("name") or "")
    if isinstance(val, str):
        s = val.strip()
        if s.startswith("{"):
            try:
                obj = json.loads(s)
                if isinstance(obj, dict):
                    return str(obj.get("id") or obj.get("modelID") or obj.get("name") or "")
            except (ValueError, TypeError):
                pass
        return s
    return ""


def _extract_positive_int(val) -> int:
    try:
        n = int(val)
        return n if n > 0 else 0
    except (ValueError, TypeError):
        return 0


def _extract_context_window_from_obj(obj) -> int:
    if isinstance(obj, str):
        s = obj.strip()
        if s.startswith("{"):
            try:
                obj = json.loads(s)
            except (ValueError, TypeError):
                return 0
    if not isinstance(obj, dict):
        return 0
    for key in ("context_window", "model_context_window", "contextWindow", "context_length"):
        val = _extract_positive_int(obj.get(key))
        if val > 0:
            return val
    limit = obj.get("limit")
    if isinstance(limit, dict):
        val = _extract_positive_int(limit.get("context") or limit.get("context_window"))
        if val > 0:
            return val
    for sub in ("model", "tokens", "info"):
        if sub in obj and obj.get(sub) is not None:
            val = _extract_context_window_from_obj(obj.get(sub))
            if val > 0:
                return val
    return 0


def _extract_turn_tokens(data: dict) -> int:
    tokens = data.get("tokens")
    if not isinstance(tokens, dict):
        return 0
    t_in = 0
    t_cache_read = 0
    try:
        t_in = int(tokens.get("input") or 0)
    except (ValueError, TypeError):
        t_in = 0
    cache = tokens.get("cache")
    if isinstance(cache, dict):
        try:
            t_cache_read = int(cache.get("read") or 0)
        except (ValueError, TypeError):
            t_cache_read = 0
    else:
        try:
            t_cache_read = int(tokens.get("cache_read") or 0)
        except (ValueError, TypeError):
            t_cache_read = 0
    total = t_in + t_cache_read
    if total <= 0:
        try:
            total = int(tokens.get("total") or 0)
        except (ValueError, TypeError):
            total = 0
    return total if total > 0 else 0


def _table_exists(cur: sqlite3.Cursor, name: str) -> bool:
    row = cur.execute(
        "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?", (name,)
    ).fetchone()
    return row is not None


def _is_compaction_type(t: str) -> bool:
    if not t:
        return False
    low = t.strip().lower()
    return low in ("compaction", "compact", "compacted", "context_compacted") or low.endswith(
        "compaction"
    )


def probe_opencode(db_path: str, session_id: str, cwd: str) -> dict:
    not_found = {"probe_adapter": True, "found": False, "host": "opencode"}
    if not db_path or not os.path.isfile(db_path):
        return not_found

    encoded = urllib.parse.quote(os.path.abspath(db_path), safe="/:")
    uri = f"file:{encoded}?mode=ro"
    conn = sqlite3.connect(uri, uri=True, timeout=2.0)
    try:
        conn.row_factory = sqlite3.Row
        cur = conn.cursor()
        if not _table_exists(cur, "session_v2"):
            return not_found

        sess_cols = {
            str(r["name"])
            for r in cur.execute("PRAGMA table_info(session_v2)").fetchall()
            if r["name"]
        }
        win_col = (
            "context_window"
            if "context_window" in sess_cols
            else ("model_context_window" if "model_context_window" in sess_cols else "")
        )
        select_cols = "id, directory, model, tokens_input, tokens_cache_read, time_updated"
        if win_col:
            select_cols += f", {win_col}"

        sess_row = None
        probe_source = ""
        if session_id:
            sess_row = cur.execute(
                f"SELECT {select_cols} FROM session_v2 WHERE id = ?",
                (session_id,),
            ).fetchone()
            if sess_row is not None:
                probe_source = "opencode_exact"
        else:
            target_norm = _norm_dir(cwd or os.getcwd())
            target_raw = os.path.normpath(cwd or os.getcwd()).rstrip(os.sep) or os.sep
            rows = cur.execute(
                f"SELECT {select_cols} FROM session_v2 ORDER BY time_updated DESC"
            ).fetchall()
            for row in rows:
                rdir = row["directory"] or ""
                if not rdir:
                    continue
                if _norm_dir(rdir) == target_norm or (
                    os.path.normpath(rdir).rstrip(os.sep) or os.sep
                ) == target_raw:
                    sess_row = row
                    probe_source = "opencode_cwd_match"
                    break

        if sess_row is None:
            return not_found

        sid = str(sess_row["id"])
        model = _extract_model_name(sess_row["model"])
        context_window = _extract_positive_int(sess_row[win_col]) if win_col else 0
        if context_window <= 0:
            context_window = _extract_context_window_from_obj(sess_row["model"])
        compact_count = 0
        current_context = 0
        peak_context = 0
        turns = 0

        part_compact_msgs = set()
        orphan_part_compacts = 0
        if _table_exists(cur, "session_part"):
            part_rows = cur.execute(
                "SELECT message_id, type, data FROM session_part WHERE session_id = ?",
                (sid,),
            ).fetchall()
            for prow in part_rows:
                ptype = str(prow["type"] or "")
                is_comp_part = _is_compaction_type(ptype)
                if not is_comp_part and prow["data"]:
                    try:
                        pdata = json.loads(prow["data"])
                        if isinstance(pdata, dict) and (
                            pdata.get("compaction") is True
                            or _is_compaction_type(str(pdata.get("type") or ""))
                        ):
                            is_comp_part = True
                    except (ValueError, TypeError):
                        pass
                if is_comp_part:
                    mid = prow["message_id"]
                    if mid:
                        part_compact_msgs.add(str(mid))
                    else:
                        orphan_part_compacts += 1

        seen_msg_ids = set()
        if _table_exists(cur, "session_message"):
            msg_rows = cur.execute(
                "SELECT id, type, data FROM session_message "
                "WHERE session_id = ? ORDER BY seq ASC, time_created ASC",
                (sid,),
            ).fetchall()
            for mrow in msg_rows:
                mid = str(mrow["id"] or "")
                if mid:
                    seen_msg_ids.add(mid)
                mtype = str(mrow["type"] or "")
                data = {}
                if mrow["data"]:
                    try:
                        parsed = json.loads(mrow["data"])
                        if isinstance(parsed, dict):
                            data = parsed
                    except (ValueError, TypeError):
                        data = {}

                is_comp = (
                    _is_compaction_type(mtype)
                    or (data.get("summary") is True)
                    or (data.get("compaction") is True)
                    or _is_compaction_type(str(data.get("mode") or ""))
                    or (mid in part_compact_msgs)
                )

                if mtype.lower() == "assistant":
                    turns += 1
                    m_name = _extract_model_name(data.get("model") or data.get("modelID"))
                    if m_name:
                        model = m_name
                    m_win = _extract_context_window_from_obj(data)
                    if m_win > 0:
                        context_window = m_win
                    tok = _extract_turn_tokens(data)
                    if tok > 0:
                        current_context = tok
                        if tok > peak_context:
                            peak_context = tok

                if is_comp:
                    compact_count += 1
                    current_context = 0

        # Account for compaction parts whose message_id wasn't in session_message
        extra_part_compacts = len(part_compact_msgs - seen_msg_ids) + orphan_part_compacts
        if extra_part_compacts > 0:
            compact_count += extra_part_compacts

        # Fallback only if no message-level token metrics existed
        if turns == 0 and current_context == 0 and peak_context == 0:
            try:
                fb_in = int(sess_row["tokens_input"] or 0)
                fb_cr = int(sess_row["tokens_cache_read"] or 0)
                if fb_in + fb_cr > 0:
                    current_context = fb_in + fb_cr
                    peak_context = current_context
            except (ValueError, TypeError):
                pass

        res = {
            "probe_adapter": True,
            "found": True,
            "host": "opencode",
            "probe_source": probe_source,
            "session_id": sid,
            "model": model,
            "turns": turns,
            "compact_count": compact_count,
            "current_context": current_context,
            "peak_context": peak_context,
        }
        if context_window > 0:
            res["context_window"] = context_window
        return res
    finally:
        conn.close()


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Read-only OpenCode SQLite context probe adapter for dao."
    )
    parser.add_argument(
        "--db",
        default=os.environ.get("OPENCODE_DB")
        or os.path.expanduser("~/.local/share/opencode/opencode.db"),
        help="Path to opencode.db (opened strictly read-only)",
    )
    parser.add_argument(
        "--session-id",
        default=os.environ.get("OPENCODE_SESSION_ID", ""),
        help="Explicit OpenCode session id",
    )
    parser.add_argument(
        "--cwd",
        default="",
        help="Working directory used for latest session matching when --session-id is omitted",
    )
    args = parser.parse_args()
    try:
        res = probe_opencode(args.db, args.session_id.strip(), args.cwd.strip())
    except Exception:
        res = {"probe_adapter": True, "found": False, "host": "opencode"}
    sys.stdout.write(json.dumps(res, ensure_ascii=False) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
