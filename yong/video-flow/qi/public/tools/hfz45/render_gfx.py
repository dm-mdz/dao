#!/usr/bin/env python3
"""跨平台 AE 图形逐个合成渲染（等价于 render_gfx.ps1）：
<R>/fx/G_v1/图形_v1.aep 里的 G_* → <R>/fx/G_v1/G_<id>_v1.mov（ProRes 30p），已存在跳过；日志 render.log。
"""
import argparse
import datetime
import json
import os
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _xplat import VP, norm_root, pjoin  # noqa: E402


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description='跨平台 AE 图形渲染（等价于 render_gfx.ps1）')
    ap.add_argument('-R', '--root', required=True, help='本期工程根')
    ap.add_argument('--list', '-list', dest='comp_list', default='', help='可选：逗号分隔的合成 id 列表')
    args = ap.parse_args(argv)

    R = norm_root(args.root)
    ae = VP('aerender')
    mp = VP('msys_python')
    G = pjoin(R, 'fx', 'G_v1')
    log_path = os.path.join(G, 'render.log')
    os.makedirs(G, exist_ok=True)

    def append_log(line: str) -> None:
        with open(log_path, 'a', encoding='utf-8') as f:
            f.write(line + '\n')

    with open(log_path, 'w', encoding='utf-8') as f:
        f.write(f'start {datetime.datetime.now():%Y-%m-%d %H:%M:%S}\n')

    # 渲前体检 AE 脚本（不拦渲染）
    try:
        jsx_check = Path(__file__).resolve().parent / 'jsx_check.py'
        env = dict(os.environ, PYTHONIOENCODING='utf-8', PYTHONUTF8='1')
        r = subprocess.run(
            [mp, str(jsx_check), 'lint', os.path.join(G, 'ae'), '--out', os.path.join(G, 'ae', 'jsx_check.txt')],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env,
        )
        if r.returncode == 1:
            append_log(f'WARN jsx_check: AE script errors, see {os.path.join(G, "ae", "jsx_check.txt")} (render continues)')
        else:
            append_log(f'jsx_check exit={r.returncode}')
    except Exception as e:
        append_log(f'jsx_check not run: {e}')

    ev = json.loads(Path(G, 'ae', 'events.json').read_text(encoding='utf-8-sig'))
    ids = [x.strip() for x in args.comp_list.split(',') if x.strip()] if args.comp_list else list(ev.keys())

    failed = 0
    for cid in ids:
        out = os.path.join(G, f'G_{cid}_v1.mov')
        if os.path.exists(out):
            append_log(f'skip {cid}')
            continue
        aer_log = os.path.join(G, f'_aer_{cid}.txt')
        with open(aer_log, 'w', encoding='utf-8') as lf:
            subprocess.run(
                [ae, '-project', os.path.join(G, '图形_v1.aep'), '-comp', f'G_{cid}',
                 '-output', out, '-OMtemplate', '高品质', '-RStemplate', '最佳设置'],
                stdout=lf, stderr=subprocess.STDOUT,
            )
        if os.path.exists(out):
            append_log(f'ok {cid} {datetime.datetime.now():%H:%M:%S}')
        else:
            append_log(f'FAIL {cid}')
            failed += 1

    append_log(f'DONE {datetime.datetime.now():%Y-%m-%d %H:%M:%S}')
    return 1 if failed else 0


if __name__ == '__main__':
    raise SystemExit(main())
