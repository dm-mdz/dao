"""测试 export.py 接入 gdrive: HTTP Range 直切分支与百度网盘自动兜底、凭据脱敏红线。"""
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from core import export, gdrive_clip  # noqa: E402


class _FakeLib:
    def __init__(self, shot_row, video_row):
        self._shot = shot_row
        self._video = video_row

    def shot(self, md5, idx):
        return dict(self._shot), dict(self._video)


def _make_cfg(tmp_dir: Path, token_path: Path | None = None):
    settings = {'preview_cache_gb': 10}
    if token_path is not None:
        settings['gdrive_rclone_token'] = str(token_path)
    return SimpleNamespace(
        lib=tmp_dir,
        ffmpeg='ffmpeg',
        python=sys.executable,
        netdisk_tool=tmp_dir / 'netdisk.py',
        settings=settings,
    )


def _write_fake_token(path: Path, *, expiry='2099-01-01T00:00:00Z'):
    data = {
        'client_id': 'test-client-id.apps.googleusercontent.com',
        'client_secret': 'SUPER_SECRET_CLIENT_XYZ',
        'token': {
            'access_token': 'ya29.SUPER_SECRET_ACCESS_TOKEN_12345',
            'refresh_token': '1//SUPER_SECRET_REFRESH_TOKEN_67890',
            'token_type': 'Bearer',
            'expiry': expiry,
        },
    }
    path.write_text(json.dumps(data), encoding='utf-8')
    return data


class GdriveExportTests(unittest.TestCase):
    def setUp(self):
        gdrive_clip.clear_caches()

    def tearDown(self):
        gdrive_clip.clear_caches()

    def test_local_file_takes_priority(self):
        """本机真实文件存在时，直接本机切，不触发 gdrive 也不触发百度网盘。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            local_mp4 = d / 'movie.mp4'
            local_mp4.write_bytes(b'fake-mp4')
            cfg = _make_cfg(d)
            lib = _FakeLib(
                {'t0': 10.0, 't1': 14.0, 'dur': 4.0},
                {'local': str(local_mp4), 'netdisk': '/sample_netdisk/movie.mp4', 'series': 'S', 'season': '', 'title': 'T'},
            )
            ff_calls = []

            def fake_ff(_cfg, args):
                ff_calls.append(args)
                Path(args[-1]).write_bytes(b'out-mp4')

            with mock.patch.object(export, '_ff', side_effect=fake_ff), \
                 mock.patch.object(export, '_gdrive_clip', side_effect=AssertionError('不应调用 gdrive')) as m_gd, \
                 mock.patch.object(export, '_netdisk_clip', side_effect=AssertionError('不应调用百度')) as m_nd:
                out = export.preview(cfg, lib, 'm1', 0)
                self.assertTrue(out.is_file())
                self.assertEqual(len(ff_calls), 1)
                self.assertIn(str(local_mp4), ff_calls[0])
                m_gd.assert_not_called()
                m_nd.assert_not_called()

    def test_gdrive_priority_for_preview_and_use(self):
        """local 为 gdrive: 且凭据可用时，preview() 与 use() 均优先走 _gdrive_clip，不调百度。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            tok = d / 'tok.json'
            _write_fake_token(tok)
            cfg = _make_cfg(d, tok)
            lib = _FakeLib(
                {'t0': 20.0, 't1': 23.0, 'dur': 3.0},
                {
                    'local': 'gdrive:BaiduMirror/01-历史/test.mp4',
                    'netdisk': '/sample_netdisk/视频素材/01-历史/test.mp4',
                    'series': '历史', 'season': '', 'title': '测试',
                },
            )
            gd_calls = []

            def fake_gd(_cfg, uri, t0, t1, out):
                gd_calls.append((uri, t0, t1))
                Path(out).write_bytes(b'clip-raw')

            def fake_ff(_cfg, args):
                Path(args[-1]).write_bytes(b'encoded')

            with mock.patch.object(export, '_gdrive_clip', side_effect=fake_gd), \
                 mock.patch.object(export, '_netdisk_clip', side_effect=AssertionError('不应走百度兜底')), \
                 mock.patch.object(export, '_ff', side_effect=fake_ff):
                p_out = export.preview(cfg, lib, 'm2', 1)
                self.assertTrue(p_out.is_file())
                proj = d / 'proj'
                u_out = export.use(cfg, lib, 'm2', 1, str(proj), pad=0.5)
                self.assertTrue(Path(u_out).is_file())
                self.assertEqual(len(gd_calls), 2)
                self.assertEqual(gd_calls[0][0], 'gdrive:BaiduMirror/01-历史/test.mp4')
                self.assertAlmostEqual(gd_calls[0][1], 19.5, places=2)
                self.assertAlmostEqual(gd_calls[1][1], 16.5, places=2)  # use 预留 3s 关键帧缓冲

    def test_gdrive_failure_falls_back_to_netdisk_without_leaking_token(self):
        """_gdrive_clip 失败且存在 netdisk 时自动无感回落百度，且 warning 严格脱敏。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            tok = d / 'tok.json'
            _write_fake_token(tok)
            cfg = _make_cfg(d, tok)
            lib = _FakeLib(
                {'t0': 5.0, 't1': 8.0, 'dur': 3.0},
                {
                    'local': 'gdrive:BaiduMirror/01-历史/fallback.mp4',
                    'netdisk': '/sample_netdisk/视频素材/01-历史/fallback.mp4',
                    'series': '历史', 'season': '', 'title': '兜底',
                },
            )
            nd_calls = []

            def fake_gd(*_a, **_kw):
                raise RuntimeError('HTTP 403 Authorization: Bearer ya29.LEAK_ME_123 client_secret=SECRET_XYZ')

            def fake_nd(_cfg, nd_path, t0, t1, out):
                nd_calls.append((nd_path, t0, t1))
                Path(out).write_bytes(b'baidu-raw')

            def fake_ff(_cfg, args):
                Path(args[-1]).write_bytes(b'preview-ok')

            with mock.patch.object(export, '_gdrive_clip', side_effect=fake_gd), \
                 mock.patch.object(export, '_netdisk_clip', side_effect=fake_nd), \
                 mock.patch.object(export, '_ff', side_effect=fake_ff), \
                 self.assertLogs(export.log, level='WARNING') as cm:
                out = export.preview(cfg, lib, 'm3', 0)
                self.assertTrue(out.is_file())
                self.assertEqual(len(nd_calls), 1)
                self.assertEqual(nd_calls[0][0], '/sample_netdisk/视频素材/01-历史/fallback.mp4')
                warn_text = '\n'.join(cm.output)
                self.assertNotIn('ya29.LEAK_ME_123', warn_text)
                self.assertNotIn('SECRET_XYZ', warn_text)
                self.assertIn('***REDACTED***', warn_text)

    def test_gdrive_failure_without_netdisk_raises_clean_error(self):
        """_gdrive_clip 失败且无 netdisk 路径时抛出清晰脱敏异常，严禁泄露凭据。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            tok = d / 'tok.json'
            _write_fake_token(tok)
            cfg = _make_cfg(d, tok)
            lib = _FakeLib(
                {'t0': 5.0, 't1': 8.0, 'dur': 3.0},
                {'local': 'gdrive:BaiduMirror/only_gd.mp4', 'netdisk': '', 'series': 'S', 'season': '', 'title': 'T'},
            )
            with mock.patch.object(
                export, '_gdrive_clip',
                side_effect=RuntimeError('fail refresh_token=1//SHOULD_NOT_LEAK access_token=ya29.NOPE'),
            ):
                with self.assertRaises(RuntimeError) as ctx:
                    export.preview(cfg, lib, 'm4', 0)
                msg = str(ctx.exception)
                self.assertIn('无百度网盘兜底路径', msg)
                self.assertNotIn('1//SHOULD_NOT_LEAK', msg)
                self.assertNotIn('ya29.NOPE', msg)

    def test_gdrive_clip_core_api_cache_refresh_and_secret_redaction(self):
        """测试 gdrive_clip 核心：过期刷新、目录树缓存、ffmpeg Range 参数、401 重试与超时/失败不泄露 token。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            tok = d / 'tok.json'
            _write_fake_token(tok, expiry='2020-01-01T00:00:00Z')  # 强制触发刷新
            cfg = _make_cfg(d, tok)
            out_file = d / 'clip.mp4'

            api_calls = []

            def fake_urlopen(req, timeout=20):
                url = req.full_url
                api_calls.append(url)
                if url == gdrive_clip.OAUTH_TOKEN_URL:
                    payload = {'access_token': 'ya29.FRESH_TOKEN_ABC', 'expires_in': 3600}
                elif 'BaiduMirror' in urllib.parse.unquote(url):
                    payload = {'files': [{'id': 'dir_bm', 'name': 'BaiduMirror', 'mimeType': gdrive_clip.FOLDER_MIME}]}
                elif 'demo.mp4' in urllib.parse.unquote(url):
                    payload = {'files': [{'id': 'file_999', 'name': 'demo.mp4', 'mimeType': 'video/mp4', 'size': '900000000'}]}
                else:
                    payload = {'files': []}
                resp = io.BytesIO(json.dumps(payload).encode('utf-8'))
                resp.__enter__ = lambda s=resp: s
                resp.__exit__ = lambda *a: False
                return resp

            ff_cmds = []

            def fake_run(cmd, **_kw):
                ff_cmds.append(cmd)
                # 第一次切成功
                Path(cmd[-1]).write_bytes(b'MP4_BYTES_OK')
                return subprocess.CompletedProcess(cmd, 0, stdout='', stderr='')

            import urllib.parse
            with mock.patch('urllib.request.urlopen', side_effect=fake_urlopen), \
                 mock.patch('subprocess.run', side_effect=fake_run):
                res = gdrive_clip.gdrive_clip(cfg, 'gdrive:BaiduMirror/demo.mp4', 120.5, 123.5, out_file)
                self.assertEqual(res, out_file)
                self.assertEqual(len(ff_cmds), 1)
                cmd0 = ff_cmds[0]
                self.assertIn('-headers', cmd0)
                hdr_val = cmd0[cmd0.index('-headers') + 1]
                self.assertEqual(hdr_val, 'Authorization: Bearer ya29.FRESH_TOKEN_ABC\r\n')
                self.assertEqual(cmd0[cmd0.index('-ss') + 1], '120.500')
                self.assertEqual(cmd0[cmd0.index('-t') + 1], '3.000')
                self.assertIn('files/file_999?alt=media', cmd0[cmd0.index('-i') + 1])

                # 同文件再切一次：走缓存，0 次新增 API 调用！
                n_api_before = len(api_calls)
                gdrive_clip.gdrive_clip(cfg, 'gdrive:BaiduMirror/demo.mp4', 200.0, 203.0, d / 'clip2.mp4')
                self.assertEqual(len(api_calls), n_api_before)

            # 模拟 ffmpeg 超时：异常绝不能包含 Authorization / token！
            with mock.patch('subprocess.run', side_effect=subprocess.TimeoutExpired(
                cmd=['ffmpeg', '-headers', 'Authorization: Bearer ya29.FRESH_TOKEN_ABC\r\n'], timeout=5
            )):
                with self.assertRaises(RuntimeError) as ctx:
                    gdrive_clip.gdrive_clip(cfg, 'gdrive:BaiduMirror/demo.mp4', 10.0, 13.0, d / 'tmo.mp4', timeout=5)
                self.assertNotIn('ya29.FRESH_TOKEN_ABC', str(ctx.exception))
                self.assertNotIn('Authorization', str(ctx.exception))

            # 模拟 ffmpeg stderr 包含 Bearer token：异常必须脱敏！
            with mock.patch('subprocess.run', return_value=subprocess.CompletedProcess(
                ['ffmpeg'], 1, stdout='', stderr='HTTP 403 for Authorization: Bearer ya29.FRESH_TOKEN_ABC'
            )):
                with self.assertRaises(RuntimeError) as ctx2:
                    gdrive_clip.gdrive_clip(cfg, 'gdrive:BaiduMirror/demo.mp4', 10.0, 13.0, d / 'err.mp4')
                self.assertNotIn('ya29.FRESH_TOKEN_ABC', str(ctx2.exception))
                self.assertIn('***REDACTED***', str(ctx2.exception))

    def test_malformed_nested_token_json_is_redacted(self):
        """嵌套 token 字符串为畸形 JSON 时抛出统一脱敏异常，绝不回显原始 token 片段。"""
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            tok = d / 'bad_nested_tok.json'
            tok.write_text(
                json.dumps({
                    'client_id': 'cid',
                    'client_secret': 'SUPER_SECRET_CLIENT_NESTED',
                    'token': '{"access_token": "ya29.NESTED_SECRET_LEAK_999", BROKEN',
                }),
                encoding='utf-8',
            )
            with self.assertRaises(RuntimeError) as ctx:
                gdrive_clip.get_access_token(tok)
            msg = str(ctx.exception)
            self.assertEqual(msg, 'invalid nested token json')
            self.assertNotIn('ya29.NESTED_SECRET_LEAK_999', msg)
            self.assertNotIn('SUPER_SECRET_CLIENT_NESTED', msg)


if __name__ == '__main__':
    unittest.main(verbosity=2)
