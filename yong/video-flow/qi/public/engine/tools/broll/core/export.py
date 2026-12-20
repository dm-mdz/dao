"""预览与取用：从原片（本机有就用本机，没有优先 Google Drive HTTP Range 直切，失败自动回落百度网盘）切出镜头。"""
import logging
import os
import re
import subprocess
import sys
from pathlib import Path

from . import gdrive_clip as _gdrive
from .resources import NOWIN

log = logging.getLogger(__name__)


def _ff(cfg, args):
    subprocess.run([cfg.ffmpeg, '-nostdin', '-v', 'error', '-y', *args], check=True, stdin=subprocess.DEVNULL, creationflags=NOWIN)


def _netdisk_clip(cfg, netdisk_path, t0, t1, out):
    subprocess.run([cfg.python if Path(cfg.python).exists() else sys.executable, str(cfg.netdisk_tool), 'clip', netdisk_path,
                    f'{t0:.2f}', f'{t1:.2f}', str(out)], check=True, stdin=subprocess.DEVNULL, creationflags=NOWIN)


def _gdrive_clip(cfg, gdrive_uri, t0, t1, out):
    return _gdrive.gdrive_clip(cfg, gdrive_uri, t0, t1, out)


def _is_existing_local_file(src):
    return bool(src) and not str(src).startswith('gdrive:') and Path(src).is_file()


def _extract_gdrive_uri(v):
    for key in ('local', 'ref'):
        val = str(v.get(key) or '').strip()
        if val.startswith('gdrive:'):
            return val
    return None


def _clip_remote(cfg, v, t0, t1, out):
    """远程直切统一入口：优先 gdrive: HTTP Range 直切，失败或无凭据时自动无感回落百度网盘。"""
    gdrive_uri = _extract_gdrive_uri(v)
    netdisk_path = str(v.get('netdisk') or '').strip()
    gdrive_err = None

    if gdrive_uri and _gdrive.resolve_token_path(cfg) is not None:
        try:
            _gdrive_clip(cfg, gdrive_uri, t0, t1, out)
            return
        except Exception as exc:
            Path(out).unlink(missing_ok=True)
            gdrive_err = _gdrive.redact_secrets(exc)
            if netdisk_path:
                log.warning('gdrive 直切失败，自动回落百度网盘: %s', gdrive_err)
            else:
                raise RuntimeError(f'Google Drive 直切失败且无百度网盘兜底路径: {gdrive_err}') from None

    if netdisk_path:
        _netdisk_clip(cfg, netdisk_path, t0, t1, out)
        return

    if gdrive_uri:
        raise RuntimeError('缺少 Google Drive 凭据文件且该视频无百度网盘兜底路径')
    raise RuntimeError('原片既不在本机，也缺少 Google Drive 与百度网盘路径')


def _prune_previews(cfg, keep):
    """预览缓存超过上限时，先删最久没看过的（按修改时间；命中时会刷新）。"""
    limit = float(cfg.settings.get('preview_cache_gb', 10)) * 1024 ** 3
    files = []
    for f in (cfg.lib / 'preview').glob('*.mp4'):
        try:
            st = f.stat()
        except OSError:
            continue
        files.append((st.st_mtime, st.st_size, f))
    total = sum(s for _, s, _ in files)
    for _, size, f in sorted(files):
        if total <= limit:
            break
        if f == keep:
            continue
        try:
            f.unlink()
            total -= size
        except OSError:
            pass


def preview(cfg, lib, md5, idx):
    out = cfg.lib / 'preview' / f'{md5}_{idx}.mp4'
    if out.exists():
        try:
            os.utime(out)  # 记“最近看过”，裁剪时留下
        except OSError:
            pass
        return out
    out.parent.mkdir(exist_ok=True)
    r, v = lib.shot(md5, idx)
    t0 = max(0, r['t0'] - 0.5); d = min(r['dur'] + 1.0, 40); src = v.get('local'); tmp = None
    if not _is_existing_local_file(src):
        tmp = out.with_name(f'{md5}_{idx}_src.mp4')
        _clip_remote(cfg, v, t0, t0 + d, tmp); src, t0 = str(tmp), 0
    try:
        _ff(cfg, ['-ss', f'{t0:.2f}', '-t', f'{d:.2f}', '-i', src, '-vf', 'scale=-2:540', '-c:v', 'libx264', '-preset', 'veryfast',
                  '-crf', '26', '-c:a', 'aac', '-b:a', '96k', '-movflags', '+faststart', str(out)])
    finally:
        if tmp is not None:
            tmp.unlink(missing_ok=True)  # 网盘截下的原片段只用于切预览，切完就删
    _prune_previews(cfg, out)
    return out


def use(cfg, lib, md5, idx, project, pad=0.5):
    if not project:
        raise ValueError('先填本期工程目录')
    r, v = lib.shot(md5, idx)
    dst = Path(project) / 'source' / 'broll'; dst.mkdir(parents=True, exist_ok=True)
    name = re.sub(r'[\\/:*?"<>|]', '_', f"{v.get('series')}_{v.get('season') or ''}_{v.get('title')}_{r['t0']:.1f}-{r['t1']:.1f}.mp4")
    out = dst / name; t0 = max(0, r['t0'] - pad); d = r['dur'] + 2 * pad; src = v.get('local'); tmp = None
    if not _is_existing_local_file(src):
        tmp = cfg.lib / 'preview' / f'use_{md5}_{idx}.mp4'; tmp.parent.mkdir(exist_ok=True)
        _clip_remote(cfg, v, max(0, t0 - 3), t0 + d + 1, tmp); src, t0 = str(tmp), min(3, t0)
    try:
        _ff(cfg, ['-ss', f'{t0:.3f}', '-t', f'{d:.3f}', '-i', src, '-c:v', 'libx264', '-preset', 'medium', '-crf', '14',
                  '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-b:a', '320k', str(out)])
    finally:
        if tmp is not None:
            tmp.unlink(missing_ok=True)  # 网盘临时片段，取用后删
    with open(dst / '来源.csv', 'a', encoding='utf-8-sig') as f:
        f.write(f"{name},{v.get('netdisk')},{r['t0']:.2f},{r['t1']:.2f},{md5}\n")
    return str(out)
