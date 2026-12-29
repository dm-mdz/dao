#!/usr/bin/env python3
"""Offline deterministic regression suite for dao code-flow pre-push & pre-commit hooks (DAO-138).

Uses stdlib only (ephemeral 127.0.0.1 HTTP mock tracker + isolated temp git repo).
Run: python3 yong/code-flow/qi/public/githooks/test_githooks.py
"""
import http.server
import json
import os
import shutil
import socket
import stat
import subprocess
import sys
import tempfile
import threading

PASS_COUNT = 0
FAIL_COUNT = 0
VALID_ISSUES = {"PROJ-684", "DAO-138"}


def _rmtree_force(path):
    if not os.path.exists(path):
        return

    def _on_err(func, p, _exc):
        try:
            os.chmod(p, stat.S_IWRITE)
            func(p)
        except OSError:
            pass

    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=_on_err)
    else:
        shutil.rmtree(path, onerror=_on_err)


def check(cond, msg):
    global PASS_COUNT, FAIL_COUNT
    if cond:
        PASS_COUNT += 1
        print(f"  PASS: {msg}")
    else:
        FAIL_COUNT += 1
        print(f"  FAIL: {msg}", file=sys.stderr)


class MockTrackerHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        return

    def do_GET(self):
        if self.path.startswith("/api/health"):
            body = json.dumps({"ok": True}).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path.startswith("/api/issues/"):
            key = self.path[len("/api/issues/"):]
            if key in VALID_ISSUES:
                body = json.dumps({"ok": True, "data": {"issue": {"key": key}}}).encode("utf-8")
                self.send_response(200)
            else:
                body = json.dumps({"ok": False, "error": "ISSUE_NOT_FOUND"}).encode("utf-8")
                self.send_response(404)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(404)
        self.end_headers()

    def do_POST(self):
        if self.path == "/api/issues/validate":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length).decode("utf-8", errors="replace")
            data = json.loads(raw or "{}")
            keys = data.get("keys") or []
            missing = [k for k in keys if k not in VALID_ISSUES]
            body = json.dumps({"ok": True, "data": {"missing": missing}}).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(404)
        self.end_headers()


def find_bash():
    candidates = [os.environ.get("DAO_TEST_BASH", "")]
    git_bin = shutil.which("git")
    if git_bin:
        git_root = os.path.dirname(os.path.dirname(os.path.abspath(git_bin)))
        for rel in (
            os.path.join("bin", "bash.exe"),
            os.path.join("usr", "bin", "bash.exe"),
            os.path.join("bin", "bash"),
        ):
            candidates.append(os.path.join(git_root, rel))
    candidates.append(shutil.which("bash") or "")
    for cand in candidates:
        if cand and os.path.isfile(cand):
            return cand
    raise RuntimeError("bash executable not found")


def build_hook_path_env(env):
    py_dir = os.path.dirname(os.path.abspath(sys.executable))
    cur_path = env.get("PATH", "")
    parts = [py_dir]
    if cur_path:
        parts.append(cur_path)
    env["PATH"] = os.pathsep.join(parts)
    return env


def get_closed_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run_git(cwd, args, env=None):
    merged = os.environ.copy()
    if env:
        merged.update(env)
    return subprocess.run(
        ["git"] + args,
        cwd=cwd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=merged,
        check=False,
    )


def make_commit(repo, filename, content, message):
    full = os.path.join(repo, filename)
    with open(full, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(content)
    r1 = run_git(repo, ["add", filename])
    assert r1.returncode == 0, r1.stderr
    r2 = run_git(repo, ["commit", "--no-verify", "-m", message])
    assert r2.returncode == 0, r2.stderr
    r3 = run_git(repo, ["rev-parse", "HEAD"])
    return r3.stdout.strip()


def run_pre_push(bash_bin, hook_path, repo, local_sha, remote_sha, extra_env=None):
    env = os.environ.copy()
    for k in (
        "TRACKER_HUB_URL",
        "TRACKER_PROJECT_PREFIXES",
        "TRACKER_IGNORE_PREFIXES",
        "DAO_STRICT_PUSH",
        "DAO_REQUIRE_TRACKER_KEY",
        "DAO_RECORDS_DIR",
        "DAO_ROOT",
        "DAO_BIN",
    ):
        env.pop(k, None)
    if extra_env:
        env.update(extra_env)
    build_hook_path_env(env)
    stdin_payload = f"refs/heads/feat/test {local_sha} refs/heads/dev/phase2 {remote_sha}\n"
    return subprocess.run(
        [bash_bin, hook_path, "origin", "http://127.0.0.1:3000/org/repo.git"],
        cwd=repo,
        input=stdin_payload,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        check=False,
    )


def run_pre_commit(bash_bin, hook_path, repo, extra_env=None):
    env = os.environ.copy()
    for k in (
        "TRACKER_HUB_URL",
        "DAO_STRICT_COMMIT",
        "DAO_HOOK_INTERNAL",
        "DAO_SKIP_TRACKER_PREFLIGHT",
        "DAO_COUPLE_SKIP",
        "DAO_ROOT",
        "DAO_BIN",
        "GIT_AUTHOR_EMAIL",
    ):
        env.pop(k, None)
    env["DAO_COUPLE_SKIP"] = "unit-test"
    if extra_env:
        env.update(extra_env)
    build_hook_path_env(env)
    return subprocess.run(
        [bash_bin, hook_path],
        cwd=repo,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        env=env,
        check=False,
    )


def create_mock_dao_bin(tmp_dir, name, tracker_url, msys_python=""):
    if os.name == "nt":
        script = os.path.join(tmp_dir, f"{name}.cmd")
        with open(script, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("@echo off\n")
            if msys_python:
                fh.write(f"echo MSYS_PYTHON        {msys_python}\n")
            fh.write(f"echo TRACKER_HUB_URL    {tracker_url}\n")
            fh.write("exit /b 0\n")
        return script
    script = os.path.join(tmp_dir, name)
    with open(script, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("#!/usr/bin/env bash\n")
        fh.write('for arg in "$@"; do\n')
        fh.write('  if [ "$arg" = "vars" ]; then\n')
        if msys_python:
            fh.write(f'    echo "MSYS_PYTHON        {msys_python}"\n')
        fh.write(f'    echo "TRACKER_HUB_URL    {tracker_url}"\n')
        fh.write("    exit 0\n")
        fh.write("  fi\n")
        fh.write("done\n")
        fh.write("exit 1\n")
    os.chmod(script, os.stat(script).st_mode | stat.S_IEXEC)
    return script


def main():
    script_dir = os.path.dirname(os.path.abspath(__file__))
    repo_root = os.path.abspath(os.path.join(script_dir, "..", "..", "..", "..", ".."))
    pre_push = os.path.join(repo_root, ".githooks", "pre-push")
    pre_commit = os.path.join(repo_root, ".githooks", "pre-commit")
    tpl_pre_push = os.path.join(script_dir, "pre-push")
    tpl_pre_commit = os.path.join(script_dir, "pre-commit")

    with open(pre_push, "rb") as f1, open(tpl_pre_push, "rb") as f2:
        b1, b2 = f1.read(), f2.read()
        check(b1 == b2, "TC-138-H0a .githooks/pre-push byte-identical to code-flow template")
        check(b"\r" not in b1, "TC-138-H0b pre-push uses strict LF")
        check(b"/c/msys64" not in b1, "TC-138-H16a pre-push has zero drive-specific /c/msys64 path")
    with open(pre_commit, "rb") as f1, open(tpl_pre_commit, "rb") as f2:
        b1, b2 = f1.read(), f2.read()
        check(b1 == b2, "TC-138-H0c .githooks/pre-commit byte-identical to code-flow template")
        check(b"\r" not in b1, "TC-138-H0d pre-commit uses strict LF")
        check(b"/c/msys64" not in b1, "TC-138-H16b pre-commit has zero drive-specific /c/msys64 path")

    bash_bin = find_bash()
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), MockTrackerHandler)
    port = server.server_address[1]
    mock_url = f"http://127.0.0.1:{port}"
    dead_url = f"http://127.0.0.1:{get_closed_port()}"
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()

    tmp_dir = tempfile.mkdtemp(prefix="dao138_hook_test_")
    try:
        repo = os.path.join(tmp_dir, "repo")
        os.makedirs(repo)
        run_git(repo, ["init", "-q"])
        run_git(repo, ["config", "user.name", "Tester"])
        run_git(repo, ["config", "user.email", "tester@example.com"])
        base_sha = make_commit(repo, "init.txt", "init\n", "chore: [PROJ-684] init\n\nIssue: PROJ-684\n")
        mock_dao = create_mock_dao_bin(tmp_dir, "mock-dao", mock_url)
        empty_dao = create_mock_dao_bin(tmp_dir, "empty-dao", "<tracker_hub_url>")

        # TC-1: DAO ledger IDs in Issue: do NOT cause false 404
        sha1 = make_commit(
            repo,
            "a.txt",
            "1\n",
            "fix(be): [PROJ-684] merge wave\n\n"
            "Issue: PROJ-684, S1226-200321-hostA_local, R1226-212539-hostB, "
            "T1226-052510, G1227-173322, B1227-045829, D1227-010203, J1227-010203\n",
        )
        r = run_pre_push(bash_bin, pre_push, repo, sha1, base_sha, {"TRACKER_HUB_URL": mock_url})
        check(r.returncode == 0, f"TC-138-H1 DAO ledger IDs excluded from tracker 404 ({r.stderr})")

        # TC-2: Technical & non-tracker refs (BFT, DM-GAP, TC, V, UTF-8, SHA-256) excluded
        sha2 = make_commit(
            repo,
            "a.txt",
            "2\n",
            "fix(be): [PROJ-684] refs\n\n"
            "Issue: PROJ-684 (BFT-41853, DM-GAP-211-01, TC-136-01, V-01, UTF-8, SHA-256)\n",
        )
        r = run_pre_push(bash_bin, pre_push, repo, sha2, sha1, {"TRACKER_HUB_URL": mock_url})
        check(r.returncode == 0, f"TC-138-H2 non-tracker tech/BFT refs excluded ({r.stderr})")

        # TC-3: Unregistered real tracker ticket PROJ-99999 MUST still be hard-rejected
        sha3 = make_commit(repo, "a.txt", "3\n", "fix(be): [PROJ-99999] fake\n\nIssue: PROJ-99999\n")
        r = run_pre_push(bash_bin, pre_push, repo, sha3, sha2, {"TRACKER_HUB_URL": mock_url})
        check(
            r.returncode == 1 and "PROJ-99999" in r.stderr and "PUSH REJECTED" in r.stderr,
            "TC-138-H3 real unregistered tracker ticket PROJ-99999 hard-rejected",
        )

        # TC-4: Misformatted task ID PROJ-41853 still rejected with actionable BFT hint
        sha4 = make_commit(repo, "a.txt", "4\n", "fix(be): [PROJ-41853] task\n\nIssue: PROJ-41853\n")
        r = run_pre_push(bash_bin, pre_push, repo, sha4, sha3, {"TRACKER_HUB_URL": mock_url})
        check(
            r.returncode == 1 and "PROJ-41853" in r.stderr and "BFT-<N>" in r.stderr,
            "TC-138-H4 PROJ-41853 rejected with actionable task#<N>/BFT-<N> hint",
        )

        # TC-5: Anti-bypass — DAO ledger ID alone in subject does NOT satisfy [PROJ-NUM]
        sha5 = make_commit(repo, "a.txt", "5\n", "fix(be): [S1226-200321] spoof\n\nSummary: x\n")
        r = run_pre_push(bash_bin, pre_push, repo, sha5, sha4, {"TRACKER_HUB_URL": mock_url})
        check(
            r.returncode == 1 and "missing primary [PROJ-NUM]" in r.stderr,
            "TC-138-H5 anti-bypass: [S1226-200321] alone rejected as missing primary [PROJ-NUM]",
        )

        # TC-6: Anti-bypass — [BFT-41853] or [UTF-8] alone does NOT satisfy [PROJ-NUM]
        sha6 = make_commit(repo, "a.txt", "6\n", "fix(be): [BFT-41853] [UTF-8] spoof\n\nSummary: x\n")
        r = run_pre_push(bash_bin, pre_push, repo, sha6, sha5, {"TRACKER_HUB_URL": mock_url})
        check(
            r.returncode == 1 and "missing primary [PROJ-NUM]" in r.stderr,
            "TC-138-H6 anti-bypass: [BFT-41853]/[UTF-8] alone rejected as missing primary [PROJ-NUM]",
        )

        # TC-7a/b: Dao-Task primary binding requires confirmed task in DAO records (rejects fake)
        rec_dir = os.path.join(tmp_dir, "dao_records")
        os.makedirs(rec_dir)
        with open(os.path.join(rec_dir, "hostB.jsonl"), "w", encoding="utf-8", newline="\n") as rf:
            rf.write('{"event":"started","task":"T1226-052510-hostB"}\n')
        sha7 = make_commit(
            repo, "a.txt", "7\n", "chore: ledger task\n\nDao-Task: T1226-052510-hostB\n"
        )
        r = run_pre_push(
            bash_bin,
            pre_push,
            repo,
            sha7,
            sha6,
            {"TRACKER_HUB_URL": mock_url, "DAO_RECORDS_DIR": rec_dir},
        )
        check(r.returncode == 0, f"TC-138-H7a confirmed Dao-Task in records accepted ({r.stderr})")

        sha7b = make_commit(
            repo, "a.txt", "7b\n", "chore: spoofed task\n\nDao-Task: T1226-999999-fake\n"
        )
        r = run_pre_push(
            bash_bin,
            pre_push,
            repo,
            sha7b,
            sha7,
            {"TRACKER_HUB_URL": mock_url, "DAO_RECORDS_DIR": rec_dir},
        )
        check(
            r.returncode == 1 and "not confirmed in DAO records" in r.stderr,
            "TC-138-H7b fabricated Dao-Task not in records hard-rejected",
        )

        # TC-8a/b: dao.trackerPrefixes requires verified primary prefix; external alone rejected
        sha8 = make_commit(
            repo, "a.txt", "8\n", "fix: [PROJ-684] external ref\n\nIssue: PROJ-684, EXT-777\n"
        )
        r = run_pre_push(
            bash_bin,
            pre_push,
            repo,
            sha8,
            sha7b,
            {"TRACKER_HUB_URL": mock_url, "TRACKER_PROJECT_PREFIXES": "PROJ"},
        )
        check(
            r.returncode == 0,
            "TC-138-H8a TRACKER_PROJECT_PREFIXES=PROJ checks primary PROJ-684 and skips EXT-777",
        )

        sha8b = make_commit(
            repo, "a.txt", "8b\n", "fix: [EXT-777] external only\n\nIssue: EXT-777\n"
        )
        r = run_pre_push(
            bash_bin,
            pre_push,
            repo,
            sha8b,
            sha8,
            {"TRACKER_HUB_URL": mock_url, "TRACKER_PROJECT_PREFIXES": "PROJ"},
        )
        check(
            r.returncode == 1 and "missing primary [PROJ-NUM]" in r.stderr,
            "TC-138-H8b external [EXT-777] alone rejected when TRACKER_PROJECT_PREFIXES=PROJ",
        )

        # TC-9: dao.trackerIgnorePrefixes skips configured ignore prefix alongside primary key
        r = run_pre_push(
            bash_bin,
            pre_push,
            repo,
            sha8,
            sha7b,
            {"TRACKER_HUB_URL": mock_url, "TRACKER_IGNORE_PREFIXES": "EXT"},
        )
        check(r.returncode == 0, "TC-138-H9 TRACKER_IGNORE_PREFIXES=EXT skips EXT-777")

        # TC-10: pre-push dynamic dao vars + stale git config dao.trackerHubUrl mismatch warning
        run_git(repo, ["config", "dao.trackerHubUrl", dead_url])
        r = run_pre_push(bash_bin, pre_push, repo, sha1, base_sha, {"DAO_BIN": mock_dao})
        check(
            r.returncode == 0 and "differs from authoritative dao vars" in r.stderr,
            "TC-138-H10 pre-push warns when git config dao.trackerHubUrl drifts from dao vars",
        )
        run_git(repo, ["config", "--unset", "dao.trackerHubUrl"])

        # TC-11: pre-push pure local mode when dao vars has template placeholder <tracker_hub_url>
        r = run_pre_push(bash_bin, pre_push, repo, sha3, sha2, {"DAO_BIN": empty_dao})
        check(
            r.returncode == 0 and "纯净本机模式" in r.stderr,
            "TC-138-H11 placeholder <tracker_hub_url> treated as pure local mode",
        )

        # TC-12: pre-commit live reachable tracker -> exit 0, 0 WARN
        r = run_pre_commit(bash_bin, pre_commit, repo, {"TRACKER_HUB_URL": mock_url})
        check(
            r.returncode == 0 and "WARN:" not in r.stderr,
            f"TC-138-H12 pre-commit live tracker passes silently ({r.stderr})",
        )

        # TC-13: pre-commit unreachable tracker -> WARN + exit 0 default, exit 1 under DAO_STRICT_COMMIT=1
        r_warn = run_pre_commit(bash_bin, pre_commit, repo, {"TRACKER_HUB_URL": dead_url})
        check(
            r_warn.returncode == 0 and "authoritative tracker unreachable" in r_warn.stderr,
            "TC-138-H13a pre-commit unreachable tracker warns and allows offline commit",
        )
        r_strict = run_pre_commit(
            bash_bin, pre_commit, repo, {"TRACKER_HUB_URL": dead_url, "DAO_STRICT_COMMIT": "1"}
        )
        check(
            r_strict.returncode == 1 and "DAO_STRICT_COMMIT=1" in r_strict.stderr,
            "TC-138-H13b pre-commit DAO_STRICT_COMMIT=1 hard-blocks unreachable tracker",
        )

        # TC-14: pre-commit stale git config dao.trackerHubUrl vs dao vars warns with unset command
        run_git(repo, ["config", "dao.trackerHubUrl", dead_url])
        r_drift = run_pre_commit(bash_bin, pre_commit, repo, {"DAO_BIN": mock_dao})
        check(
            r_drift.returncode == 0
            and "differs from authoritative dao vars" in r_drift.stderr
            and "git config --unset dao.trackerHubUrl" in r_drift.stderr,
            "TC-138-H14 pre-commit flags stale dao.trackerHubUrl vs dao vars with exact fix",
        )
        run_git(repo, ["config", "--unset", "dao.trackerHubUrl"])

        # TC-15: pre-commit DAO_HOOK_INTERNAL=1 exempts tracker preflight even under strict mode
        r_int = run_pre_commit(
            bash_bin,
            pre_commit,
            repo,
            {"TRACKER_HUB_URL": dead_url, "DAO_STRICT_COMMIT": "1", "DAO_HOOK_INTERNAL": "1"},
        )
        check(
            r_int.returncode == 0 and "WARN:" not in r_int.stderr and "REJECTED" not in r_int.stderr,
            "TC-138-H15 pre-commit DAO_HOOK_INTERNAL=1 cleanly bypasses tracker preflight",
        )

        # TC-16: pre-push discovers real Python via dao vars MSYS_PYTHON when PATH lacks python
        py_dao = os.path.join(tmp_dir, "py-dao-sh")
        with open(py_dao, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(
                "#!/usr/bin/env bash\n"
                f'echo "MSYS_PYTHON        {sys.executable.replace(chr(92), "/")}"\n'
                f'echo "TRACKER_HUB_URL    {mock_url}"\n'
                "exit 0\n"
            )
        os.chmod(py_dao, os.stat(py_dao).st_mode | stat.S_IEXEC)
        stripped_env = os.environ.copy()
        for k in (
            "TRACKER_HUB_URL",
            "TRACKER_PROJECT_PREFIXES",
            "TRACKER_IGNORE_PREFIXES",
            "DAO_STRICT_PUSH",
            "DAO_ROOT",
            "DAO_PYTHON",
            "MSYS_PYTHON",
        ):
            stripped_env.pop(k, None)
        git_dir = os.path.dirname(os.path.abspath(shutil.which("git") or ""))
        bash_dir = os.path.dirname(os.path.abspath(bash_bin))
        stripped_env["PATH"] = os.pathsep.join([p for p in (git_dir, bash_dir) if p])
        stripped_env["DAO_BIN"] = py_dao
        stripped_env["TRACKER_HUB_URL"] = mock_url
        r_nopy = subprocess.run(
            [bash_bin, pre_push, "origin", "http://127.0.0.1:3000/org/repo.git"],
            cwd=repo,
            input=f"refs/heads/feat/test {sha1} refs/heads/dev/phase2 {base_sha}\n",
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            env=stripped_env,
            check=False,
        )
        check(
            r_nopy.returncode == 0,
            f"TC-138-H16 pre-push discovers Python without python in PATH ({r_nopy.stderr})",
        )

        # ---- DAO-142 Gate 3b: commit-msg shift-left live tracker validation ----
        commit_msg = os.path.join(repo_root, ".githooks", "commit-msg")

        def run_commit_msg(msg_text, extra_env=None):
            msg_file = os.path.join(tmp_dir, "COMMIT_EDITMSG_DAO142")
            with open(msg_file, "w", encoding="utf-8", newline="\n") as fh:
                fh.write(msg_text)
            env = os.environ.copy()
            for k in (
                "TRACKER_HUB_URL",
                "TRACKER_PROJECT_PREFIXES",
                "TRACKER_IGNORE_PREFIXES",
                "DAO_STRICT_COMMIT",
                "DAO_SKIP_TRACKER_COMMIT",
                "DAO_HOOK_INTERNAL",
                "DAO_ROOT",
                "DAO_BIN",
            ):
                env.pop(k, None)
            if extra_env:
                env.update(extra_env)
            build_hook_path_env(env)
            return subprocess.run(
                [bash_bin, commit_msg, msg_file],
                cwd=repo,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                encoding="utf-8",
                errors="replace",
                env=env,
                check=False,
            )

        # TC-142-H17: commit-msg rejects phantom 404 key (BF-851) immediately at commit time
        r_c404 = run_commit_msg(
            "feat(ui): [BF-851] phantom ticket commit\n\n"
            "Issue: BF-851\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": mock_url},
        )
        check(
            r_c404.returncode != 0 and "BF-851" in r_c404.stderr and "HTTP 404" in r_c404.stderr,
            "TC-142-H17 commit-msg fail-closed blocks 404 phantom issue key BF-851",
        )

        # TC-142-H18: commit-msg passes valid live 200 ticket (DAO-138)
        r_c200 = run_commit_msg(
            "feat(gates): [DAO-138] valid ticket commit\n\n"
            "Issue: DAO-138\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": mock_url},
        )
        check(
            r_c200.returncode == 0,
            f"TC-142-H18 commit-msg passes valid live 200 ticket ({r_c200.stderr})",
        )

        # TC-142-H19: commit-msg skips DAO ledger IDs and builtin non-tracker tokens
        r_cskip = run_commit_msg(
            "feat(gates): [DAO-138] ref BFT-999 and S1227-215959\n\n"
            "Issue: DAO-138, S1227-215959, BFT-999\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": mock_url},
        )
        check(
            r_cskip.returncode == 0,
            f"TC-142-H19 commit-msg ignores DAO ledger IDs & BFT-* non-tracker tokens ({r_cskip.stderr})",
        )

        # TC-142-H20: commit-msg warns and allows offline when tracker unreachable (default)
        r_coff = run_commit_msg(
            "feat(gates): [BF-851] offline commit\n\n"
            "Issue: BF-851\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": dead_url},
        )
        check(
            r_coff.returncode == 0 and "WARN: tracker unreachable" in r_coff.stderr,
            "TC-142-H20 commit-msg warns and allows offline commit when tracker unreachable",
        )

        # TC-142-H21: commit-msg hard-blocks unreachable tracker when DAO_STRICT_COMMIT=1
        r_cstrict = run_commit_msg(
            "feat(gates): [BF-851] strict offline commit\n\n"
            "Issue: BF-851\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": dead_url, "DAO_STRICT_COMMIT": "1"},
        )
        check(
            r_cstrict.returncode != 0 and "DAO_STRICT_COMMIT=1" in r_cstrict.stderr,
            "TC-142-H21 commit-msg blocks unreachable tracker when DAO_STRICT_COMMIT=1",
        )

        # TC-142-H22: commit-msg honors DAO_SKIP_TRACKER_COMMIT=1 and Merge exemption
        r_cbypass = run_commit_msg(
            "feat(gates): [BF-851] explicit skip\n\n"
            "Issue: BF-851\nBranch: proj/demo\nSummary: test\nVerify: test\n",
            {"TRACKER_HUB_URL": mock_url, "DAO_SKIP_TRACKER_COMMIT": "1"},
        )
        r_cmerge = run_commit_msg(
            "Merge branch 'feat/t1' into proj/demo\n",
            {"TRACKER_HUB_URL": mock_url, "DAO_STRICT_COMMIT": "1"},
        )
        check(
            r_cbypass.returncode == 0 and r_cmerge.returncode == 0,
            "TC-142-H22 commit-msg honors DAO_SKIP_TRACKER_COMMIT=1 and Merge exemption",
        )

        # TC-142-H23: commit-msg survives non-MSYS PATH (no python) when `dao vars` exits 1 (pipefail regression B-1)
        fail_dao = os.path.join(tmp_dir, "fail-dao-sh")
        with open(fail_dao, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("#!/usr/bin/env bash\nexit 1\n")
        os.chmod(fail_dao, os.stat(fail_dao).st_mode | stat.S_IEXEC)
        msg_nopy = os.path.join(tmp_dir, "COMMIT_EDITMSG_NOPY")
        with open(msg_nopy, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(
                "feat(gates): [DAO-138] no-python-in-path commit\n\n"
                "Issue: DAO-138\nBranch: proj/demo\nSummary: fallback test\nVerify: test\n"
            )
        nopy_env = os.environ.copy()
        for k in (
            "TRACKER_HUB_URL",
            "DAO_ROOT",
            "DAO_PYTHON",
            "MSYS_PYTHON",
            "MSYSTEM_PREFIX",
            "MINGW_PREFIX",
        ):
            nopy_env.pop(k, None)
        nopy_env["PATH"] = os.pathsep.join([p for p in (git_dir, bash_dir) if p])
        nopy_env["DAO_BIN"] = fail_dao
        r_cnopy = subprocess.run(
            [bash_bin, commit_msg, msg_nopy],
            cwd=repo,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            env=nopy_env,
            check=False,
        )
        check(
            r_cnopy.returncode == 0,
            f"TC-142-H23 commit-msg survives no-python PATH & failing dao vars ({r_cnopy.stderr})",
        )
    finally:
        server.shutdown()
        server.server_close()
        _rmtree_force(tmp_dir)

    print(f"test_githooks: {PASS_COUNT} passed, {FAIL_COUNT} failed")
    return 0 if FAIL_COUNT == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
