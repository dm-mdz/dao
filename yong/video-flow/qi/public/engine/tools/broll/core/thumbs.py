"""统一缩略图只读访问与 sidecar 偏移查询封装（100% 兼容历史散文件与单片 .tar 容器）。

存储共存约定（位于 <lib_dir>/thumbs/）：
  1. 历史散文件：thumbs/<md5>/<filename>（如 00000_000001.jpg）—— 永远只读共存，绝不删除；
  2. 新打包容器：thumbs/<md5>.tar（无压缩标准 tar，内部成员名为纯文件名 <filename>，亦兼容 thumbs/<md5>/<filename>）；
  3. 极速 sidecar 偏移索引：<lib_dir>/fast_index/tar_offsets.sqlite（只读，含 tar_meta + tar_offsets）。

读取优先级（最大化减少 SMB RPC）：
  1. 若 <lib_dir>/fast_index/tar_offsets.sqlite 存在且命中 (md5, filename) 且 tar 文件 (mtime_ns, file_size) 新鲜：
     直接对 thumbs/<md5>.tar 执行 O(1) open + seek + read（省掉多余 loose.is_file() SMB stat 与 tarfile 扫头，< 2 ms！）；
  2. 否则查历史散文件 thumbs/<md5>/<filename>；
  3. 再回退到内存 LRU 偏移缓存 _TAR_CACHE 扫描 thumbs/<md5>.tar。
"""
from __future__ import annotations

import os
import sqlite3
import tarfile
import threading
import time
from collections import OrderedDict
from pathlib import Path

_MAX_CACHED_TARS = 256
_FRESHNESS_TTL_SEC = 60.0


def is_safe_segment(seg: str) -> bool:
    """校验单段文件名/md5 安全性，严防路径穿越。"""
    if not seg or seg in (".", ".."):
        return False
    if "/" in seg or "\\" in seg or "\x00" in seg:
        return False
    return True


def _normalize_member_name(name: str) -> str:
    """规范化 tar 成员名为纯 basename（兼容 '00000_000001.jpg'、'<md5>/00000_000001.jpg'、'thumbs/<md5>/...'）。"""
    clean = name.replace("\\", "/").strip("/")
    if not clean:
        return ""
    return clean.rsplit("/", 1)[-1]


class _TarIndexCache:
    """线程安全的无压缩 tar 偏移索引 LRU 缓存（无 sidecar 时的自动回退）。"""

    def __init__(self, max_entries: int = _MAX_CACHED_TARS) -> None:
        self._max = max(16, int(max_entries))
        self._lock = threading.Lock()
        self._cache: OrderedDict[tuple[str, int, int], dict[str, tuple[int, int]]] = OrderedDict()

    def get_index(self, tar_path: Path) -> dict[str, tuple[int, int]] | None:
        try:
            st = tar_path.stat()
        except OSError:
            return None
        key = (str(tar_path), st.st_mtime_ns, st.st_size)
        with self._lock:
            hit = self._cache.get(key)
            if hit is not None:
                self._cache.move_to_end(key)
                return hit

        idx: dict[str, tuple[int, int]] = {}
        try:
            with tarfile.open(tar_path, "r") as tf:
                for m in tf.getmembers():
                    if not m.isfile():
                        continue
                    fname = _normalize_member_name(m.name)
                    if fname and is_safe_segment(fname):
                        idx[fname] = (m.offset_data, m.size)
        except (OSError, tarfile.TarError):
            return None

        with self._lock:
            stale = [k for k in self._cache if k[0] == key[0] and k != key]
            for sk in stale:
                self._cache.pop(sk, None)
            self._cache[key] = idx
            self._cache.move_to_end(key)
            while len(self._cache) > self._max:
                self._cache.popitem(last=False)
        return idx

    def clear(self) -> None:
        with self._lock:
            self._cache.clear()


class _SidecarOffsetStore:
    """线程安全的只读 tar_offsets.sqlite 查询器（按 mtime_ns + file_size 校验新鲜度）。"""

    def __init__(self) -> None:
        self._local = threading.local()
        self._lock = threading.Lock()
        # key: (lib_str, md5) -> (checked_mono_ts, tar_mtime_ns, tar_size, is_fresh)
        self._freshness: dict[tuple[str, str], tuple[float, int, int, bool]] = {}
        # key: db_str -> (checked_mono_ts, exists, mtime_ns, size)
        self._db_stat_cache: dict[str, tuple[float, bool, int, int]] = {}

    def _get_db_meta(self, db_path: Path) -> tuple[bool, int, int]:
        db_str = str(db_path)
        now = time.monotonic()
        with self._lock:
            cached = self._db_stat_cache.get(db_str)
            if cached is not None and (now - cached[0]) < 5.0:
                return cached[1], cached[2], cached[3]
        try:
            st = db_path.stat()
            res = (True, st.st_mtime_ns, st.st_size)
        except OSError:
            res = (False, 0, 0)
        with self._lock:
            self._db_stat_cache[db_str] = (now, res[0], res[1], res[2])
        return res

    def _get_conn(self, db_path: Path) -> sqlite3.Connection | None:
        exists, mtime_ns, size = self._get_db_meta(db_path)
        if not exists or size <= 0:
            return None
        conns: dict[str, tuple[int, int, sqlite3.Connection]] = getattr(self._local, "conns", None)
        if conns is None:
            conns = {}
            self._local.conns = conns
        db_str = str(db_path)
        cur = conns.get(db_str)
        if cur is not None:
            if cur[0] == mtime_ns and cur[1] == size:
                return cur[2]
            try:
                cur[2].close()
            except Exception:
                pass
            conns.pop(db_str, None)
        try:
            con = sqlite3.connect(f"file:{db_path.as_posix()}?mode=ro&immutable=1", uri=True, timeout=10)
            conns[db_str] = (mtime_ns, size, con)
            return con
        except sqlite3.Error:
            return None

    def _check_tar_fresh(self, lib_dir: Path, md5: str, rec_mtime_ns: int, rec_size: int) -> bool:
        key = (str(lib_dir), md5)
        now = time.monotonic()
        with self._lock:
            hit = self._freshness.get(key)
            if hit is not None and (now - hit[0]) < _FRESHNESS_TTL_SEC and hit[1] == rec_mtime_ns and hit[2] == rec_size:
                return hit[3]
        tar_path = lib_dir / "thumbs" / f"{md5}.tar"
        try:
            st = tar_path.stat()
            fresh = (st.st_mtime_ns == rec_mtime_ns) and (st.st_size == rec_size)
        except OSError:
            fresh = False
        with self._lock:
            if len(self._freshness) > 8192:
                self._freshness.clear()
            self._freshness[key] = (now, rec_mtime_ns, rec_size, fresh)
        return fresh

    def lookup_offset(self, lib_dir: Path, md5: str, filename: str) -> tuple[int, int] | None:
        db_path = lib_dir / "fast_index" / "tar_offsets.sqlite"
        con = self._get_conn(db_path)
        if con is None:
            return None
        try:
            meta_row = con.execute(
                "SELECT mtime_ns, file_size FROM tar_meta WHERE md5=?", (md5,)
            ).fetchone()
            if meta_row is None:
                return None
            if not self._check_tar_fresh(lib_dir, md5, int(meta_row[0]), int(meta_row[1])):
                return None
            off_row = con.execute(
                "SELECT offset_data, size FROM tar_offsets WHERE md5=? AND fname=?",
                (md5, filename),
            ).fetchone()
            if off_row is None:
                return None
            return int(off_row[0]), int(off_row[1])
        except sqlite3.Error:
            return None

    def list_members(self, lib_dir: Path, md5: str) -> set[str] | None:
        db_path = lib_dir / "fast_index" / "tar_offsets.sqlite"
        con = self._get_conn(db_path)
        if con is None:
            return None
        try:
            meta_row = con.execute(
                "SELECT mtime_ns, file_size FROM tar_meta WHERE md5=?", (md5,)
            ).fetchone()
            if meta_row is None:
                return None
            if not self._check_tar_fresh(lib_dir, md5, int(meta_row[0]), int(meta_row[1])):
                return None
            return {
                str(r[0])
                for r in con.execute("SELECT fname FROM tar_offsets WHERE md5=?", (md5,)).fetchall()
                if r[0]
            }
        except sqlite3.Error:
            return None

    def clear(self) -> None:
        with self._lock:
            self._freshness.clear()
            self._db_stat_cache.clear()
        conns = getattr(self._local, "conns", None)
        if conns:
            for _, _, c in list(conns.values()):
                try:
                    c.close()
                except Exception:
                    pass
            conns.clear()


_TAR_CACHE = _TarIndexCache()
_SIDECAR = _SidecarOffsetStore()


def invalidate_caches() -> None:
    """清空内存缓存与 sidecar 新鲜度缓存（供 reload 或单元测试使用）。"""
    _TAR_CACHE.clear()
    _SIDECAR.clear()


def _pread_exact(tar_path: Path, offset_data: int, size: int) -> bytes | None:
    if size <= 0:
        return b""
    try:
        with tar_path.open("rb") as fp:
            fp.seek(offset_data)
            data = fp.read(size)
        return data if len(data) == size else None
    except OSError:
        return None


def read_thumb_bytes_from_tar(tar_path: Path, filename: str) -> bytes | None:
    """O(1) 随机偏移读取无压缩 tar 容器内指定缩略图字节（走内存 LRU 缓存）。"""
    if not is_safe_segment(filename):
        return None
    idx = _TAR_CACHE.get_index(tar_path)
    if not idx:
        return None
    entry = idx.get(filename)
    if entry is None:
        return None
    return _pread_exact(tar_path, entry[0], entry[1])


def read_thumb_bytes(lib_dir: Path | str, md5: str, filename: str) -> bytes | None:
    """统一读图接口：
    1) 优先查 sidecar fast_index/tar_offsets.sqlite（命中且新鲜时直接对 thumbs/<md5>.tar O(1) seek+read，省掉多余 SMB stat）；
    2) 未命中再查散文件 thumbs/<md5>/<filename>；
    3) 最后自动回退到 _TAR_CACHE 扫描 thumbs/<md5>.tar。
    """
    if not (is_safe_segment(md5) and is_safe_segment(filename)):
        return None
    lib_p = Path(lib_dir)
    thumbs_root = lib_p / "thumbs"

    # 1. Fast path: sidecar tar_offsets.sqlite（0 tarfile 扫头、0 多余 loose.is_file SMB stat）
    off_sz = _SIDECAR.lookup_offset(lib_p, md5, filename)
    if off_sz is not None:
        data = _pread_exact(thumbs_root / f"{md5}.tar", off_sz[0], off_sz[1])
        if data is not None:
            return data

    # 2. 历史散文件目录（100% 兼容，绝不破坏既有散文件）
    loose = thumbs_root / md5 / filename
    try:
        if loose.is_file():
            return loose.read_bytes()
    except OSError:
        pass

    # 3. 无 sidecar 或 sidecar 过期时自动回退到内存 LRU 扫 tar 头
    tar_path = thumbs_root / f"{md5}.tar"
    if tar_path.is_file():
        return read_thumb_bytes_from_tar(tar_path, filename)
    return None


def list_thumb_names(lib_dir: Path | str, md5: str) -> set[str]:
    """列出某部视频的全部可用缩略图文件名（优先走 sidecar tar_offsets.sqlite 并合并散文件目录）。"""
    if not is_safe_segment(md5):
        return set()
    lib_p = Path(lib_dir)
    thumbs_root = lib_p / "thumbs"
    names: set[str] = set()

    sidecar_names = _SIDECAR.list_members(lib_p, md5)
    if sidecar_names is not None:
        names.update(sidecar_names)
    else:
        tar_path = thumbs_root / f"{md5}.tar"
        if tar_path.is_file():
            idx = _TAR_CACHE.get_index(tar_path)
            if idx:
                names.update(idx.keys())

    loose_dir = thumbs_root / md5
    if loose_dir.is_dir():
        try:
            with os.scandir(loose_dir) as it:
                for e in it:
                    if e.is_file() and is_safe_segment(e.name):
                        names.add(e.name)
        except OSError:
            pass
    return names


def has_thumb(lib_dir: Path | str, md5: str, filename: str) -> bool:
    if not (is_safe_segment(md5) and is_safe_segment(filename)):
        return False
    lib_p = Path(lib_dir)
    if _SIDECAR.lookup_offset(lib_p, md5, filename) is not None:
        return True
    thumbs_root = lib_p / "thumbs"
    if (thumbs_root / md5 / filename).is_file():
        return True
    tar_path = thumbs_root / f"{md5}.tar"
    if tar_path.is_file():
        idx = _TAR_CACHE.get_index(tar_path)
        return bool(idx and filename in idx)
    return False


def count_thumbs(lib_dir: Path | str, md5: str) -> int:
    return len(list_thumb_names(lib_dir, md5))
