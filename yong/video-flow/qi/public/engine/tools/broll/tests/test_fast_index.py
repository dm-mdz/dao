"""测试拾镜双百倍极速低内存引擎：
1) OPQ+IVF-PQ96 与 Flat 自动选型构建、manifest/sha256、验证 Recall；
2) Library 零 `self.shots` 百万 dict、Fast 模式检索、窄过滤防空、增量尾部兼容、无 fast_index 降级；
3) API 响应字段 100% 兼容（search / like / spot / shot / note / stats）；
4) sidecar tar_offsets.sqlite 命中加速（省去 tarfile 扫头）、过期自动回退 _TAR_CACHE、散文件共存。
"""
import io
import json
import os
import sqlite3
import sys
import tarfile
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from core import fast_index as fi  # noqa: E402
from core import thumbs  # noqa: E402
from core.library import Library  # noqa: E402


def _create_synthetic_lib(
    root: Path,
    *,
    n_videos: int = 8,
    shots_per_video: int = 20,
    with_tar: bool = True,
    with_loose: bool = True,
    seed: int = 123,
) -> tuple[np.ndarray, list[tuple[str, int]]]:
    root.mkdir(parents=True, exist_ok=True)
    (root / "emb").mkdir(exist_ok=True)
    (root / "thumbs").mkdir(exist_ok=True)

    db = sqlite3.connect(root / "broll.sqlite")
    db.executescript(
        """
        CREATE TABLE videos(
            md5 text primary key, local text, netdisk text, title text, category text, series text, season text,
            duration real, w int, h int, fps real, bitrate int, codec text, logo text, nshots int, indexed_at text,
            source text, ref text, license text, aliases text
        );
        CREATE TABLE shots(
            md5 text, idx int, t0 real, t1 real, dur real, thumb text, type text, type_score real, tags text,
            subtitle int, sub_text text, motion real, primary key(md5, idx)
        );
        """
    )

    rng = np.random.default_rng(seed)
    all_vecs = []
    all_keys = []
    # Construct clustered vectors so OPQ+IVF-PQ has realistic semantic neighborhood structure
    protos = rng.standard_normal((32, 768)).astype(np.float32)
    protos /= np.linalg.norm(protos, axis=1, keepdims=True)

    for v in range(n_videos):
        md5 = f"vid_{v:04d}"
        series = f"系列{v % 4}"
        logo = '[["右上", 0.2]]' if (v % 3 == 0) else "[]"
        db.execute(
            "INSERT INTO videos VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
            (
                md5, "", f"/sample_netdisk/{md5}.mp4", f"标题{v}", "01-历史", series, None,
                shots_per_video * 3.0, 1920, 1080, 25.0, 0, "h264", logo,
                shots_per_video, "2026-12-01", "网盘纪录片", None, None, None,
            ),
        )
        p_idx = rng.integers(0, len(protos), size=shots_per_video)
        E = protos[p_idx] + rng.normal(0.0, 0.05, size=(shots_per_video, 768)).astype(np.float32)
        E /= np.linalg.norm(E, axis=1, keepdims=True)
        np.save(root / "emb" / f"{md5}.npy", E.astype(np.float16))
        all_vecs.append(E)

        use_tar = with_tar and (not with_loose or v % 2 == 0)
        tf = tarfile.open(root / "thumbs" / f"{md5}.tar", "w") if use_tar else None
        try:
            for k in range(shots_per_video):
                fname = f"{k:05d}_0.jpg"
                stype = "过渡碎片" if k == 0 else ("情景再现" if k % 2 else "实拍")
                sub = 1 if (k % 5 == 0 and k > 0) else 0
                db.execute(
                    "INSERT INTO shots VALUES(?,?,?,?,?,?,?,?,?,?,?,?)",
                    (
                        md5, k, k * 3.0, k * 3.0 + 2.5, 0.4 if k == 0 else 2.5,
                        fname, stype, 0.35, '[["古装", 0.2]]', sub, "字幕" if sub else "", 1.0,
                    ),
                )
                payload = f"JPG_{md5}_{k}".encode("utf-8")
                if tf is not None:
                    info = tarfile.TarInfo(name=fname)
                    info.size = len(payload)
                    tf.addfile(info, io.BytesIO(payload))
                else:
                    d = root / "thumbs" / md5
                    d.mkdir(parents=True, exist_ok=True)
                    (d / fname).write_bytes(payload)
                all_keys.append((md5, k))
        finally:
            if tf is not None:
                tf.close()

    db.commit()
    db.close()
    return np.concatenate(all_vecs, axis=0), all_keys


class FastIndexEngineTests(unittest.TestCase):
    def test_zero_million_dict_and_fallback_mode(self):
        """无 fast_index 时降级模式同样零 self.shots 百万 dict、API 100% 兼容。"""
        with tempfile.TemporaryDirectory() as td:
            lib_dir = Path(td)
            vecs, _ = _create_synthetic_lib(lib_dir, n_videos=6, shots_per_video=15)
            lib = Library(lib_dir, read_only=False)
            self.assertFalse(lib.fast_mode)
            self.assertFalse(hasattr(lib, "shots"), "严禁保留 self.shots 百万 Python dict！")
            self.assertFalse(hasattr(lib, "idx"), "严禁保留 self.idx 百万 Python dict！")
            self.assertEqual(lib.stats()["shots"], 90)
            self.assertEqual(lib.stats()["videos"], 6)

            r = lib.search(qvec=vecs[5], limit=10)
            self.assertEqual(r["items"][0]["md5"], "vid_0000")
            self.assertEqual(r["items"][0]["idx"], 5)
            expected_keys = {
                "md5", "idx", "t0", "t1", "dur", "thumbs", "type", "tags", "sub", "sub_text",
                "logo", "title", "series", "season", "category", "source", "res", "fps",
                "score", "verdict", "user_tags",
            }
            self.assertEqual(set(r["items"][0].keys()), expected_keys)

            # like + shot + note
            r_like = lib.search(like=("vid_0001", 3), limit=5)
            self.assertEqual((r_like["items"][0]["md5"], r_like["items"][0]["idx"]), ("vid_0001", 3))
            sh_dict, v_dict = lib.shot("vid_0001", 3)
            self.assertEqual(sh_dict["md5"], "vid_0001")
            self.assertEqual(v_dict["title"], "标题1")
            lib.note("vid_0001", 3, verdict="good", note="精选")
            r_good = lib.search(qvec=vecs[18], only_good=True, limit=10)
            self.assertEqual(r_good["n"], 1)
            self.assertEqual((r_good["items"][0]["md5"], r_good["items"][0]["idx"]), ("vid_0001", 3))

    def test_choose_index_factory_scaling(self):
        """校验不同库规模自动选型：<10k Flat，10k..100k 中型 IVF，>=100k 百万级 OPQ96_768,IVF4096,PQ96。"""
        self.assertEqual(fi.choose_index_factory(500), ("Flat", 1))
        self.assertEqual(fi.choose_index_factory(9_999), ("Flat", 1))
        f50k, np50k = fi.choose_index_factory(50_000)
        self.assertTrue(f50k.startswith("OPQ96_768,IVF") and f50k.endswith(",PQ96"))
        self.assertGreaterEqual(np50k, 16)
        f1m, np1m = fi.choose_index_factory(1_000_000)
        self.assertEqual(f1m, "OPQ96_768,IVF4096,PQ96")
        self.assertEqual(np1m, fi.DEFAULT_NPROBE)

    def test_fast_index_opq_ivfpq_narrow_filter_and_incremental_tail(self):
        """验证 OPQ+IVF-PQ 构建、检索、窄过滤不为空、增量尾部兼容、--verify 召回率与 broll.sqlite 未被改写。"""
        with tempfile.TemporaryDirectory() as td:
            lib_dir = Path(td)
            # 12 部 × 250 镜 = 3,000 镜；用 OPQ32_768,IVF32,PQ32x4（16 质心，小样本无欠拟合警告）真走 OPQ+IVF-PQ 完整链路
            vecs, _ = _create_synthetic_lib(lib_dir, n_videos=12, shots_per_video=250)
            orig_tables = set(
                r[0]
                for r in sqlite3.connect(lib_dir / "broll.sqlite")
                .execute("SELECT name FROM sqlite_master WHERE type='table'")
                .fetchall()
            )

            man = fi.build_fast_index(
                lib_dir,
                index_type_override="OPQ32_768,IVF32,PQ32x4",
                nprobe_default=8,
                opq_niter=4,
                merge_lock_file=None,
            )
            self.assertEqual(man["videos_count"], 12)
            self.assertEqual(man["shots_count"], 3000)
            self.assertTrue((lib_dir / "fast_index" / "index.ivfpq").is_file())
            self.assertTrue((lib_dir / "fast_index" / "meta_cols.npz").is_file())
            self.assertTrue((lib_dir / "fast_index" / "tar_offsets.sqlite").is_file())
            self.assertTrue((lib_dir / "fast_index" / "manifest.json").is_file())

            # 主库 broll.sqlite 表结构严禁被改动
            after_tables = set(
                r[0]
                for r in sqlite3.connect(lib_dir / "broll.sqlite")
                .execute("SELECT name FROM sqlite_master WHERE type='table'")
                .fetchall()
            )
            self.assertEqual(orig_tables, after_tables)

            # verify_fast_index 召回率与指标结构校验（32 簇全扫描 nprobe=32 验证链路完整）
            vrep = fi.verify_fast_index(lib_dir, num_queries=15, top_k=60, nprobe=32)
            self.assertGreaterEqual(vrep["recall_at_k"], 0.70, f"OPQ+IVF-PQ 4-bit 合成单测异常: {vrep}")
            self.assertGreater(vrep["load_ms"], 0.0)
            self.assertGreater(vrep["avg_query_ms"], 0.0)

            # Fast 模式 Library 加载 + 常规检索 + 极窄过滤（only_good=True 仅 2 条，绝不为空！）
            lib = Library(lib_dir, read_only=False)
            self.assertTrue(lib.fast_mode)
            self.assertFalse(hasattr(lib, "shots"))

            r = lib.search(qvec=vecs[505], nosub=True, nologo=True, limit=20)
            self.assertGreater(r["n"], 0)
            self.assertEqual(len(r["items"]), 20)
            self.assertTrue(all((not it["sub"]) and (not it["logo"]) for it in r["items"]))

            # 极窄过滤：标 2 条 good，验证 IDSelectorArray 精确返回 2 条，绝不为空
            lib.note("vid_0002", 11, verdict="good")
            lib.note("vid_0005", 77, verdict="good")
            r_narrow = lib.search(qvec=vecs[505], only_good=True, limit=10)
            self.assertEqual(r_narrow["n"], 2)
            self.assertEqual({(it["md5"], it["idx"]) for it in r_narrow["items"]}, {("vid_0002", 11), ("vid_0005", 77)})

            # like=md5:idx 正常（不依赖 IVF DirectMap，直接 mmap 读精确向量）
            r_like = lib.search(like=("vid_0003", 42), limit=10)
            self.assertIn(("vid_0003", 42), {(it["md5"], it["idx"]) for it in r_like["items"][:5]})

            # 模拟增量尾部新增 1 部尚未编入 fast_index 的视频 -> reload 后立即可搜！
            new_md5 = "vid_tail_99"
            con = sqlite3.connect(lib_dir / "broll.sqlite")
            con.execute(
                "INSERT INTO videos VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                (new_md5, "", "/sample_netdisk/tail.mp4", "新增尾部片", "01-历史", "新系列", None, 30.0, 1920, 1080, 25.0, 0, "h264", "[]", 5, "2026-12-01", "网盘纪录片", None, None, None),
            )
            tail_q = np.zeros(768, dtype=np.float32)
            tail_q[0] = 1.0
            tail_E = np.tile(tail_q, (5, 1)).astype(np.float16)
            np.save(lib_dir / "emb" / f"{new_md5}.npy", tail_E)
            for k in range(5):
                con.execute(
                    "INSERT INTO shots VALUES(?,?,?,?,?,?,?,?,?,?,?,?)",
                    (new_md5, k, k * 3.0, k * 3.0 + 2.5, 2.5, f"{k:05d}_0.jpg", "实拍", 0.5, "[]", 0, "", 1.0),
                )
            con.commit()
            con.close()

            lib.load()
            self.assertTrue(lib.fast_mode)
            self.assertEqual(lib.stats()["shots"], 3005)
            r_tail = lib.search(qvec=tail_q, series="新系列", limit=5)
            self.assertEqual(r_tail["n"], 5)
            self.assertEqual(r_tail["items"][0]["md5"], new_md5)

    def test_sidecar_tar_offsets_hit_and_stale_fallback(self):
        """验证 sidecar tar_offsets.sqlite 命中时 0 次 tarfile.open 扫头，过期/修改后自动回退 _TAR_CACHE。"""
        with tempfile.TemporaryDirectory() as td:
            lib_dir = Path(td)
            _create_synthetic_lib(lib_dir, n_videos=4, shots_per_video=8, with_tar=True, with_loose=True)
            fi.build_fast_index(lib_dir, merge_lock_file=None)
            thumbs.invalidate_caches()

            # 1) 命中 sidecar 时，tarfile.open 严禁被调用！（直接 pread O(1)）
            with mock.patch("core.thumbs.tarfile.open", side_effect=AssertionError("sidecar 命中时不该调用 tarfile.open!")):
                b0 = thumbs.read_thumb_bytes(lib_dir, "vid_0000", "00003_0.jpg")
                self.assertEqual(b0, b"JPG_vid_0000_3")
                names = thumbs.list_thumb_names(lib_dir, "vid_0000")
                self.assertEqual(len(names), 8)

            # 2) 历史散文件目录（vid_0001）同样无缝读取
            self.assertEqual(thumbs.read_thumb_bytes(lib_dir, "vid_0001", "00002_0.jpg"), b"JPG_vid_0001_2")

            # 3) 修改 vid_0000.tar（使 sidecar mtime/size 过期），清缓存后自动回退 _TAR_CACHE 读到最新内容！
            new_payload = b"UPDATED_TAR_CONTENT_999"
            tar_p = lib_dir / "thumbs" / "vid_0000.tar"
            with tarfile.open(tar_p, "w") as tf:
                info = tarfile.TarInfo(name="00003_0.jpg")
                info.size = len(new_payload)
                tf.addfile(info, io.BytesIO(new_payload))
            # 确保 mtime 变化
            os.utime(tar_p, (time.time() + 10, time.time() + 10))
            thumbs.invalidate_caches()
            self.assertEqual(thumbs.read_thumb_bytes(lib_dir, "vid_0000", "00003_0.jpg"), new_payload)


if __name__ == "__main__":
    unittest.main(verbosity=2)
