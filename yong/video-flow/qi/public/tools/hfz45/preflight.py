#!/usr/bin/env python3
"""跨平台开工自检（等价于 preflight.ps1）：检查磁盘空间、制作库、显存/统一内存、CutBuddy、可选 TTS 与达芬奇。
用法：python preflight.py [-P <工程根>] [--resolve] [--tts]
任何一项 FAIL 写通知并退出码 1。
"""
import argparse
import json
import os
import platform
import shutil
import ssl
import subprocess
import sys
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _xplat import VP, VU, send_notify  # noqa: E402


def _http_get(url: str, headers=None, timeout: int = 5):
    ctx = ssl._create_unverified_context() if url.startswith('https://') else None
    opener = urllib.request.build_opener(
        urllib.request.ProxyHandler({}),
        urllib.request.HTTPSHandler(context=ctx) if ctx else urllib.request.HTTPHandler(),
    )
    req = urllib.request.Request(url, headers=headers or {})
    with opener.open(req, timeout=timeout) as r:
        return r.status, r.read()


def check_memory():
    if shutil.which('nvidia-smi'):
        try:
            g = subprocess.run(
                ['nvidia-smi', '--query-gpu=memory.used,memory.total', '--format=csv,noheader,nounits'],
                capture_output=True, text=True, check=True, timeout=5,
            ).stdout.strip().splitlines()[0].split(',')
            apps = subprocess.run(
                ['nvidia-smi', '--query-compute-apps=process_name,used_memory', '--format=csv,noheader'],
                capture_output=True, text=True, timeout=5,
            ).stdout.strip().replace('\n', '；')
            used, total = int(g[0].strip()), int(g[1].strip())
            return '显卡显存', used < 5000, f'已用 {used}/{total} MB；占用：{apps or "无"}'
        except Exception as e:
            return '显卡显存', False, f'nvidia-smi 查询失败：{e}'
    try:
        import psutil
        vm = psutil.virtual_memory()
        avail_gb = vm.available / (1024 ** 3)
        total_gb = vm.total / (1024 ** 3)
        return '统一内存', avail_gb > 4.0, f'可用 {avail_gb:.1f}/{total_gb:.1f} GB（{platform.system()} {platform.machine()}）'
    except Exception:
        return '统一内存', True, f'{platform.system()} {platform.machine()}（未装 psutil，跳过内存采样）'


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description='跨平台开工自检（等价于 preflight.ps1）')
    ap.add_argument('-P', '--project', default='', help='本期工程根（可选）')
    ap.add_argument('--resolve', '-Resolve', action='store_true', help='同时检查达芬奇脚本接口')
    ap.add_argument('--tts', '-Tts', action='store_true', help='同时检查配音服务')
    args = ap.parse_args(argv)

    rows = []
    bad = 0

    def row(name, ok, note=''):
        nonlocal bad
        rows.append((name, 'OK' if ok else 'FAIL', note))
        if not ok:
            bad += 1

    # 1. 磁盘空间（优先检查 runtime_root 所在外置盘，以及可选工程盘）
    rt = Path(VP('runtime_root'))
    disk_target = rt if rt.exists() else Path(__file__).resolve().parent
    free_gb = round(shutil.disk_usage(disk_target).free / (1024 ** 3), 1)
    row(f'运行盘 {disk_target}', free_gb > 60, f'剩 {free_gb} GB（出一期约要 40 GB）')

    # 2. 制作库
    lib = VP('library_root')
    row(f'制作库 {lib}', os.path.exists(lib), '')

    # 3. 显存 / 统一内存
    row(*check_memory())

    # 4. CutBuddy 审片服务
    try:
        cb_url = VU('cutbuddy_review').rstrip('/') + '/api/projects'
        _, body = _http_get(cb_url, headers={'X-CutBuddy-Client': 'cutbuddy-mcp'}, timeout=5)
        cnt = len(json.loads(body.decode('utf-8', 'replace')))
        row('CutBuddy 审片', True, f'{cnt} 个工程')
    except Exception:
        row('CutBuddy 审片', False, '没起来（可按本机配置拉起 CutBuddy 或 workbench）')

    # 5. 可选 TTS
    if args.tts:
        try:
            tts_url = VU('tts').rstrip('/') + '/config'
            _http_get(tts_url, timeout=5)
            row('配音服务 7860', True, VU('tts'))
        except Exception:
            row('配音服务 7860', False, '没开：Mac 用 indextts2-local/start_mac.sh 启动（单独跑）')

    # 6. 可选 DaVinci Resolve
    if args.resolve:
        guard = Path(__file__).resolve().parent / 'resolve_guard.py'
        r = subprocess.run([sys.executable, str(guard)], capture_output=True, text=True)
        row('达芬奇', r.returncode == 0, (r.stdout + r.stderr).strip()[:200])

    for name, st, note in rows:
        print(f'{st:4s}  {name:32s}  {note}')

    if bad:
        failed = '、'.join(n for n, st, _ in rows if st == 'FAIL')
        send_notify('开工自检', f'{bad} 项没过：{failed}', level='error')
        return 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
