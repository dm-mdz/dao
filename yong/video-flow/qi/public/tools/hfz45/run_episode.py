#!/usr/bin/env python3
"""跨平台通用出片链主控入口（完整等价复刻 run_episode.ps1，兼容 macOS / Windows / Linux）：
支持全部步骤、阶段关口 stage_gate.py、ClearBridges、Stash、audfast、run_issues 汇总与通知。

用法：
  python3 run_episode.py --root <工程根> --ver v3 --deliv <期次>_整片_v1.2.mp4 [--from kwsub] [--to post]
  （也兼容 -P / --project-dir 与 PowerShell 参数写法：-P ... -Ver v3 -Deliv ... -From kwsub -To post -NoBeat -WarnOnly -Project ...）
"""
import argparse
import datetime
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import List, Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _xplat import VP, aac_codec, default_column_key, ffmpeg_bin, norm_root, pjoin, send_notify

STEPS = [
    'narr', 'beat', 'asr', 'events', 'edl', 'gfxrender', 'gfxpad', 'fetch',
    'conform', 'ocr', 'kwsub', 'subcheck', 'hints', 'aud', 'stems', 'xml',
    'sec', 'dv', 'post', 'bridges', 'pass2', 'sheets', 'audfast',
]
GATES = [('events', 'S5'), ('edl', 'S6'), ('pass2', 'S7')]

_PS_FLAG_MAP = {
    '-Ver': '--ver',
    '-Deliv': '--deliv',
    '-From': '--from',
    '-To': '--to',
    '-C1': '--c1',
    '-NoBeat': '--no-beat',
    '-Base': '--base',
    '-Board': '--board',
    '-WarnOnly': '--warn-only',
    '-Project': '--project',
}


def normalize_argv(argv):
    return [_PS_FLAG_MAP.get(a, a) for a in argv]


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description='跨平台通用出片链主控（等价于 run_episode.ps1）')
    ap.add_argument('-P', '--root', '--project-dir', dest='root', required=True, help='工程根路径')
    ap.add_argument('--ver', default='v3', help='内部版本（默认 v3）')
    ap.add_argument('--deliv', default='', help='交付文件名（不给就不出交付 mp4）')
    ap.add_argument('--from', dest='step_from', default='narr', help='起始步骤（默认 narr）')
    ap.add_argument('--to', dest='step_to', default='sheets', help='结束步骤（默认 sheets）')
    ap.add_argument('--c1', default='', help='对拍用的 c1 音乐文件（可选，不给自动找 jy_c1_*）')
    ap.add_argument('--no-beat', action='store_true', help='不对拍（只跑旁白，不挪停顿）')
    ap.add_argument('--base', default='', help='audfast 用：上一版交付 mp4')
    ap.add_argument('--board', default='', help='本轮评审台看板（可选）')
    ap.add_argument('--warn-only', action='store_true', help='关口只提示不拦（仅用户决定时开启）')
    ap.add_argument('--project', default='', help='达芬奇工程名（不给读 production/resolve_project.txt）')
    return ap


def build_audfast_cmd(
    ff: str,
    base_mp4: str,
    stems_dir: str,
    out_mp4: str,
    audio_codec: Optional[str] = None,
) -> List[str]:
    """构建 audfast 换音快速通道命令（视频流直拷，音频按平台选用 AAC 编码器）。"""
    codec = aac_codec() if audio_codec is None else audio_codec
    return [
        ff, '-v', 'error', '-y', '-i', base_mp4,
        '-i', os.path.join(stems_dir, 'narration.wav'),
        '-i', os.path.join(stems_dir, 'music.wav'),
        '-i', os.path.join(stems_dir, 'fx.wav'),
        '-i', os.path.join(stems_dir, 'bg.wav'),
        '-i', os.path.join(stems_dir, 'des.wav'),
        '-filter_complex', '[1:a][2:a][3:a][4:a][5:a]amix=inputs=5:normalize=0:duration=longest[a]',
        '-map', '0:v:0', '-map', '[a]', '-c:v', 'copy', '-c:a', codec, '-b:a', '320k',
        '-shortest', '-movflags', '+faststart', '-map_metadata', '-1', out_mp4,
    ]


def _first_match(patterns):
    for pat in patterns:
        hits = sorted(glob.glob(pat))
        if hits:
            return hits[0]
    return ''


def main(argv=None) -> int:
    raw_argv = sys.argv[1:] if argv is None else list(argv)
    args = build_parser().parse_args(normalize_argv(raw_argv))

    T = str(Path(__file__).resolve().parent)
    tools_root = str(Path(T).parent)
    gp, mp, pp = VP('gpu_python'), VP('msys_python'), VP('pron_python')
    ff, fp = ffmpeg_bin('ffmpeg'), ffmpeg_bin('ffprobe')
    ff_dir = str(Path(ff).parent) if os.path.sep in ff else ''

    base_env = dict(
        os.environ,
        PYTHONUTF8='1',
        PYTHONIOENCODING='utf-8',
        OPENCV_LOG_LEVEL='ERROR',
        VW3_TOOLS=tools_root,
    )
    if ff_dir:
        base_env['PATH'] = ff_dir + os.pathsep + base_env.get('PATH', '')

    R = norm_root(args.root)
    Ver = args.ver
    Deliv = args.deliv
    From = args.step_from
    To = args.step_to
    V = pjoin(R, 'review', 'v1')
    log_path = pjoin(R, 'tmp', f'run_episode_{Ver}.txt')
    for d in (pjoin(R, 'tmp'), pjoin(R, 'tmp', '_to_delete'), pjoin(R, 'deliver', '_to_delete')):
        os.makedirs(d, exist_ok=True)

    leaf = os.path.basename(R)
    m_num = re.search(r'_(\d{3})_', leaf)
    if not m_num:
        raise SystemExit(f'工程目录名中找不到三位数期号（_NNN_）：{leaf}')
    num = int(m_num.group(1))
    tag = f'{num:03d}'

    rp_path = pjoin(R, 'production', 'resolve_project.txt')
    os.makedirs(os.path.dirname(rp_path), exist_ok=True)
    if args.project:
        NAME = args.project
    elif os.path.exists(rp_path):
        NAME = Path(rp_path).read_text(encoding='utf-8-sig').strip()
    else:
        NAME = leaf
    if not os.path.exists(rp_path):
        Path(rp_path).write_text(NAME + '\n', encoding='utf-8')
    else:
        recorded = Path(rp_path).read_text(encoding='utf-8-sig').strip()
        if recorded != NAME:
            raise SystemExit(f'本期记录的达芬奇工程是 {recorded}，和 --project {NAME} 不一致：确认后改 {rp_path} 再跑')

    TLN = f'{NAME}_{Ver}'
    OUTN = f'FULL{num}{Ver}_mix'
    STEMS = f'stems_final_{Ver}'
    AUD = _first_match([pjoin(R, 'production', 'scripts', 'aud*.py')])
    picks_cands = [
        p for p in sorted(glob.glob(pjoin(R, 'production', 'picks*.json')))
        if not re.search(r'_v1|原', os.path.basename(p))
    ]
    PICKS = picks_cands[0] if picks_cands else ''
    C1 = args.c1
    if not C1:
        C1 = _first_match([
            pjoin(R, 'source', 'music', 'jy_c1_*'),
            os.path.join(VP('column_assets', default_column_key()), '配乐', 'jy_c1_*'),
        ])

    if From not in STEPS or To not in STEPS:
        raise SystemExit(f'步骤名不对：{From} / {To}')
    i0, i1 = STEPS.index(From), STEPS.index(To)

    issues = []
    no_bridge = False
    br_cleared = False

    def L(msg: str) -> None:
        with open(log_path, 'a', encoding='utf-8') as f:
            f.write(f'{msg} {datetime.datetime.now():%Y-%m-%d %H:%M:%S}\n')

    def Fail(msg: str):
        L(f'FAIL {msg}')
        send_notify(f'出片链停了：{tag} {Ver}', msg, level='error')
        raise SystemExit(1)

    def Warn(msg: str) -> None:
        L(f'WARN {msg}')
        issues.append(msg)

    def run_cmd(cmd, env=None, out_log=None) -> int:
        target = out_log or log_path
        with open(target, 'a', encoding='utf-8') as lf:
            r = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, env=env or base_env)
        return r.returncode

    def Py(exe, argv_list, what, env=None) -> None:
        rc = run_cmd([exe, *argv_list], env=env)
        if rc != 0:
            Fail(f'{what} 退出码 {rc}（看 {log_path}）')

    def PyW(exe, argv_list, what, env=None) -> bool:
        rc = run_cmd([exe, *argv_list], env=env)
        if rc != 0:
            Warn(f'{what} 退出码 {rc}（记下接着做）')
            return False
        return True

    def Stash(filepath: str) -> None:
        if not os.path.exists(filepath):
            return
        deliv_prefix = os.path.normpath(pjoin(R, 'deliver')) + os.sep
        norm_f = os.path.normpath(filepath)
        dst_dir = pjoin(R, 'deliver', '_to_delete') if norm_f.startswith(deliv_prefix) else pjoin(R, 'tmp', '_to_delete')
        os.makedirs(dst_dir, exist_ok=True)
        stem, ext = os.path.splitext(os.path.basename(filepath))
        ts = datetime.datetime.now().strftime('%m%d_%H%M')
        shutil.move(filepath, os.path.join(dst_dir, f'{stem}_{ts}{ext}'))

    def Gate(stage: str) -> None:
        ga = [os.path.join(tools_root, 'stage_gate.py'), R, stage, Ver, '--tag', tag]
        if args.board:
            ga += ['--board', args.board]
        if args.warn_only:
            ga.append('--warn-only')
        rc = run_cmd([gp, *ga])
        if args.warn_only:
            Warn(f'关口 {stage} 用了 --warn-only（只提示不拦，用户决定）：看 production/核对/关口_{stage}_{Ver}.md')
        elif rc != 0:
            Fail(f'关口 {stage} 不通过：看 production/核对/关口_{stage}_{Ver}.md，查原因、改、整关口重查后再从下一阶段续跑')
        L(f'关口 {stage} 通过')

    def Render(deliv_name: str) -> None:
        rc_g = run_cmd([gp, os.path.join(T, 'resolve_guard.py')])
        if rc_g != 0:
            Fail('达芬奇没准备好（见通知）')
        Stash(pjoin(R, 'tmp', f'{OUTN}.mov'))
        if deliv_name:
            Stash(pjoin(R, 'deliver', deliv_name))
        Py(mp, [os.path.join(T, 'dv_build.py'), R, Ver, NAME, TLN, OUTN, STEMS], 'dv_build')
        if not os.path.exists(pjoin(R, 'tmp', f'{OUTN}.mov')):
            Fail('达芬奇没出母版')
        sl = pjoin(R, 'tmp', f'sec_lost_{Ver}.txt')
        if os.path.exists(sl) and Path(sl).read_text(encoding='utf-8').strip():
            Warn(f'有镜头的二级 LUT 没套上、退回了 look_v2（见 {sl}）')
        if deliv_name:
            rc_p = subprocess.run(
                [gp, os.path.join(T, 'post.py'), '-P', R, '--ver', Ver, '--outn', OUTN, '--stems', STEMS, '--deliv', deliv_name],
                env=base_env,
            ).returncode
            if rc_p == 2:
                Warn(f'qa 有工具没跑成（交付 mp4 已出，补跑见 tmp/post_{Ver}.log）')
            elif rc_p != 0 or not os.path.exists(pjoin(R, 'deliver', deliv_name)):
                Fail(f'post 失败（转码，看 tmp/post_{Ver}.log）')
            shutil.copy2(os.path.join(V, f'narr_timing_{Ver}.json'), os.path.join(V, f'narr_timing_{Ver}_出片时.json'))

    def ClearBridges() -> None:
        nonlocal br_cleared
        if br_cleared:
            return
        br_cleared = True
        pkg_dir = pjoin(R, f'pkg_{Ver}')
        os.makedirs(pkg_dir, exist_ok=True)
        bj = os.path.join(pkg_dir, 'bridges.json')
        if os.path.exists(bj):
            old = Path(bj).read_text(encoding='utf-8-sig').strip()
            if old not in ('[]', ''):
                Stash(bj)
                L('旧 bridges.json 已挪进 tmp/_to_delete（第一次出片不带桥接）')
        Path(bj).write_text('[]', encoding='utf-8')
        fj = os.path.join(pkg_dir, 'focus.json')
        if os.path.exists(fj):
            Stash(fj)
            L('旧 focus.json 已挪进 tmp/_to_delete（第一次出片不带焦点虚实衔接）')

    L(f'start steps {From}..{To}  {NAME} {TLN} {OUTN}  aud={os.path.basename(AUD)} picks={os.path.basename(PICKS)}')
    pf_rc = run_cmd([gp, os.path.join(T, 'preflight.py'), '-P', R])
    if pf_rc != 0:
        Warn('开工自检有项没过（显存/内存占用、离线审片工具未开等，见本次日志开头的表）：不影响后面步骤就接着做')

    if From != 'audfast':
        for step_key, stage in GATES:
            if i0 > STEPS.index(step_key):
                Gate(stage)

    gate_map = dict(GATES)
    for idx in range(i0, i1 + 1):
        s = STEPS[idx]
        L(f'> {s}')
        if s in ('aud', 'stems', 'xml'):
            ClearBridges()

        if s == 'narr':
            Py(gp, [os.path.join(T, 'narr.py'), os.path.join(V, f'narr_cfg_{Ver}.json')], 'narr')
        elif s == 'beat':
            if not args.no_beat and C1:
                Py(gp, [AUD, R, Ver], 'aud(对拍前)')
                shutil.copy2(os.path.join(V, f'narration_{Ver}.wav'), pjoin(R, 'tmp', f'narration_{Ver}_对拍前.wav'))
                shutil.copy2(os.path.join(V, f'narr_cfg_{Ver}.json'), pjoin(R, 'tmp', f'narr_cfg_{Ver}_对拍前.json'))
                asr_pre_log = os.path.join(V, f'asr_{Ver}_对拍前.log')
                with open(asr_pre_log, 'w', encoding='utf-8') as lf:
                    rc_pre = subprocess.run([pp, '-X', 'utf8', os.path.join(T, 'asr.py'), V, Ver, pjoin(R, 'drafts', '读音', 'tts_lines.json')], stdout=lf, stderr=subprocess.STDOUT, env=base_env).returncode
                if rc_pre == 0:
                    shutil.copy2(os.path.join(V, f'check_{Ver}.json'), os.path.join(V, f'check_{Ver}_对拍前.json'))
                else:
                    Warn('对拍前的转写没跑成，对拍后无法对比内容')
                env_beat = dict(base_env, BEAT_CFG=os.path.join(V, f'narr_cfg_{Ver}.json'))
                ok = PyW(gp, [os.path.join(T, 'beat.py'), R, Ver, 'c1', C1], 'beat', env=env_beat)
                if not ok:
                    shutil.copy2(pjoin(R, 'tmp', f'narr_cfg_{Ver}_对拍前.json'), os.path.join(V, f'narr_cfg_{Ver}.json'))
                    Warn('对拍没做成：已恢复对拍前的旁白配置，用不对拍的旁白接着做')
                Py(gp, [os.path.join(T, 'narr.py'), os.path.join(V, f'narr_cfg_{Ver}.json')], 'narr(对拍后)')
                if ok:
                    env_dry = dict(base_env, BEAT_DRY='1')
                    if PyW(gp, [os.path.join(T, 'beat.py'), R, Ver, 'c1', C1], 'beat 实测', env=env_dry):
                        shutil.copy2(os.path.join(V, f'beatplan_{Ver}_dry.json'), os.path.join(V, f'beatplan_{Ver}_dry_对拍后实测.json'))
        elif s == 'asr':
            asr_log = os.path.join(V, f'asr_{Ver}.log')
            with open(asr_log, 'w', encoding='utf-8') as lf:
                rc_asr = subprocess.run([pp, '-X', 'utf8', os.path.join(T, 'asr.py'), V, Ver, pjoin(R, 'drafts', '读音', 'tts_lines.json')], stdout=lf, stderr=subprocess.STDOUT, env=base_env).returncode
            if rc_asr != 0:
                Warn(f'读音转写检查没跑成（看 review/v1/asr_{Ver}.log），送审前要补')
            elif os.path.exists(os.path.join(V, f'check_{Ver}_对拍前.json')):
                a_ck = json.loads(Path(V, f'check_{Ver}_对拍前.json').read_text(encoding='utf-8'))
                b_ck = json.loads(Path(V, f'check_{Ver}.json').read_text(encoding='utf-8'))
                n0, n1 = len(a_ck.get('P', [])), len(b_ck.get('P', []))
                L(f'对拍前后转写异常 {n0} → {n1}')
                if n1 > n0:
                    Warn(f'对拍后转写异常从 {n0} 处增加到 {n1} 处：先听新增的那几段，确认是对拍切坏了还是转写本身不稳；要撤回对拍，用 tmp/narr_cfg_{Ver}_对拍前.json 换回去后从 narr 重跑')
        elif s == 'events':
            ev = _first_match([pjoin(R, 'production', 'scripts', 'events*.py')])
            if not ev:
                Fail('本期没有 production/scripts/events*.py（从 templates/events_template.py 按本期设计改）')
            Py(gp, [ev, R, Ver], 'events')
        elif s == 'edl':
            Py(gp, [os.path.join(T, 'edl.py'), R, Ver, PICKS, VP('videos_index')], 'edl')
        elif s == 'gfxrender':
            if not os.path.exists(pjoin(R, 'fx', 'G_v1', '图形_v1.aep')):
                Fail('还没有 AE 图形工程 fx/G_v1/图形_v1.aep：先在交互 AE 里建（qi-cards-and-charts），再 --from gfxrender 续跑')
            run_cmd([gp, os.path.join(T, 'render_gfx.py'), '-R', R])
            rlog = pjoin(R, 'fx', 'G_v1', 'render.log')
            if os.path.exists(rlog):
                bad_lines = [ln for ln in Path(rlog).read_text(encoding='utf-8', errors='replace').splitlines() if ln.startswith('FAIL')]
                if bad_lines:
                    Fail(f'图形渲染失败：{len(bad_lines)} 个（看 fx/G_v1/render.log）')
        elif s == 'gfxpad':
            Py(gp, [os.path.join(T, 'gfxpad.py'), R], 'gfxpad')
        elif s == 'fetch':
            Py(mp, [os.path.join(T, 'fetch_src.py'), R, Ver], 'fetch_src')
        elif s == 'conform':
            rc_c = run_cmd([gp, os.path.join(T, 'conform.py'), R, Ver], out_log=pjoin(R, 'tmp', f'conform_{Ver}_out.log'))
            if rc_c != 0:
                Fail('conform（看 tmp/conform_*_out.log）')
        elif s == 'ocr':
            cutoff = time.time() - 6 * 3600
            new_b = [os.path.basename(p) for p in sorted(glob.glob(pjoin(R, 'source', 'conform', 'B_*.mov'))) if os.path.getmtime(p) > cutoff]
            if new_b:
                rc_o = run_cmd([gp, os.path.join(T, 'ocr.py'), R, *new_b], out_log=pjoin(R, 'tmp', f'ocr_{Ver}.log'))
                if rc_o != 0:
                    Warn(f'画面带字检查没跑成（看 tmp/ocr_{Ver}.log）')
            L(f'ocr 新镜头 {len(new_b)} 个：要看 tmp/ocr_{Ver}.log 的命中，逐条写结论')
        elif s == 'kwsub':
            env_kw = dict(base_env, KW_LAYOUT='C', SUB_FORCE='1')
            Py(gp, [os.path.join(T, 'kwsub.py'), R, Ver], 'kwsub', env=env_kw)
        elif s == 'subcheck':
            if run_cmd([gp, os.path.join(T, 'subcheck.py'), R, Ver]) != 0:
                Warn(f'字幕检查查出错（看 review/v1/subcheck_{Ver}.json）：接着出片，送审前要改')
        elif s == 'hints':
            PyW(gp, [os.path.join(T, 'refhints.py'), R, Ver], 'refhints')
        elif s == 'aud':
            Py(gp, [AUD, R, Ver], 'aud')
        elif s == 'stems':
            Py(gp, [os.path.join(T, 'stems_final.py'), R, f'stems_{Ver}', STEMS], 'stems_final')
        elif s == 'xml':
            Py(gp, [os.path.join(T, 'xmlgrade.py'), R, Ver, TLN], 'xmlgrade')
        elif s == 'sec':
            if not PyW(gp, [os.path.join(T, 'sec_shots.py'), R, Ver, f'sec_{tag}'], 'sec_shots'):
                Stash(os.path.join(V, f'sec_{Ver}.json'))
                Warn('二级调色没做成：本次全片只用一级 + 风格 LUT')
        elif s == 'dv':
            Render('')
        elif s == 'post':
            if Deliv:
                d1 = re.sub(r'\.mp4$', '_桥接前.mp4', Deliv)
                rc_p = subprocess.run(
                    [gp, os.path.join(T, 'post.py'), '-P', R, '--ver', Ver, '--outn', OUTN, '--stems', STEMS, '--deliv', d1],
                    env=base_env,
                ).returncode
                if rc_p == 2:
                    Warn(f'qa 有工具没跑成（桥接前版本），看 tmp/post_{Ver}.log')
                elif rc_p != 0:
                    Fail(f'post 失败（看 tmp/post_{Ver}.log）')
                cont = pjoin(R, 'tmp', f'qa_{Ver}', 'continuity.json')
                if os.path.exists(cont):
                    shutil.copy2(cont, pjoin(R, 'tmp', f'continuity_{Ver}a.json'))
                else:
                    no_bridge = True
                    Warn('没有切点检查结果，漏光桥接做不了')
        elif s == 'bridges':
            if not no_bridge:
                if not PyW(gp, [os.path.join(T, 'bridges.py'), R, Ver, pjoin(R, 'tmp', f'continuity_{Ver}a.json')], 'bridges'):
                    no_bridge = True
        elif s == 'pass2':
            if no_bridge and Deliv:
                d1_path = pjoin(R, 'deliver', re.sub(r'\.mp4$', '_桥接前.mp4', Deliv))
                if os.path.exists(d1_path):
                    shutil.copy2(d1_path, pjoin(R, 'deliver', Deliv))
                Warn('没做漏光桥接：交付的是不带桥接的版本')
            else:
                Py(gp, [AUD, R, Ver], 'aud(2)')
                Py(gp, [os.path.join(T, 'stems_final.py'), R, f'stems_{Ver}', STEMS], 'stems(2)')
                Py(gp, [os.path.join(T, 'xmlgrade.py'), R, Ver, TLN], 'xml(2)')
                Py(gp, [os.path.join(T, 'sec_shots.py'), R, Ver, f'sec_{tag}'], 'sec(2)')
                if Deliv:
                    Stash(pjoin(R, 'deliver', re.sub(r'\.mp4$', '_桥接前.mp4', Deliv)))
                Render(Deliv)
        elif s == 'audfast':
            if not Deliv or not args.base or not os.path.exists(args.base):
                Fail('audfast 要 --deliv 新文件名和 --base 上一版 mp4')
            Py(gp, [os.path.join(T, 'timing_same.py'), os.path.join(V, f'narr_timing_{Ver}_出片时.json'), os.path.join(V, f'narr_timing_{Ver}.json')], '旁白时间变了，不能走快速通道（改走 --from aud 整片重出）')
            Py(gp, [AUD, R, Ver], 'aud')
            Py(gp, [os.path.join(T, 'stems_final.py'), R, f'stems_{Ver}', STEMS], 'stems_final')
            sd = os.path.join(V, STEMS)
            out_mp4 = pjoin(R, 'deliver', Deliv)
            if os.path.abspath(out_mp4) == os.path.abspath(args.base):
                Fail('audfast 的新文件名不能和 --base 一样')
            Stash(out_mp4)
            rc_af = run_cmd(build_audfast_cmd(ff, args.base, sd, out_mp4))
            if rc_af != 0 or not os.path.exists(out_mp4):
                Fail('audfast 合成失败')
            fb = subprocess.run([fp, '-v', 'error', '-count_packets', '-select_streams', 'v:0', '-show_entries', 'stream=nb_read_packets', '-of', 'csv=p=0', args.base], capture_output=True, text=True).stdout.strip()
            fo = subprocess.run([fp, '-v', 'error', '-count_packets', '-select_streams', 'v:0', '-show_entries', 'stream=nb_read_packets', '-of', 'csv=p=0', out_mp4], capture_output=True, text=True).stdout.strip()
            L(f'audfast 帧数 上一版 {fb} / 新 {fo}')
            if fb != fo:
                Fail(f'audfast 帧数对不上：{fb} / {fo}')
        elif s == 'sheets':
            if Deliv:
                sh_dir = pjoin(R, 'review', Ver, '抽帧')
                os.makedirs(sh_dir, exist_ok=True)
                PyW(gp, [os.path.join(T, 'review_sheets.py'), pjoin(R, 'deliver', Deliv), os.path.join(V, f'edl_{Ver}.json'), os.path.join(sh_dir, f's{num}{Ver}')], 'review_sheets')

        L(f'< {s}')
        if s in gate_map:
            Gate(gate_map[s])
        if s == 'post' and i1 < STEPS.index('pass2'):
            Gate('S7')
        if s == 'audfast':
            Gate('S7')

    iss = pjoin(R, 'tmp', f'run_issues_{Ver}.md')
    lines = [
        f'# 本次出片记下的问题（{Ver}，{datetime.datetime.now():%Y-%m-%d %H:%M}，{From} → {To}）',
        '',
        f'逐条写判断和处理，进报警逐条结论；判断完再定能不能送审。qa 候选另见 tmp/qa_{Ver}',
        '',
        '| # | 问题 | 判断 | 处理 |',
        '|---|---|---|---|',
    ]
    for n_i, it in enumerate(issues, 1):
        lines.append(f'| {n_i} | {it} |  |  |')
    rh = os.path.join(V, f'refhints_{Ver}.md')
    if os.path.exists(rh):
        lines.append(Path(rh).read_text(encoding='utf-8'))
    Path(iss).write_text('\n'.join(lines) + '\n', encoding='utf-8')
    L(f'DONE；记下的问题 {len(issues)} 条（{iss}）')
    send_notify(
        f'出片链跑完：{tag} {Ver}',
        f'{From} → {To}；记下的问题 {len(issues)} 条（{iss}）；qa 候选看 tmp/qa_{Ver}',
        level='warn' if issues else 'done',
    )
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
