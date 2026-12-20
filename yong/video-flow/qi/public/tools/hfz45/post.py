#!/usr/bin/env python3
"""跨平台渲染后处理与 qa 测量（等价于 post.ps1）：
ProRes 母版 → 交付 mp4（x264 crf17 + 60 帧 GOP + 跨平台 AAC 320k）+ 无声画面 mp4（60 帧 GOP）→ qa 四项（运动、帧节奏、切点连续、混音电平）+ 切点首尾帧。
退出码：0 = 交付已出且 qa 四项均返回 0/1；1 = 阻断错误（缺母版/缺 lufs/转码失败）；2 = 交付已出但 qa 有工具出错或漏报告。
"""
import argparse
import datetime
import glob
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path
from typing import List, Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _xplat import VP, aac_codec, ffmpeg_bin, norm_root, pjoin


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(description='跨平台渲染后处理与 qa（等价于 post.ps1）')
    ap.add_argument('-P', '--project', required=True, help='工程根')
    ap.add_argument('--ver', '-VER', required=True, help='内部版本（如 v3）')
    ap.add_argument('--outn', '-OUTN', required=True, help='母版基础名（不含 .mov）')
    ap.add_argument('--stems', '-STEMS', required=True, help='分轨目录名')
    ap.add_argument('--deliv', '-DELIV', required=True, help='交付 mp4 文件名')
    return ap


def build_deliver_cmd(
    ff: str,
    master: str,
    deliv_path: str,
    audio_codec: Optional[str] = None,
) -> List[str]:
    """构建交付 MP4 的 ffmpeg 转码命令（强制 60 帧 GOP 与跨平台 AAC 编码器）。"""
    codec = aac_codec() if audio_codec is None else audio_codec
    return [
        ff, '-v', 'error', '-y', '-i', master, '-map', '0:v:0', '-map', '0:a:0',
        '-c:v', 'libx264', '-preset', 'medium', '-crf', '17',
        '-g', '60', '-keyint_min', '60', '-pix_fmt', 'yuv420p',
        '-c:a', codec, '-b:a', '320k', '-movflags', '+faststart', '-map_metadata', '-1', deliv_path,
    ]


def build_picture_cmd(ff: str, master: str, pic_path: str) -> List[str]:
    """构建无声画面 MP4 的 ffmpeg 转码命令（强制 60 帧 GOP）。"""
    return [
        ff, '-v', 'error', '-y', '-i', master, '-an',
        '-c:v', 'libx264', '-preset', 'medium', '-crf', '20',
        '-g', '60', '-keyint_min', '60', '-pix_fmt', 'yuv420p',
        '-movflags', '+faststart', pic_path,
    ]


def main(argv=None) -> int:
    args = build_parser().parse_args(argv)

    P = norm_root(args.project)
    VER, OUTN, STEMS, DELIV = args.ver, args.outn, args.stems, args.deliv
    py = VP('gpu_python')
    ff = ffmpeg_bin('ffmpeg')
    ff_dir = str(Path(ff).parent) if os.path.sep in ff else ''
    env = dict(os.environ, PYTHONUTF8='1', PYTHONIOENCODING='utf-8')
    if ff_dir:
        env['PATH'] = ff_dir + os.pathsep + env.get('PATH', '')

    tmp_dir = pjoin(P, 'tmp')
    os.makedirs(tmp_dir, exist_ok=True)
    log_path = os.path.join(tmp_dir, f'post_{VER}.log')

    def log(msg: str) -> None:
        with open(log_path, 'a', encoding='utf-8') as f:
            f.write(msg + '\n')

    with open(log_path, 'w', encoding='utf-8') as f:
        f.write(f'start {datetime.datetime.now():%Y-%m-%d %H:%M:%S}\n')

    master = os.path.join(tmp_dir, f'{OUTN}.mov')
    if not os.path.exists(master):
        log(f'FAIL 没有母版 {master}')
        return 1

    deliv_dir = pjoin(P, 'deliver')
    os.makedirs(deliv_dir, exist_ok=True)
    deliv_path = os.path.join(deliv_dir, DELIV)

    rv = pjoin(P, 'review', VER)
    os.makedirs(rv, exist_ok=True)

    r1 = subprocess.run(build_deliver_cmd(ff, master, deliv_path), env=env)
    log(f'mp4 {r1.returncode}')
    if r1.returncode != 0 or not os.path.exists(deliv_path):
        log('FAIL 转交付 mp4 失败')
        return 1

    pic_path = os.path.join(rv, 'picture.mp4')
    r2 = subprocess.run(build_picture_cmd(ff, master, pic_path), env=env)
    log(f'picture {r2.returncode}')
    if r2.returncode != 0:
        log('FAIL 转无声画面失败')
        return 1

    for wav in glob.glob(os.path.join(pjoin(P, 'review', 'v1', STEMS), '*.wav')):
        shutil.copy2(wav, os.path.join(rv, os.path.basename(wav)))

    tool = os.path.join(VP('engine_root'), 'tools', 'qa')
    W = os.path.join(tmp_dir, f'qa_{VER}')
    os.makedirs(W, exist_ok=True)

    lufs = None
    try:
        dec = json.loads(Path(pjoin(P, 'production', '本期决定.json')).read_text(encoding='utf-8-sig'))
        lufs = dec['channel']['lufs']
    except Exception:
        lufs = None
    if lufs is None:
        log('FAIL 读不到目标响度：请在 production/本期决定.json 写 channel.lufs')
        return 1

    sfx_wav = os.path.join(rv, 'qa_sfx_sum.wav') if os.path.exists(os.path.join(rv, 'qa_sfx_sum.wav')) else os.path.join(rv, 'sfx.wav')
    qa_cmds = [
        ('motion', [py, os.path.join(tool, 'video_motion.py'), pic_path, '--json', 'motion.json']),
        ('cadence', [py, os.path.join(tool, 'video_cadence.py'), pic_path, '--expect-fps', '30', '--json', 'cadence.json']),
        ('continuity', [py, os.path.join(tool, 'continuity.py'), '--video', pic_path, '--mix', master, '--json', 'continuity.json', '--pairs-sheet', os.path.join(W, 'cuts.jpg')]),
        ('levels', [py, os.path.join(tool, 'mix_levels.py'), '--narration', os.path.join(rv, 'narration.wav'), '--music', os.path.join(rv, 'music.wav'), '--sfx', sfx_wav, '--mix', master, '--target-lufs', str(lufs), '--json', 'levels.json']),
    ]

    qa_exit = {}
    qa_logs = []
    for key, cmd in qa_cmds:
        r = subprocess.run(cmd, cwd=W, capture_output=True, text=True, encoding='utf-8', errors='replace', env=env)
        qa_exit[key] = r.returncode
        if r.stdout:
            qa_logs.append(r.stdout.rstrip())
        if r.stderr:
            qa_logs.append(r.stderr.rstrip())

    Path(W, 'qa.log').write_text('\n'.join(qa_logs) + '\n', encoding='utf-8')
    Path(W, 'qa_exit.json').write_text(json.dumps(qa_exit, ensure_ascii=False, indent=2), encoding='utf-8')

    # 切点首尾帧对照（不计入 qa 退出码、不拦交付）
    try:
        edl = pjoin(P, 'review', 'v1', f'edl_{VER}.json')
        if os.path.exists(edl):
            fs_out = os.path.join(W, '切点首尾帧')
            r_fs = subprocess.run(
                [py, os.path.join(tool, 'frame_sheets.py'), 'cuts', '--video', pic_path, '--edl', edl, '--out', fs_out],
                cwd=W, capture_output=True, text=True, encoding='utf-8', errors='replace', env=env,
            )
            Path(W, 'frame_sheets.log').write_text((r_fs.stdout or '') + (r_fs.stderr or ''), encoding='utf-8')
            log(f'切点首尾帧 exit={r_fs.returncode}（图和提示在 {fs_out}；日志 frame_sheets.log；只供看图，不计入 qa 退出码）')
        else:
            log(f'切点首尾帧 跳过：没有剪辑表 {edl}')
    except Exception as e:
        log(f'切点首尾帧 没跑成：{e}（不影响交付）')

    bad = [k for k, code in qa_exit.items() if code not in (0, 1) or not os.path.exists(os.path.join(W, f'{k}.json'))]
    if bad:
        log(f'WARN qa 工具出错或没出报告：{", ".join(bad)}（交付 mp4 已出；要补跑这几项，看 {os.path.join(W, "qa.log")}）')
        return 2
    cand = [k for k, code in qa_exit.items() if code == 1]
    log(f'DONE {datetime.datetime.now():%Y-%m-%d %H:%M:%S}；交付 mp4 已出；qa 有候选要逐条判断：{", ".join(cand) if cand else "无"}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
