"""DAO-069 offline contract tests for cross-platform CLI flags, FFmpeg GOP/AAC, and zero-side-effect imports."""
import importlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

QA_DIR = Path(__file__).resolve().parents[1]
QI_PUBLIC_DIR = QA_DIR.parents[2]
HFZ45_DIR = QI_PUBLIC_DIR / 'tools' / 'hfz45'

for _dir in (str(QA_DIR), str(HFZ45_DIR)):
    if _dir not in sys.path:
        sys.path.insert(0, _dir)

import _xplat
import post
import review_package
import run_episode
import tts_gen


def _cmd_pair_present(cmd, flag, value):
    for idx in range(len(cmd) - 1):
        if cmd[idx] == flag and cmd[idx + 1] == value:
            return True
    return False


class XplatAacCodecTests(unittest.TestCase):
    def test_explicit_system_selection(self):
        self.assertEqual(_xplat.aac_codec('Darwin'), 'aac_at')
        self.assertEqual(_xplat.aac_codec('Windows'), 'aac')
        self.assertEqual(_xplat.aac_codec('Linux'), 'aac')

    def test_mocked_platform_system(self):
        with mock.patch.object(_xplat.platform, 'system', return_value='Darwin'):
            self.assertEqual(_xplat.aac_codec(), 'aac_at')
        with mock.patch.object(_xplat.platform, 'system', return_value='Windows'):
            self.assertEqual(_xplat.aac_codec(), 'aac')
        with mock.patch.object(_xplat.platform, 'system', return_value='Linux'):
            self.assertEqual(_xplat.aac_codec(), 'aac')


class PostAndRunEpisodeCodecGopTests(unittest.TestCase):
    def test_post_deliver_cmd_has_gop_60_and_platform_aac(self):
        with mock.patch.object(_xplat.platform, 'system', return_value='Darwin'):
            cmd_mac = post.build_deliver_cmd('ffmpeg', 'master.mov', 'deliver.mp4')
        self.assertTrue(_cmd_pair_present(cmd_mac, '-g', '60'))
        self.assertTrue(_cmd_pair_present(cmd_mac, '-keyint_min', '60'))
        self.assertTrue(_cmd_pair_present(cmd_mac, '-c:a', 'aac_at'))

        with mock.patch.object(_xplat.platform, 'system', return_value='Windows'):
            cmd_win = post.build_deliver_cmd('ffmpeg', 'master.mov', 'deliver.mp4')
        self.assertTrue(_cmd_pair_present(cmd_win, '-g', '60'))
        self.assertTrue(_cmd_pair_present(cmd_win, '-keyint_min', '60'))
        self.assertTrue(_cmd_pair_present(cmd_win, '-c:a', 'aac'))

    def test_post_picture_cmd_has_gop_60_and_no_audio(self):
        cmd_pic = post.build_picture_cmd('ffmpeg', 'master.mov', 'picture.mp4')
        self.assertIn('-an', cmd_pic)
        self.assertTrue(_cmd_pair_present(cmd_pic, '-g', '60'))
        self.assertTrue(_cmd_pair_present(cmd_pic, '-keyint_min', '60'))

    def test_run_episode_audfast_uses_platform_aac(self):
        with mock.patch.object(_xplat.platform, 'system', return_value='Darwin'):
            cmd_mac = run_episode.build_audfast_cmd('ffmpeg', 'base.mp4', 'stems', 'out.mp4')
        self.assertTrue(_cmd_pair_present(cmd_mac, '-c:v', 'copy'))
        self.assertTrue(_cmd_pair_present(cmd_mac, '-c:a', 'aac_at'))

        with mock.patch.object(_xplat.platform, 'system', return_value='Windows'):
            cmd_win = run_episode.build_audfast_cmd('ffmpeg', 'base.mp4', 'stems', 'out.mp4')
        self.assertTrue(_cmd_pair_present(cmd_win, '-c:v', 'copy'))
        self.assertTrue(_cmd_pair_present(cmd_win, '-c:a', 'aac'))

    def test_post_help_runs_offline(self):
        res = subprocess.run(
            [sys.executable, str(HFZ45_DIR / 'post.py'), '--help'],
            capture_output=True,
            text=True,
            encoding='utf-8',
            errors='replace',
            check=False,
        )
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn('--deliv', res.stdout)


class RunEpisodeCliContractTests(unittest.TestCase):
    def test_root_and_project_dir_aliases(self):
        parser = run_episode.build_parser()
        args_root = parser.parse_args(['--root', '/tmp/demo_001_ep'])
        args_proj = parser.parse_args(['--project-dir', '/tmp/demo_001_ep'])
        args_short = parser.parse_args(['-P', '/tmp/demo_001_ep'])
        self.assertEqual(args_root.root, '/tmp/demo_001_ep')
        self.assertEqual(args_proj.root, '/tmp/demo_001_ep')
        self.assertEqual(args_short.root, '/tmp/demo_001_ep')

    def test_run_episode_help_lists_project_dir_and_sanitized(self):
        res = subprocess.run(
            [sys.executable, str(HFZ45_DIR / 'run_episode.py'), '--help'],
            capture_output=True,
            text=True,
            encoding='utf-8',
            errors='replace',
            check=False,
        )
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn('--project-dir', res.stdout)
        self.assertIn('--root', res.stdout)

        src = (HFZ45_DIR / 'run_episode.py').read_text(encoding='utf-8')
        self.assertNotIn('Cut' + 'Buddy', src)
        self.assertNotIn('韩非' + '子', src)


class ReviewPackageCliContractTests(unittest.TestCase):
    def test_review_project_and_cutbuddy_project_aliases(self):
        parser = review_package.build_parser()
        a_new = parser.parse_args(['review/', '--review-project', 'proj.json'])
        a_old = parser.parse_args(['review/', '--cutbuddy-project', 'proj.json'])
        self.assertEqual(a_new.cutbuddy_project, Path('proj.json'))
        self.assertEqual(a_old.cutbuddy_project, Path('proj.json'))

    def test_check_cutbuddy_symbol_preserved(self):
        self.assertTrue(callable(review_package.check_cutbuddy))
        project = {
            'tracks': [{'id': 'a1', 'kind': 'audio', 'muted': True}],
            'assets': [{'id': 'n', 'kind': 'audio', 'path': 'review/narration.wav'}],
            'clips': [{'id': 'c1', 'trackId': 'a1', 'assetId': 'n', 'volume': 1}],
        }
        problems = review_package.check_cutbuddy(project)
        self.assertEqual(len(problems), 1)

    def test_review_package_help_lists_both_aliases(self):
        res = subprocess.run(
            [sys.executable, str(QA_DIR / 'review_package.py'), '--help'],
            capture_output=True,
            text=True,
            encoding='utf-8',
            errors='replace',
            check=False,
        )
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertIn('--review-project', res.stdout)
        self.assertIn('--cutbuddy-project', res.stdout)
        self.assertNotIn('Cut' + 'Buddy', review_package.__doc__ or '')


class TtsGenContractTests(unittest.TestCase):
    def test_import_and_help_have_zero_side_effects_without_machine_config(self):
        env = dict(os.environ)
        env['DAO_PATHS'] = str(Path(tempfile.gettempdir()) / 'nonexistent_dao_machine_069.json')
        env['VW3_PATHS'] = env['DAO_PATHS']

        res = subprocess.run(
            [sys.executable, str(HFZ45_DIR / 'tts_gen.py'), '--help'],
            capture_output=True,
            text=True,
            encoding='utf-8',
            errors='replace',
            env=env,
            check=False,
        )
        self.assertEqual(res.returncode, 0, res.stderr)
        for flag in ('--endpoint', '--binding', '--channel', '--retry'):
            self.assertIn(flag, res.stdout)

        with mock.patch.dict(os.environ, env, clear=False):
            reloaded = importlib.reload(tts_gen)
            self.assertTrue(callable(reloaded.build_parser))

    def test_argparse_accepts_binding_endpoint_and_channel(self):
        parser = tts_gen.build_parser()
        args_bind = parser.parse_args([
            'tts_lines.json',
            'out_dir',
            'a',
            '--endpoint',
            'http://127.0.0.1:7860',
            '--binding',
            'voice_binding.json',
        ])
        self.assertEqual(args_bind.tts_lines, Path('tts_lines.json'))
        self.assertEqual(args_bind.outdir, Path('out_dir'))
        self.assertEqual(args_bind.take, 'a')
        self.assertEqual(args_bind.only, '')
        self.assertEqual(args_bind.endpoint, 'http://127.0.0.1:7860')
        self.assertEqual(args_bind.binding, Path('voice_binding.json'))
        self.assertEqual(args_bind.channel, '')
        self.assertFalse(args_bind.retry)

        args_ch = parser.parse_args([
            'tts_lines.json',
            'out_dir',
            'b',
            'P01,P02',
            '--channel',
            'demo-channel',
            '--retry',
        ])
        self.assertEqual(args_ch.only, 'P01,P02')
        self.assertEqual(args_ch.channel, 'demo-channel')
        self.assertIsNone(args_ch.binding)
        self.assertTrue(args_ch.retry)

    def test_binding_or_channel_required_and_mutually_exclusive(self):
        parser = tts_gen.build_parser()
        with mock.patch('sys.stderr', new_callable=io.StringIO):
            with self.assertRaises(SystemExit) as ctx_missing:
                parser.parse_args(['tts_lines.json', 'out_dir', 'a'])
            self.assertNotEqual(ctx_missing.exception.code, 0)

            with self.assertRaises(SystemExit) as ctx_both:
                parser.parse_args([
                    'tts_lines.json',
                    'out_dir',
                    'a',
                    '--binding',
                    'b.json',
                    '--channel',
                    'demo',
                ])
            self.assertNotEqual(ctx_both.exception.code, 0)

    def test_resolve_binding_offline_and_no_private_default(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            root = Path(tmpdir)
            bind_file = root / 'voice_binding.json'
            bind_data = {'参考音频': 'ref.wav', '参数': {'temperature': 0.8}}
            bind_file.write_text(json.dumps(bind_data, ensure_ascii=False), encoding='utf-8')
            path_out, parsed, ref_path = tts_gen.resolve_binding(bind_file, '')
            self.assertEqual(path_out, bind_file)
            self.assertEqual(parsed['参数']['temperature'], 0.8)
            self.assertEqual(ref_path, root / 'ref.wav')

        src = (HFZ45_DIR / 'tts_gen.py').read_text(encoding='utf-8')
        self.assertNotIn('shusheng-' + 'feiqi', src)

    def test_non_gradio_protocol_raises_clear_error(self):
        class _FakeResp:
            def __enter__(self):
                return self

            def __exit__(self, exc_type, exc, tb):
                return False

            def read(self):
                return b'{"status": "not-gradio"}'

        class _FakeOpener:
            def open(self, url, timeout=30):
                return _FakeResp()

        with self.assertRaises(RuntimeError) as ctx:
            tts_gen.fetch_method_choice(_FakeOpener(), 'http://127.0.0.1:7862')
        self.assertIn('IndexTTS2 Gradio', str(ctx.exception))


class XplatColumnAndLutIndirectionTests(unittest.TestCase):
    def test_default_column_key_precedence(self):
        import paths as _paths

        with mock.patch.dict(os.environ, {'DAO_COLUMN_KEY': 'env-col'}, clear=False):
            self.assertEqual(_xplat.default_column_key(), 'env-col')

        clean_env = {k: v for k, v in os.environ.items() if k != 'DAO_COLUMN_KEY'}
        with mock.patch.dict(os.environ, clean_env, clear=True):
            with mock.patch.object(
                _paths,
                'load',
                return_value={'paths': {'column_assets': {'值': {'_note': 'skip', 'demo-col': '/tmp/demo'}}}},
            ):
                self.assertEqual(_xplat.default_column_key(), 'demo-col')

            with mock.patch.object(_paths, 'load', return_value={'paths': {}}):
                self.assertEqual(_xplat.default_column_key(), 'example-column')

            with mock.patch.object(_paths, 'load', side_effect=SystemExit(1)):
                self.assertEqual(_xplat.default_column_key(), 'example-column')

    def test_style_lut_dir_and_rel_precedence(self):
        import paths as _paths

        with mock.patch.dict(
            os.environ,
            {'DAO_STYLE_LUT_DIR': 'env-look', 'DAO_STYLE_LUT': 'override/custom.cube'},
            clear=False,
        ):
            self.assertEqual(_xplat.style_lut_dir(), 'env-look')
            self.assertEqual(_xplat.style_lut_rel(), 'override/custom.cube')

        clean_env = {k: v for k, v in os.environ.items() if k not in ('DAO_STYLE_LUT_DIR', 'DAO_STYLE_LUT')}
        with mock.patch.dict(os.environ, clean_env, clear=True):
            with mock.patch.object(
                _paths,
                'load',
                return_value={
                    'vars': {'STYLE_LUT_DIR': 'vars-look'},
                    'paths': {'style_lut_dir': {'值': 'paths-look'}},
                },
            ):
                self.assertEqual(_xplat.style_lut_dir(), 'vars-look')
                self.assertEqual(_xplat.style_lut_rel('look_v2.cube'), 'vars-look/look_v2.cube')

            with mock.patch.object(
                _paths,
                'load',
                return_value={
                    'vars': {'STYLE_LUT_DIR': '<placeholder>'},
                    'paths': {'style_lut_dir': {'值': 'paths-look'}},
                },
            ):
                self.assertEqual(_xplat.style_lut_dir(), 'paths-look')
                self.assertEqual(_xplat.style_lut_rel(), 'paths-look/look_v2.cube')

            with mock.patch.object(_paths, 'load', return_value={'vars': {}, 'paths': {}}):
                self.assertEqual(_xplat.style_lut_dir(), 'default')
                self.assertEqual(_xplat.style_lut_rel(), 'default/look_v2.cube')

            with mock.patch.object(_paths, 'load', side_effect=SystemExit(1)):
                self.assertEqual(_xplat.style_lut_dir(), 'default')
                self.assertEqual(_xplat.style_lut_rel('v3.cube'), 'default/v3.cube')

    def test_hfz45_scrubbed_scripts_contain_no_private_defaults(self):
        banned = (
            '韩非' + '子',
            '书生' + '匪气',
            'Shusheng' + 'Feiqi',
            'shusheng-' + 'feiqi',
            'hanfei' + 'zi',
            'sf-' + 'hanfei' + 'zi',
            'm1' + 'dev',
            '靖郭' + '君',
            '韩昭' + '侯',
            '郑' + '袖',
            '六' + '微',
        )
        targets = (
            HFZ45_DIR / '_xplat.py',
            HFZ45_DIR / 'bridges.py',
            HFZ45_DIR / 'dv_build.py',
            HFZ45_DIR / 'graderules.py',
            HFZ45_DIR / 'preflight.ps1',
            HFZ45_DIR / 'refhints.py',
            HFZ45_DIR / 'run_episode.ps1',
            HFZ45_DIR / 'run_episode.py',
            HFZ45_DIR / 'sec_shots.py',
            HFZ45_DIR / 'secondary.py',
            HFZ45_DIR / 'xmlgrade.py',
            HFZ45_DIR / 'templates' / 'aud_template.py',
            HFZ45_DIR / 'templates' / 'events_template.py',
        )
        for path in targets:
            text = path.read_text(encoding='utf-8')
            low = text.lower()
            for term in banned:
                self.assertNotIn(
                    term.lower(),
                    low,
                    msg=f'Private token leaked in {path.name}',
                )


if __name__ == '__main__':
    unittest.main()
