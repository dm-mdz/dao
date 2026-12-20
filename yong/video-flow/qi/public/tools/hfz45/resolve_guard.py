#!/usr/bin/env python3
"""跨平台达芬奇出片前检查（等价于 resolve_guard.ps1）：
没开就拉起 DaVinci Resolve，轮询 DaVinciResolveScript.scriptapp('Resolve') 确认可接命令。
退出码 0 = 就绪；1 = 超时或需人工处理（例如弹窗/未开外部脚本设置）。
"""
import argparse
import os
import platform
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _xplat import VP, send_notify  # noqa: E402


def _resolve_running() -> bool:
    if platform.system() == 'Darwin':
        return subprocess.run(['pgrep', '-x', 'Resolve'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    if os.name == 'nt':
        r = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq Resolve.exe'], capture_output=True, text=True)
        return 'Resolve.exe' in r.stdout
    return subprocess.run(['pgrep', '-f', 'resolve'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


def _launch_resolve() -> None:
    exe = VP('resolve_exe')
    if platform.system() == 'Darwin':
        app = Path('/Applications/DaVinci Resolve/DaVinci Resolve.app')
        if app.exists():
            subprocess.Popen(['open', '-a', str(app)])
        else:
            subprocess.Popen([exe])
    else:
        subprocess.Popen([exe])


def _probe_api(mp: str, modules_dir: str, script_lib: str) -> tuple[bool, str]:
    code = (
        "import sys, os; "
        f"sys.path.insert(0, {modules_dir!r}); "
        f"os.environ['RESOLVE_SCRIPT_LIB'] = {script_lib!r}; "
        "import DaVinciResolveScript as d; "
        "r = d.scriptapp('Resolve'); "
        "pm = r.GetProjectManager() if r else None; "
        "print('API_OK ' + str(r.GetVersionString()) if (r and pm) else 'API_NO')"
    )
    r = subprocess.run([mp, '-c', code], capture_output=True, text=True, timeout=20)
    out = (r.stdout or '').strip()
    if 'API_OK' in out:
        return True, out
    return False, (out or r.stderr or '').strip()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description='跨平台达芬奇出片前检查（等价于 resolve_guard.ps1）')
    ap.add_argument('--wait-api', '-WaitApi', type=int, default=180, help='等待脚本接口就绪的最长秒数（默认 180）')
    ap.add_argument('--no-launch', action='store_true', help='仅探测不自动拉起 Resolve')
    args = ap.parse_args(argv)

    mp = VP('msys_python')
    modules_dir = VP('resolve_modules')
    script_lib = VP('resolve_dll')

    if not _resolve_running():
        if args.no_launch:
            print('resolve not running (--no-launch)', flush=True)
            return 1
        _launch_resolve()
        time.sleep(15)

    t0 = time.monotonic()
    last_msg = ''
    while time.monotonic() - t0 < args.wait_api:
        ok, msg = _probe_api(mp, modules_dir, script_lib)
        last_msg = msg
        if ok:
            print(f'resolve ready ({msg})', flush=True)
            return 0
        time.sleep(5)

    note = (
        f'达芬奇 {args.wait_api} 秒内没接上脚本接口（可能未开「偏好设置 → 系统 → 常规 → 外部脚本使用：本地」或有弹窗挡着；'
        f'最后探测：{last_msg[:120]}），停下等人处理'
    )
    send_notify('达芬奇检查', note, level='error')
    print(note, file=sys.stderr, flush=True)
    return 1


if __name__ == '__main__':
    raise SystemExit(main())
