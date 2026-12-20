"""Google Drive v3 HTTP Range 直切模块（纯标准库，绝不下载整片，绝不泄露凭据）。

工作流：
  1. 从 `cfg.settings['gdrive_rclone_token']` / 环境变量 `SHIJING_GDRIVE_RCLONE_TOKEN` /
     默认外置盘密文路径读取 OAuth2 凭据，内存中缓存并在临近过期时自动刷新 `access_token`（不回写原文件）；
  2. 通过 Google Drive v3 API 按路径逐级解析 `gdrive:<rel_path>` 的 `file_id`（带内存目录树与路径缓存）；
  3. 用 `ffmpeg -headers "Authorization: Bearer <token>\\r\\n" -ss <t0> -t <dur> -i <alt=media url>`
     纯 HTTP Range 直切目标时间段（兼容 MOOV 在尾部的 MP4），所有异常与日志均强制脱敏。
"""
from __future__ import annotations

import datetime
import json
import os
import re
import subprocess
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Any

from .resources import NOWIN

def _default_runtime_root() -> Path:
    env_rt = os.environ.get('DAO_VAR_RUNTIME_ROOT') or os.environ.get('VIDEO_WORKFLOW_RUNTIME')
    if env_rt:
        return Path(env_rt)
    return Path(tempfile.gettempdir()) / 'video-workflow-runtime'


DEFAULT_TOKEN_PATH = _default_runtime_root() / 'secrets' / 'gdrive_rclone_token.json'
ENV_TOKEN_KEY = 'SHIJING_GDRIVE_RCLONE_TOKEN'
OAUTH_TOKEN_URL = 'https://oauth2.googleapis.com/token'
DRIVE_FILES_URL = 'https://www.googleapis.com/drive/v3/files'
FOLDER_MIME = 'application/vnd.google-apps.folder'

_AUTH_HEADER_RE = re.compile(r'(Authorization\s*:\s*Bearer\s+)[^\s"\'\\,;]+', re.IGNORECASE)
_BEARER_RE = re.compile(r'(\bBearer\s+)[^\s"\'\\,;]+', re.IGNORECASE)
_JSON_SECRET_RE = re.compile(
    r'("(?:access_token|refresh_token|client_secret|token)"\s*:\s*")([^"]+)(")',
    re.IGNORECASE,
)
_KV_SECRET_RE = re.compile(
    r'(\b(?:access_token|refresh_token|client_secret)\s*[=:]\s*)[^\s&"\'\\,;]+',
    re.IGNORECASE,
)

_CACHE_LOCK = threading.Lock()
# token_path_str -> {'access_token': str, 'expiry_ts': float}
_TOKEN_CACHE: dict[str, dict[str, Any]] = {}
# (token_path_str, parent_id, segment_name, is_folder) -> file_id
_NODE_CACHE: dict[tuple[str, str, str, bool], str] = {}
# (token_path_str, rel_path) -> file_id
_PATH_CACHE: dict[tuple[str, str], str] = {}


def redact_secrets(text: Any) -> str:
    """强制脱敏：抹除所有 Bearer / access_token / refresh_token / client_secret。"""
    s = str(text or '')
    s = _AUTH_HEADER_RE.sub(r'\1***REDACTED***', s)
    s = _BEARER_RE.sub(r'\1***REDACTED***', s)
    s = _JSON_SECRET_RE.sub(r'\1***REDACTED***\3', s)
    s = _KV_SECRET_RE.sub(r'\1***REDACTED***', s)
    return s


def clear_caches() -> None:
    """清空内存 token 与路径缓存（主要用于单元测试）。"""
    with _CACHE_LOCK:
        _TOKEN_CACHE.clear()
        _NODE_CACHE.clear()
        _PATH_CACHE.clear()


def resolve_token_path(cfg: Any = None) -> Path | None:
    """按优先级查找可用的 gdrive rclone token 文件路径；不存在则返回 None。"""
    cands: list[str] = []
    if cfg is not None:
        settings = getattr(cfg, 'settings', None)
        if isinstance(settings, dict):
            s_val = str(settings.get('gdrive_rclone_token') or '').strip()
            if s_val:
                cands.append(s_val)
    env_val = str(os.environ.get(ENV_TOKEN_KEY) or '').strip()
    if env_val:
        cands.append(env_val)
    cands.append(str(DEFAULT_TOKEN_PATH))

    for raw in cands:
        p = Path(raw).expanduser()
        if p.is_file():
            return p
    return None


def parse_gdrive_uri(gdrive_uri: str) -> str:
    """解析 `gdrive:BaiduMirror/...` 为规范相对路径（不含前导斜杠）。"""
    raw = str(gdrive_uri or '').strip()
    if not raw.startswith('gdrive:'):
        raise ValueError(f'非法的 gdrive URI（须以 gdrive: 开头）: {raw!r}')
    rel = raw[len('gdrive:'):].replace('\\', '/').strip('/')
    parts = [seg for seg in rel.split('/') if seg]
    if not parts or any(seg in ('.', '..') for seg in parts):
        raise ValueError(f'非法的 gdrive 相对路径: {raw!r}')
    return '/'.join(parts)


def _parse_token_file(token_path: Path) -> tuple[dict[str, Any], str, str]:
    try:
        obj = json.loads(token_path.read_text(encoding='utf-8'))
    except Exception as exc:
        raise RuntimeError(f'无法读取 Google Drive 凭据文件: {redact_secrets(exc)}') from None
    if not isinstance(obj, dict):
        raise RuntimeError('Google Drive 凭据文件格式错误（需为 JSON 对象）')

    client_id = str(obj.get('client_id') or '').strip()
    client_secret = str(obj.get('client_secret') or '').strip()
    if 'token' in obj and ('access_token' not in obj and 'refresh_token' not in obj):
        inner = obj['token']
        if isinstance(inner, str):
            try:
                inner = json.loads(inner)
            except Exception:
                raise RuntimeError('invalid nested token json') from None
        if not isinstance(inner, dict):
            raise RuntimeError('Google Drive 凭据中 token 字段格式错误')
        tok = dict(inner)
    else:
        tok = {k: v for k, v in obj.items() if k not in ('client_id', 'client_secret')}

    if not (tok.get('access_token') or tok.get('refresh_token')):
        raise RuntimeError('Google Drive 凭据缺少 access_token 与 refresh_token')
    return tok, client_id, client_secret


def _parse_expiry_epoch(tok: dict[str, Any]) -> float:
    exp = tok.get('expiry')
    if isinstance(exp, (int, float)):
        return float(exp)
    if isinstance(exp, str) and exp.strip():
        s = exp.strip()
        # Python 3.11 fromisoformat 兼容标准 RFC3339，但处理超高精度纳秒（如 9 位小数）时截断到 6 位微秒
        s = re.sub(r'(\.\d{6})\d+', r'\1', s)
        if s.endswith('Z'):
            s = s[:-1] + '+00:00'
        try:
            dt = datetime.datetime.fromisoformat(s)
            if dt.tzinfo is None:
                dt = dt.replace(tzinfo=datetime.timezone.utc)
            return dt.timestamp()
        except ValueError:
            pass
    return 0.0


def _http_json(url: str, *, headers: dict[str, str] | None = None, form_data: dict[str, str] | None = None, timeout: int = 20) -> dict[str, Any]:
    data = urllib.parse.urlencode(form_data).encode('utf-8') if form_data is not None else None
    req = urllib.request.Request(url, data=data, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode('utf-8'))
    except urllib.error.HTTPError as exc:
        body = ''
        try:
            body = exc.read(512).decode('utf-8', errors='replace')
        except Exception:
            pass
        raise RuntimeError(f'Google API HTTP {exc.code}: {redact_secrets(body)[:200]}') from None
    except Exception as exc:
        raise RuntimeError(f'Google API 请求失败: {redact_secrets(exc)}') from None


def get_access_token(token_path: Path, *, force_refresh: bool = False, timeout: int = 20) -> str:
    """获取有效的 Google OAuth2 access_token（内存缓存 + 过期自动刷新，绝不回写磁盘）。"""
    key = str(token_path)
    now = time.time()
    if not force_refresh:
        with _CACHE_LOCK:
            cached = _TOKEN_CACHE.get(key)
            if cached and cached.get('access_token') and float(cached.get('expiry_ts', 0.0)) > now + 120.0:
                return str(cached['access_token'])

    tok, client_id, client_secret = _parse_token_file(token_path)
    file_exp = _parse_expiry_epoch(tok)
    file_at = str(tok.get('access_token') or '').strip()
    if not force_refresh and file_at and file_exp > now + 120.0:
        with _CACHE_LOCK:
            _TOKEN_CACHE[key] = {'access_token': file_at, 'expiry_ts': file_exp}
        return file_at

    refresh_token = str(tok.get('refresh_token') or '').strip()
    if not (refresh_token and client_id and client_secret):
        if file_at and not force_refresh:
            return file_at
        raise RuntimeError('Google Drive 凭据已过期且缺少 refresh_token / client_id / client_secret，无法刷新')

    refreshed = _http_json(
        OAUTH_TOKEN_URL,
        form_data={
            'grant_type': 'refresh_token',
            'refresh_token': refresh_token,
            'client_id': client_id,
            'client_secret': client_secret,
        },
        headers={'Content-Type': 'application/x-www-form-urlencoded'},
        timeout=timeout,
    )
    new_at = str(refreshed.get('access_token') or '').strip()
    if not new_at:
        raise RuntimeError('Google OAuth2 刷新响应未返回 access_token')
    expires_in = float(refreshed.get('expires_in') or 3600)
    with _CACHE_LOCK:
        _TOKEN_CACHE[key] = {'access_token': new_at, 'expiry_ts': time.time() + expires_in}
    return new_at


def _escape_drive_q(value: str) -> str:
    return value.replace('\\', '\\\\').replace("'", "\\'")


def _find_child_id(token_path: Path, parent_id: str, name: str, *, is_folder: bool, timeout: int = 20) -> str:
    key = str(token_path)
    cache_key = (key, parent_id, name, is_folder)
    with _CACHE_LOCK:
        hit = _NODE_CACHE.get(cache_key)
    if hit:
        return hit

    op = '=' if is_folder else '!='
    q = f"'{_escape_drive_q(parent_id)}' in parents and name = '{_escape_drive_q(name)}' and mimeType {op} '{FOLDER_MIME}' and trashed = false"
    params = urllib.parse.urlencode({
        'q': q,
        'fields': 'files(id,name,mimeType,size)',
        'pageSize': '5',
        'supportsAllDrives': 'true',
        'includeItemsFromAllDrives': 'true',
    })
    url = f'{DRIVE_FILES_URL}?{params}'

    last_err: Exception | None = None
    for attempt in range(2):
        at = get_access_token(token_path, force_refresh=(attempt > 0), timeout=timeout)
        try:
            data = _http_json(url, headers={'Authorization': f'Bearer {at}'}, timeout=timeout)
            files = data.get('files') or []
            if not files:
                raise FileNotFoundError(f'Google Drive 找不到{"目录" if is_folder else "文件"}: {name}')
            fid = str(files[0]['id'])
            with _CACHE_LOCK:
                _NODE_CACHE[cache_key] = fid
            return fid
        except FileNotFoundError:
            raise
        except RuntimeError as exc:
            last_err = exc
            if 'HTTP 401' in str(exc) and attempt == 0:
                continue
            raise
    assert last_err is not None
    raise last_err


def resolve_file_id(token_path: Path, rel_path: str, *, bypass_cache: bool = False, timeout: int = 20) -> str:
    """按相对路径逐级定位 Google Drive file_id（带内存缓存）。"""
    key = str(token_path)
    if not bypass_cache:
        with _CACHE_LOCK:
            hit = _PATH_CACHE.get((key, rel_path))
        if hit:
            return hit
    else:
        with _CACHE_LOCK:
            _PATH_CACHE.pop((key, rel_path), None)

    parts = [seg for seg in rel_path.split('/') if seg]
    parent_id = 'root'
    for idx, seg in enumerate(parts):
        is_folder = idx < len(parts) - 1
        if bypass_cache and not is_folder:
            with _CACHE_LOCK:
                _NODE_CACHE.pop((key, parent_id, seg, False), None)
        parent_id = _find_child_id(token_path, parent_id, seg, is_folder=is_folder, timeout=timeout)

    with _CACHE_LOCK:
        _PATH_CACHE[(key, rel_path)] = parent_id
    return parent_id


def gdrive_clip(cfg: Any, gdrive_uri: str, t0: float, t1: float, out: str | Path, *, timeout: int = 120) -> Path:
    """通过 Google Drive v3 alt=media + ffmpeg HTTP Range 直切 [t0, t1] 片段到 out。"""
    token_path = resolve_token_path(cfg)
    if token_path is None:
        raise RuntimeError('未找到 Google Drive 凭据文件（gdrive_rclone_token.json）')

    rel_path = parse_gdrive_uri(gdrive_uri)
    start_s = max(0.0, float(t0))
    dur_s = max(0.1, float(t1) - start_s)
    out_path = Path(out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    ffmpeg_bin = str(getattr(cfg, 'ffmpeg', None) or 'ffmpeg')

    force_refresh = False
    bypass_fid_cache = False
    last_err = '未知错误'

    for attempt in range(2):
        file_id = resolve_file_id(token_path, rel_path, bypass_cache=bypass_fid_cache)
        access_token = get_access_token(token_path, force_refresh=force_refresh)
        url = f'{DRIVE_FILES_URL}/{urllib.parse.quote(file_id, safe="")}?alt=media&acknowledgeAbuse=true'
        cmd = [
            ffmpeg_bin,
            '-nostdin', '-hide_banner', '-loglevel', 'error', '-y',
            '-reconnect', '1', '-reconnect_on_network_error', '1', '-reconnect_delay_max', '5',
            '-rw_timeout', '30000000',
            # 安全边界：仅限本机单用户工作站运行，严禁在日志、异常或外部回报中打印授权头
            '-headers', f'Authorization: Bearer {access_token}\r\n',
            '-ss', f'{start_s:.3f}', '-t', f'{dur_s:.3f}',
            '-i', url,
            '-c', 'copy', '-avoid_negative_ts', 'make_zero',
            str(out_path),
        ]
        try:
            proc = subprocess.run(
                cmd,
                capture_output=True,
                text=True,
                timeout=timeout,
                stdin=subprocess.DEVNULL,
                creationflags=NOWIN,
            )
        except subprocess.TimeoutExpired:
            out_path.unlink(missing_ok=True)
            raise RuntimeError(f'Google Drive ffmpeg 直切超时（>{timeout}s）: {rel_path}') from None
        except OSError as exc:
            out_path.unlink(missing_ok=True)
            raise RuntimeError(f'无法启动 ffmpeg 执行 Google Drive 直切: {redact_secrets(exc)}') from None

        if proc.returncode == 0 and out_path.is_file() and out_path.stat().st_size > 0:
            return out_path

        out_path.unlink(missing_ok=True)
        stderr_clean = redact_secrets((proc.stderr or '').strip())
        last_err = stderr_clean[:300] or f'ffmpeg 返回退出码 {proc.returncode}'

        if attempt == 0 and ('401' in stderr_clean or 'Unauthorized' in stderr_clean):
            force_refresh = True
            continue
        if attempt == 0 and ('404' in stderr_clean or 'Not Found' in stderr_clean):
            bypass_fid_cache = True
            continue
        break

    raise RuntimeError(f'Google Drive 直切失败（{rel_path}）: {redact_secrets(last_err)}')
