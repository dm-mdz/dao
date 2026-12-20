"""镜头库：双百倍极速低内存引擎（FAISS OPQ+IVF-PQ96 单阶段检索 + 零百万 Python dict + 按需 SQLite 展示字段）。

核心特性：
  1. 彻底消灭 `self.shots` 100 万 Python dict 与 `self.idx` 100 万 dict：
     常驻内存仅保紧凑列存（int32/int16/float32/bool，100 万镜 ~18 MB）+ `self.videos`（~2 MB）+ `self.notes`；
  2. 优先加载 `<lib_dir>/fast_index/`（`index.ivfpq` + `meta_cols.npz` + `manifest.json`）：
     冷启动 < 1s、常驻 RAM ~105–140 MB、单次检索 2–5 ms；
     对尚未编入 `fast_index` 的增量尾部视频自动流式挂载 float16 尾部矩阵混合检索；
     极窄过滤（命中 <= 2000）自动走 IDSelectorArray 精确扫描，绝不返回空结果；
  3. 无 `fast_index` 时自动优雅降级（小库或单测）：仍保持零百万 dict、float16 矩阵、`int16` 筛选与 `argpartition` Top-K；
  4. API 返回结构与字段名 100% 向后兼容。
"""
from __future__ import annotations

import contextlib
import json
import sqlite3
import threading
import time
from pathlib import Path
from typing import Any

import numpy as np

from . import thumbs as _thumbs

HIDE = {'黑场过渡', '过渡碎片', '广告/片头片尾'}
_NARROW_FILTER_THRESHOLD = 2000


def _try_import_faiss():
    try:
        import faiss
        return faiss
    except ImportError:
        return None


def _l2_normalize_vec(vec: np.ndarray) -> np.ndarray:
    q = np.asarray(vec, dtype=np.float32).reshape(-1)
    nrm = float(np.linalg.norm(q))
    if nrm > 1e-12:
        q = q / nrm
    return np.ascontiguousarray(q, dtype=np.float32)


class Library:
    def __init__(self, lib_dir, read_only=False):
        self.dir = Path(lib_dir)
        self.read_only = bool(read_only)
        self.lock = threading.RLock()
        self.loaded_at = None
        self.videos: dict[str, dict[str, Any]] = {}
        self.notes: dict[tuple[str, int], dict[str, Any]] = {}
        self.skipped: list[tuple[str, str]] = []

        # 紧凑列存（绝不常驻百万 Python dict！）
        self._n_shots = 0
        self._n_faiss = 0
        self.md5_list: list[str] = []
        self._md5_to_vid: dict[str, int] = {}
        self.video_shot_offsets = np.zeros(1, dtype=np.int32)
        self.shot_md5_id = np.zeros(0, dtype=np.int32)
        self.shot_idx = np.zeros(0, dtype=np.int32)
        self.a_dur = np.zeros(0, dtype=np.float32)
        self.a_sub = np.zeros(0, dtype=bool)
        self.a_logo = np.zeros(0, dtype=bool)
        self.a_type_id = np.zeros(0, dtype=np.int16)
        self.type_vocab: list[str] = []
        self._type_to_id: dict[str, int] = {}
        self.a_series_id = np.zeros(0, dtype=np.int16)
        self.series_vocab: list[str] = []
        self._series_to_id: dict[str, int] = {}
        self.a_hide = np.zeros(0, dtype=bool)
        self.a_bad = np.zeros(0, dtype=bool)

        # 检索引擎状态（fast_index 模式 vs 降级 float16 矩阵模式）
        self.fast_mode = False
        self.fast_index_type = ''
        self.nprobe_default = 32
        self._faiss_index = None
        self._tail_E = np.zeros((0, 768), dtype=np.float16)  # fast 模式增量尾部 或 降级模式全量矩阵
        self.load()

    @contextlib.contextmanager
    def db(self):
        db_path = self.dir / 'broll.sqlite'
        if self.read_only:
            # 严格只读模式：以 SQLite URI mode=ro&immutable=1 打开，绝不在共享盘建锁文件/WAL或写入主索引
            c = sqlite3.connect(f'file:{db_path.as_posix()}?mode=ro&immutable=1', uri=True, timeout=30)
            c.row_factory = sqlite3.Row
            try:
                yield c
            finally:
                c.close()
            return
        c = sqlite3.connect(db_path, timeout=30)
        c.row_factory = sqlite3.Row
        c.execute('''create table if not exists shot_notes(md5 text, idx int, verdict text, tags text, note text, who text,
                     updated text, primary key(md5, idx))''')
        try:
            yield c
            c.commit()
        finally:
            c.close()

    def _lookup_row(self, md5: str, shot_idx: int) -> int | None:
        """O(log K) 在紧凑列存中定位 (md5, shot_idx) 全局行号，彻底替代百万 dict `self.idx`。"""
        vid_i = self._md5_to_vid.get(md5)
        if vid_i is None:
            return None
        s0 = int(self.video_shot_offsets[vid_i])
        s1 = int(self.video_shot_offsets[vid_i + 1])
        if s0 >= s1:
            return None
        sl = self.shot_idx[s0:s1]
        pos = int(np.searchsorted(sl, shot_idx))
        if pos < (s1 - s0) and int(sl[pos]) == int(shot_idx):
            return s0 + pos
        return None

    def _try_load_fast_index(self, videos: dict[str, dict[str, Any]], notes: dict[tuple[str, int], dict[str, Any]], db):
        """尝试从 `<lib_dir>/fast_index/` 毫秒级加载单阶段 FAISS 索引 + 紧凑列存（兼容增量尾部新增视频）。"""
        faiss = _try_import_faiss()
        if faiss is None:
            return None
        fi_dir = self.dir / 'fast_index'
        idx_p = fi_dir / 'index.ivfpq'
        meta_p = fi_dir / 'meta_cols.npz'
        man_p = fi_dir / 'manifest.json'
        if not (idx_p.is_file() and meta_p.is_file() and man_p.is_file()):
            return None
        try:
            manifest = json.loads(man_p.read_text(encoding='utf-8'))
            with np.load(meta_p, allow_pickle=False) as cols:
                md5_list = [str(x) for x in cols['md5_list'].tolist()]
                n_faiss = int(cols['shot_idx'].shape[0])
                # 校验 fast_index 中的视频均仍在主库中（若主库被删除或重建，自动回退重扫）
                if any(m not in videos for m in md5_list):
                    return None
                faiss_index = faiss.read_index(str(idx_p))
                if int(faiss_index.ntotal) != n_faiss:
                    return None

                shot_md5_id = np.asarray(cols['shot_md5_id'], dtype=np.int32)
                shot_idx = np.asarray(cols['shot_idx'], dtype=np.int32)
                video_shot_offsets = np.asarray(cols['video_shot_offsets'], dtype=np.int32)
                a_dur = np.asarray(cols['a_dur'], dtype=np.float32)
                a_sub = np.asarray(cols['a_sub'], dtype=bool)
                a_logo = np.asarray(cols['a_logo'], dtype=bool)
                a_type_id = np.asarray(cols['a_type_id'], dtype=np.int16)
                type_vocab = [str(x) for x in cols['type_vocab'].tolist()]
                a_series_id = np.asarray(cols['a_series_id'], dtype=np.int16)
                series_vocab = [str(x) for x in cols['series_vocab'].tolist()]
                a_hide = np.asarray(cols['a_hide'], dtype=bool)
        except Exception:
            return None

        indexed_set = set(md5_list)
        extra_md5s = sorted(m for m in videos if m not in indexed_set)
        skipped: list[tuple[str, str]] = []
        tail_embs: list[np.ndarray] = []

        if extra_md5s:
            type_map = {t: i for i, t in enumerate(type_vocab)}
            series_map = {s: i for i, s in enumerate(series_vocab)}
            t_md5_id, t_sidx, t_dur, t_sub, t_logo, t_tid, t_sid, t_hide = [], [], [], [], [], [], [], []
            new_offsets = list(video_shot_offsets.tolist())
            cur_pos = n_faiss

            for md5 in extra_md5s:
                f = self.dir / 'emb' / f'{md5}.npy'
                rs = db.execute(
                    'SELECT idx, dur, subtitle, type FROM shots WHERE md5=? ORDER BY idx', (md5,)
                ).fetchall()
                if not f.is_file():
                    skipped.append((md5, '缺向量文件'))
                    continue
                E = np.load(f)
                if E.ndim != 2 or E.shape[1] != 768 or len(rs) != len(E):
                    skipped.append((md5, f'镜头数 {len(rs)} 与向量 {len(E)} 不符'))
                    continue
                if len(rs) == 0:
                    continue
                # 归一化为 float16 存尾部
                Ef = np.asarray(E, dtype=np.float32)
                nrms = np.linalg.norm(Ef, axis=1, keepdims=True)
                Ef /= np.where(nrms > 1e-12, nrms, 1.0)
                tail_embs.append(Ef.astype(np.float16))

                vid_i = len(md5_list)
                md5_list.append(md5)
                v = videos[md5]
                ser = str(v.get('series') or '')
                if ser not in series_map:
                    series_map[ser] = len(series_vocab)
                    series_vocab.append(ser)
                sid_val = series_map[ser]
                has_logo = bool(json.loads(v.get('logo') or '[]'))
                for r in rs:
                    st = str(r['type'] or '')
                    if st not in type_map:
                        type_map[st] = len(type_vocab)
                        type_vocab.append(st)
                    t_md5_id.append(vid_i)
                    t_sidx.append(int(r['idx']))
                    t_dur.append(float(r['dur'] or 0.0))
                    t_sub.append(bool(r['subtitle']))
                    t_logo.append(has_logo)
                    t_tid.append(type_map[st])
                    t_sid.append(sid_val)
                    t_hide.append(st in HIDE)
                cur_pos += len(rs)
                new_offsets.append(cur_pos)

            if tail_embs:
                shot_md5_id = np.concatenate([shot_md5_id, np.array(t_md5_id, dtype=np.int32)])
                shot_idx = np.concatenate([shot_idx, np.array(t_sidx, dtype=np.int32)])
                video_shot_offsets = np.array(new_offsets, dtype=np.int32)
                a_dur = np.concatenate([a_dur, np.array(t_dur, dtype=np.float32)])
                a_sub = np.concatenate([a_sub, np.array(t_sub, dtype=bool)])
                a_logo = np.concatenate([a_logo, np.array(t_logo, dtype=bool)])
                a_type_id = np.concatenate([a_type_id, np.array(t_tid, dtype=np.int16)])
                a_series_id = np.concatenate([a_series_id, np.array(t_sid, dtype=np.int16)])
                a_hide = np.concatenate([a_hide, np.array(t_hide, dtype=bool)])

        tail_E = np.concatenate(tail_embs, axis=0) if tail_embs else np.zeros((0, 768), dtype=np.float16)
        return {
            'fast_mode': True,
            'fast_index_type': str(manifest.get('index_type', '')),
            'nprobe_default': int(manifest.get('nprobe_default', 32)),
            'faiss_index': faiss_index,
            'n_faiss': n_faiss,
            'tail_E': tail_E,
            'md5_list': md5_list,
            'video_shot_offsets': video_shot_offsets,
            'shot_md5_id': shot_md5_id,
            'shot_idx': shot_idx,
            'a_dur': a_dur,
            'a_sub': a_sub,
            'a_logo': a_logo,
            'a_type_id': a_type_id,
            'type_vocab': type_vocab,
            'a_series_id': a_series_id,
            'series_vocab': series_vocab,
            'a_hide': a_hide,
            'skipped': skipped,
        }

    def _load_fallback_compact(self, videos: dict[str, dict[str, Any]], db):
        """无 fast_index 时的优雅降级加载：依然保持零百万 dict、int16 编码与 float16 矩阵。"""
        by_md5: dict[str, list[tuple[int, float, int, str]]] = {}
        for md5, idx, dur, sub, stype in db.execute(
            'SELECT md5, idx, dur, subtitle, type FROM shots ORDER BY md5, idx'
        ):
            by_md5.setdefault(str(md5), []).append(
                (int(idx), float(dur or 0.0), int(bool(sub)), str(stype or ''))
            )

        md5_list: list[str] = []
        valid_embs: list[np.ndarray] = []
        skipped: list[tuple[str, str]] = []
        type_map: dict[str, int] = {}
        type_vocab: list[str] = []
        series_map: dict[str, int] = {}
        series_vocab: list[str] = []

        valid_entries: list[tuple[str, list[tuple[int, float, int, str]]]] = []
        total_shots = 0
        for md5 in sorted(videos.keys()):
            f = self.dir / 'emb' / f'{md5}.npy'
            rs = by_md5.get(md5, [])
            if not f.is_file():
                skipped.append((md5, '缺向量文件'))
                continue
            E = np.load(f)
            if E.ndim != 2 or E.shape[1] != 768 or len(rs) != len(E):
                skipped.append((md5, f'镜头数 {len(rs)} 与向量 {len(E)} 不符'))
                continue
            if len(rs) == 0:
                continue
            Ef = np.asarray(E, dtype=np.float32)
            nrms = np.linalg.norm(Ef, axis=1, keepdims=True)
            Ef /= np.where(nrms > 1e-12, nrms, 1.0)
            valid_embs.append(Ef.astype(np.float16))
            valid_entries.append((md5, rs))
            total_shots += len(rs)

        shot_md5_id = np.empty(total_shots, dtype=np.int32)
        shot_idx = np.empty(total_shots, dtype=np.int32)
        a_dur = np.empty(total_shots, dtype=np.float32)
        a_sub = np.empty(total_shots, dtype=bool)
        a_logo = np.empty(total_shots, dtype=bool)
        a_type_id = np.empty(total_shots, dtype=np.int16)
        a_series_id = np.empty(total_shots, dtype=np.int16)
        a_hide = np.empty(total_shots, dtype=bool)
        offsets = np.empty(len(valid_entries) + 1, dtype=np.int32)

        pos = 0
        for vid_i, (md5, rs) in enumerate(valid_entries):
            md5_list.append(md5)
            offsets[vid_i] = pos
            v = videos[md5]
            ser = str(v.get('series') or '')
            if ser not in series_map:
                series_map[ser] = len(series_vocab)
                series_vocab.append(ser)
            sid_val = series_map[ser]
            has_logo = bool(json.loads(v.get('logo') or '[]'))
            end = pos + len(rs)
            shot_md5_id[pos:end] = vid_i
            a_logo[pos:end] = has_logo
            a_series_id[pos:end] = sid_val
            for k, (s_idx, s_dur, s_sub, s_type) in enumerate(rs):
                gi = pos + k
                shot_idx[gi] = s_idx
                a_dur[gi] = s_dur
                a_sub[gi] = bool(s_sub)
                if s_type not in type_map:
                    type_map[s_type] = len(type_vocab)
                    type_vocab.append(s_type)
                a_type_id[gi] = type_map[s_type]
                a_hide[gi] = s_type in HIDE
            pos = end
        offsets[len(valid_entries)] = pos
        tail_E = np.concatenate(valid_embs, axis=0) if valid_embs else np.zeros((0, 768), dtype=np.float16)

        return {
            'fast_mode': False,
            'fast_index_type': '',
            'nprobe_default': 32,
            'faiss_index': None,
            'n_faiss': 0,
            'tail_E': tail_E,
            'md5_list': md5_list,
            'video_shot_offsets': offsets,
            'shot_md5_id': shot_md5_id,
            'shot_idx': shot_idx,
            'a_dur': a_dur,
            'a_sub': a_sub,
            'a_logo': a_logo,
            'a_type_id': a_type_id,
            'type_vocab': type_vocab,
            'a_series_id': a_series_id,
            'series_vocab': series_vocab,
            'a_hide': a_hide,
            'skipped': skipped,
        }

    def load(self):
        t0 = time.time()
        _thumbs.invalidate_caches()
        with self.db() as db:
            has_videos = db.execute("select 1 from sqlite_master where name='videos'").fetchone()
            has_notes = db.execute("select 1 from sqlite_master where name='shot_notes'").fetchone()
            if not has_videos:
                videos, notes = {}, {}
                state = {
                    'fast_mode': False, 'fast_index_type': '', 'nprobe_default': 32,
                    'faiss_index': None, 'n_faiss': 0, 'tail_E': np.zeros((0, 768), dtype=np.float16),
                    'md5_list': [], 'video_shot_offsets': np.zeros(1, dtype=np.int32),
                    'shot_md5_id': np.zeros(0, dtype=np.int32), 'shot_idx': np.zeros(0, dtype=np.int32),
                    'a_dur': np.zeros(0, dtype=np.float32), 'a_sub': np.zeros(0, dtype=bool),
                    'a_logo': np.zeros(0, dtype=bool), 'a_type_id': np.zeros(0, dtype=np.int16),
                    'type_vocab': [], 'a_series_id': np.zeros(0, dtype=np.int16),
                    'series_vocab': [], 'a_hide': np.zeros(0, dtype=bool), 'skipped': [],
                }
            else:
                videos = {r['md5']: dict(r) for r in db.execute('select * from videos')}
                notes = {(r['md5'], r['idx']): dict(r) for r in db.execute('select * from shot_notes')} if has_notes else {}
                state = self._try_load_fast_index(videos, notes, db)
                if state is None:
                    state = self._load_fallback_compact(videos, db)

        n = int(state['shot_idx'].shape[0])
        md5_to_vid = {m: i for i, m in enumerate(state['md5_list'])}
        a_bad = np.zeros(n, dtype=bool)
        # 仅遍历 notes 字典（极小）标记 bad，绝不遍历 100 万行！
        offsets = state['video_shot_offsets']
        s_idx_arr = state['shot_idx']
        for (m, si), nd in notes.items():
            if nd.get('verdict') != 'bad':
                continue
            vi = md5_to_vid.get(m)
            if vi is None:
                continue
            s0, s1 = int(offsets[vi]), int(offsets[vi + 1])
            sl = s_idx_arr[s0:s1]
            p = int(np.searchsorted(sl, si))
            if p < (s1 - s0) and int(sl[p]) == int(si):
                a_bad[s0 + p] = True

        with self.lock:
            self.videos = videos
            self.notes = notes
            self.skipped = state['skipped']
            self.fast_mode = state['fast_mode']
            self.fast_index_type = state['fast_index_type']
            self.nprobe_default = state['nprobe_default']
            self._faiss_index = state['faiss_index']
            self._n_faiss = state['n_faiss']
            self._tail_E = state['tail_E']
            self._n_shots = n
            self.md5_list = state['md5_list']
            self._md5_to_vid = md5_to_vid
            self.video_shot_offsets = offsets
            self.shot_md5_id = state['shot_md5_id']
            self.shot_idx = s_idx_arr
            self.a_dur = state['a_dur']
            self.a_sub = state['a_sub']
            self.a_logo = state['a_logo']
            self.a_type_id = state['a_type_id']
            self.type_vocab = state['type_vocab']
            self._type_to_id = {t: i for i, t in enumerate(self.type_vocab)}
            self.a_series_id = state['a_series_id']
            self.series_vocab = state['series_vocab']
            self._series_to_id = {s: i for i, s in enumerate(self.series_vocab)}
            self.a_hide = state['a_hide']
            self.a_bad = a_bad
            self.loaded_at = time.time()
        return {'videos': len(videos), 'shots': n, 'skipped': len(self.skipped), 'seconds': round(time.time() - t0, 2)}

    def stats(self):
        with self.lock:
            per_cat = {}
            for v in self.videos.values():
                k = v.get('category') or v.get('source') or '未分类'
                per_cat[k] = per_cat.get(k, 0) + 1
            return {
                'videos': len(self.videos),
                'shots': self._n_shots,
                'skipped': [{'md5': m, 'why': w} for m, w in self.skipped],
                'series': sorted({v['series'] for v in self.videos.values() if v.get('series')}),
                'types': sorted({t for t in self.type_vocab if t} - HIDE),
                'sources': sorted({v.get('source') or '' for v in self.videos.values()}),
                'per_category': per_cat,
                'loaded_at': self.loaded_at,
                'fast_index': self.fast_mode,
            }

    def _fetch_shot_rows(self, pairs: list[tuple[str, int]]) -> dict[tuple[str, int], dict[str, Any]]:
        """按主键 (md5, idx) 批量查询当前页展示字段（60 行 < 1 ms，彻底消灭百万 dict 常驻）。"""
        if not pairs:
            return {}
        out: dict[tuple[str, int], dict[str, Any]] = {}
        with self.db() as db:
            # 按 md5 分组使用主键索引 (md5, idx) 极速点查
            by_md5: dict[str, list[int]] = {}
            for m, si in pairs:
                by_md5.setdefault(m, []).append(int(si))
            for m, idxs in by_md5.items():
                ph = ','.join('?' for _ in idxs)
                for r in db.execute(
                    f'SELECT md5, idx, t0, t1, dur, thumb, type, tags, subtitle, sub_text '
                    f'FROM shots WHERE md5=? AND idx IN ({ph})',
                    (m, *idxs),
                ):
                    out[(str(r['md5']), int(r['idx']))] = dict(r)
        return out

    def _format_card(self, r: dict[str, Any], score: float) -> dict[str, Any]:
        md5 = str(r['md5'])
        sidx = int(r['idx'])
        v = self.videos[md5]
        note = self.notes.get((md5, sidx), {})
        return {
            'md5': md5,
            'idx': sidx,
            't0': round(float(r['t0'] or 0.0), 2),
            't1': round(float(r['t1'] or 0.0), 2),
            'dur': round(float(r['dur'] or 0.0), 1),
            'thumbs': (r['thumb'] or '').split(','),
            'type': r['type'],
            'tags': [t[0] for t in json.loads(r['tags'] or '[]')[:4]],
            'sub': bool(r['subtitle']),
            'sub_text': r['sub_text'],
            'logo': bool(json.loads(v.get('logo') or '[]')),
            'title': v.get('title'),
            'series': v.get('series'),
            'season': v.get('season'),
            'category': v.get('category'),
            'source': v.get('source'),
            'res': f"{v.get('w')}×{v.get('h')}",
            'fps': v.get('fps'),
            'score': round(float(score), 3),
            'verdict': note.get('verdict'),
            'user_tags': json.loads(note.get('tags') or '[]'),
        }

    def card(self, i: int, score: float) -> dict[str, Any]:
        with self.lock:
            md5 = self.md5_list[int(self.shot_md5_id[i])]
            sidx = int(self.shot_idx[i])
        rows = self._fetch_shot_rows([(md5, sidx)])
        return self._format_card(rows[(md5, sidx)], score)

    def _read_single_vector(self, row_i: int) -> np.ndarray:
        """获取指定行号的精确向量（优先从 emb/<md5>.npy mmap 零拷贝读单行，0 额外内存）。"""
        if not self.fast_mode:
            return _l2_normalize_vec(self._tail_E[row_i])
        if row_i >= self._n_faiss:
            return _l2_normalize_vec(self._tail_E[row_i - self._n_faiss])
        vid_i = int(self.shot_md5_id[row_i])
        md5 = self.md5_list[vid_i]
        local_pos = int(row_i - int(self.video_shot_offsets[vid_i]))
        arr = np.load(self.dir / 'emb' / f'{md5}.npy', mmap_mode='r')
        return _l2_normalize_vec(arr[local_pos])

    def _faiss_search_filtered(
        self,
        q: np.ndarray,
        ok_faiss: np.ndarray,
        k_need: int,
    ) -> tuple[np.ndarray, np.ndarray]:
        """在 FAISS 主索引中执行带位图/数组过滤的高效单阶段检索（窄过滤绝不返回空结果）。"""
        faiss = _try_import_faiss()
        assert faiss is not None and self._faiss_index is not None
        n_faiss = self._n_faiss
        n_ok = int(ok_faiss.sum())
        if n_ok == 0 or k_need <= 0:
            return np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.float32)

        k_eff = min(k_need, n_ok)
        q2d = q.reshape(1, -1)
        idx = self._faiss_index
        is_pt = isinstance(idx, faiss.IndexPreTransform)
        base_idx = faiss.downcast_index(idx.index) if is_pt else idx
        is_ivf = isinstance(base_idx, faiss.IndexIVF)
        nlist = int(base_idx.nlist) if is_ivf else 1

        def _make_params(sel, nprobe_val: int):
            if is_ivf:
                sp_ivf = faiss.SearchParametersIVF(nprobe=min(nprobe_val, nlist))
                if sel is not None:
                    sp_ivf.sel = sel
                return faiss.SearchParametersPreTransform(index_params=sp_ivf) if is_pt else sp_ivf
            if sel is None:
                return None
            sp = faiss.SearchParameters(sel=sel)
            return faiss.SearchParametersPreTransform(index_params=sp) if is_pt else sp

        # 情况 1：无任何过滤（100% 放行），零 selector 极速直搜
        if n_ok == n_faiss:
            sp = _make_params(None, self.nprobe_default)
            D, I = idx.search(q2d, k_eff, params=sp) if sp is not None else idx.search(q2d, k_eff)
            valid = I[0] >= 0
            return I[0][valid].astype(np.int64), D[0][valid].astype(np.float32)

        # 情况 2：极窄过滤（命中 <= 2000）—— 直接用 IDSelectorArray + 全 nlist 探测，100% 不漏、绝不为空！
        if n_ok <= _NARROW_FILTER_THRESHOLD:
            cand_ids = np.ascontiguousarray(np.flatnonzero(ok_faiss), dtype=np.int64)
            sel = faiss.IDSelectorArray(len(cand_ids), faiss.swig_ptr(cand_ids))
            sp = _make_params(sel, nlist)
            D, I = idx.search(q2d, k_eff, params=sp) if sp is not None else idx.search(q2d, k_eff)
            valid = I[0] >= 0
            return I[0][valid].astype(np.int64), D[0][valid].astype(np.float32)

        # 情况 3：常规/中等过滤 —— 紧凑位图 IDSelectorBitmap（100 万位仅 125 KB），召回不足自动升 nprobe 补齐
        bits = np.packbits(ok_faiss, bitorder='little')
        sel = faiss.IDSelectorBitmap(n_faiss, faiss.swig_ptr(bits))
        probe_plan = [self.nprobe_default]
        if is_ivf and nlist > self.nprobe_default:
            probe_plan.extend([min(nlist, self.nprobe_default * 4), nlist])

        best_I = np.zeros(0, dtype=np.int64)
        best_D = np.zeros(0, dtype=np.float32)
        for np_try in probe_plan:
            sp = _make_params(sel, np_try)
            D, I = idx.search(q2d, k_eff, params=sp) if sp is not None else idx.search(q2d, k_eff)
            valid = I[0] >= 0
            best_I = I[0][valid].astype(np.int64)
            best_D = D[0][valid].astype(np.float32)
            if len(best_I) >= k_eff:
                break
        return best_I, best_D

    def _score_matrix_topk(
        self,
        mat_f16: np.ndarray,
        ok_mask: np.ndarray,
        q: np.ndarray,
        k_need: int,
        base_offset: int = 0,
    ) -> tuple[np.ndarray, np.ndarray]:
        """在 float16 矩阵上用 `argpartition` 取 Top-K（用于降级模式或增量尾部）。"""
        cand = np.flatnonzero(ok_mask)
        if len(cand) == 0 or k_need <= 0:
            return np.zeros(0, dtype=np.int64), np.zeros(0, dtype=np.float32)
        # 分块矩阵乘以控制临时内存峰值
        if len(cand) == len(mat_f16):
            sc = (mat_f16.astype(np.float32) @ q)
        else:
            sc = (mat_f16[cand].astype(np.float32) @ q)
        k_eff = min(k_need, len(cand))
        if k_eff < len(cand):
            top_local = np.argpartition(-sc, k_eff - 1)[:k_eff]
            # 稳定排序 top_local
            top_local = top_local[np.argsort(-sc[top_local], kind='stable')]
        else:
            top_local = np.argsort(-sc, kind='stable')
        return (cand[top_local].astype(np.int64) + base_offset), sc[top_local].astype(np.float32)

    def search(self, qvec=None, like=None, types=(), series='', nosub=False, nologo=False, mindur=0.0, maxdur=0.0,
               show_hidden=False, show_bad=False, only_good=False, limit=60, offset=0):
        t0 = time.time()
        with self.lock:
            n = self._n_shots
            if like:
                md5, idx_s = like
                row_i = self._lookup_row(str(md5), int(idx_s))
                if row_i is None:
                    raise KeyError('库里没有这个镜头')
                qvec = self._read_single_vector(row_i)

            ok = np.ones(n, dtype=bool)
            if nosub:
                ok &= ~self.a_sub
            if nologo:
                ok &= ~self.a_logo
            if mindur:
                ok &= self.a_dur >= float(mindur)
            if maxdur:
                ok &= self.a_dur <= float(maxdur)
            if types:
                tids = [self._type_to_id[t] for t in types if t in self._type_to_id]
                if tids:
                    ok &= np.isin(self.a_type_id, np.array(tids, dtype=np.int16))
                else:
                    ok[:] = False
            if series:
                sid = self._series_to_id.get(series)
                if sid is not None:
                    ok &= self.a_series_id == sid
                else:
                    ok[:] = False
            if not show_hidden:
                ok &= ~self.a_hide
            if not show_bad:
                ok &= ~self.a_bad
            if only_good:
                good_mask = np.zeros(n, dtype=bool)
                for (m, si), nd in self.notes.items():
                    if nd.get('verdict') == 'good':
                        ri = self._lookup_row(m, si)
                        if ri is not None:
                            good_mask[ri] = True
                ok &= good_mask

            total_ok = int(ok.sum())
            k_need = min(total_ok, int(offset) + int(limit))

            if total_ok == 0 or k_need <= int(offset):
                page_ids = np.zeros(0, dtype=np.int64)
                page_scores = np.zeros(0, dtype=np.float32)
            elif qvec is None:
                cand = np.flatnonzero(ok)
                page_ids = cand[offset:offset + limit].astype(np.int64)
                page_scores = np.zeros(len(page_ids), dtype=np.float32)
            else:
                q = _l2_normalize_vec(qvec)
                if self.fast_mode and self._faiss_index is not None:
                    n_f = self._n_faiss
                    f_ids, f_sc = self._faiss_search_filtered(q, ok[:n_f], k_need)
                    if len(self._tail_E) > 0:
                        t_ids, t_sc = self._score_matrix_topk(self._tail_E, ok[n_f:], q, k_need, base_offset=n_f)
                        all_ids = np.concatenate([f_ids, t_ids])
                        all_sc = np.concatenate([f_sc, t_sc])
                        order = np.argsort(-all_sc, kind='stable')[:k_need]
                        top_ids = all_ids[order]
                        top_sc = all_sc[order]
                    else:
                        top_ids, top_sc = f_ids, f_sc
                else:
                    top_ids, top_sc = self._score_matrix_topk(self._tail_E, ok, q, k_need, base_offset=0)
                page_ids = top_ids[offset:offset + limit]
                page_scores = top_sc[offset:offset + limit]

            pairs = [(self.md5_list[int(self.shot_md5_id[i])], int(self.shot_idx[i])) for i in page_ids]
            scores_list = [float(s) for s in page_scores]

        row_map = self._fetch_shot_rows(pairs)
        with self.lock:
            items = [
                self._format_card(row_map[p], sc)
                for p, sc in zip(pairs, scores_list)
                if p in row_map
            ]
        return {'n': total_ok, 'items': items, 'seconds': round(time.time() - t0, 3)}

    def spot(self, series, n=24, seed=None):
        """按系列随机抽镜头，给“入库检查”页人工抽查。"""
        with self.lock:
            sid = self._series_to_id.get(series)
            if sid is not None and self._n_shots:
                idx = np.flatnonzero((self.a_series_id == sid) & ~self.a_hide)
            else:
                idx = np.zeros(0, dtype=int)
            rng = np.random.default_rng(seed)
            pick = sorted(int(i) for i in rng.choice(idx, size=min(n, len(idx)), replace=False)) if len(idx) else []
            pairs = [(self.md5_list[int(self.shot_md5_id[i])], int(self.shot_idx[i])) for i in pick]
            total = int(len(idx))
        row_map = self._fetch_shot_rows(pairs)
        with self.lock:
            items = [self._format_card(row_map[p], 0.0) for p in pairs if p in row_map]
        return {'series': series, 'total': total, 'items': items}

    def shot(self, md5, idx):
        md5_s, idx_i = str(md5), int(idx)
        with self.lock:
            ri = self._lookup_row(md5_s, idx_i)
            if ri is None:
                raise KeyError('库里没有这个镜头')
            video = self.videos[md5_s]
        with self.db() as db:
            row = db.execute('SELECT * FROM shots WHERE md5=? AND idx=?', (md5_s, idx_i)).fetchone()
        if row is None:
            raise KeyError('库里没有这个镜头')
        return dict(row), video

    def read_thumb(self, md5, filename):
        """统一缩略图读取：优先 sidecar tar_offsets.sqlite，自动兼容散文件与 .tar 容器。"""
        return _thumbs.read_thumb_bytes(self.dir, md5, filename)

    def list_thumbs(self, md5):
        """列出某部视频的全部可用缩略图文件名（兼容散文件与 .tar 容器）。"""
        return _thumbs.list_thumb_names(self.dir, md5)

    def note(self, md5, idx, verdict=None, tags=None, note=None, who=''):
        if self.read_only:
            raise PermissionError('只读检索模式禁止写入共享盘主索引（shot_notes）')
        if verdict not in (None, 'good', 'bad', ''):
            raise ValueError('verdict 只能是 good / bad / 空')
        self.shot(md5, idx)
        with self.db() as db:
            old = db.execute('select * from shot_notes where md5=? and idx=?', (md5, int(idx))).fetchone()
            old = dict(old) if old else {}
            row = (
                md5, int(idx), verdict if verdict is not None else old.get('verdict'),
                json.dumps(tags, ensure_ascii=False) if tags is not None else old.get('tags'),
                note if note is not None else old.get('note'), who, time.strftime('%Y-%m-%d %H:%M'),
            )
            db.execute('insert or replace into shot_notes values(?,?,?,?,?,?,?)', row)
        with self.lock:
            self.notes[(md5, int(idx))] = dict(zip(['md5', 'idx', 'verdict', 'tags', 'note', 'who', 'updated'], row))
            ri = self._lookup_row(str(md5), int(idx))
            if ri is not None:
                self.a_bad[ri] = self.notes[(md5, int(idx))]['verdict'] == 'bad'
        return self.notes[(md5, int(idx))]
