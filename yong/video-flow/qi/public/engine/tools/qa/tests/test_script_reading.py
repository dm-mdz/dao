"""Synthetic unit & integration tests for script_reading.py (DAO-077).

Covers both:
  1. Offline stdlib-only contract tests (zero pypinyin dependency; must pass under bare python3).
  2. Real pypinyin integration tests (skipped only when pypinyin is unavailable; 0 skips under pron_python).
"""
import importlib.util
import io
import json
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

QA_DIR = Path(__file__).resolve().parents[1]
VOICE_DIR = QA_DIR.parent / 'voice'

for _d in (str(QA_DIR), str(VOICE_DIR)):
    if _d not in sys.path:
        sys.path.insert(0, _d)

import projection  # noqa: E402
import script_reading  # noqa: E402

HAS_PYPINYIN = importlib.util.find_spec('pypinyin') is not None


def _run_main(argv):
    out_buf, err_buf = io.StringIO(), io.StringIO()
    with redirect_stdout(out_buf), redirect_stderr(err_buf):
        code = script_reading.main(argv)
    return code, out_buf.getvalue(), err_buf.getvalue()


class ScriptReadingOfflineContractTests(unittest.TestCase):
    """Pure stdlib contract tests: must run cleanly without pypinyin."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def _write(self, name, content):
        p = self.dir / name
        p.write_text(content, encoding='utf-8')
        return p

    def test_dual_track_projection_matches_voice_projection(self):
        annotated = '他@{hook}去〔得｜DE2〕见||朋友@{/hook}，说〔对｜队〕了@{beat!}，译作〔NASA｜纳萨〕\\〔保留\\〕。'
        parsed = script_reading.parse_annotated_line(annotated)
        proj = projection.project(parsed['display_text'], annotated, 'v1')
        self.assertEqual(parsed['display_text'], proj['display_text'])
        self.assertEqual(parsed['spoken_text'], proj['spoken_text'])
        self.assertEqual(parsed['display_text'], '他去得见朋友，说对了，译作NASA〔保留〕。')
        self.assertEqual(parsed['spoken_text'], '他去DE2见朋友，说队了，译作纳萨〔保留〕。')

    def test_invalid_dual_text_fails_closed_exit_2(self):
        bad_script = self._write('bad_dual.md', 'P01 这里有个〔未闭合标记。\n')
        code, _, err = _run_main(['--script', str(bad_script), '--no-pypinyin'])
        self.assertEqual(code, 2)
        self.assertIn('UNCLOSED_DUAL_TEXT', err)

        half_pipe = self._write('half_pipe.md', 'P01 这里用了半角〔得|DE2〕。\n')
        code, _, err = _run_main(['--script', str(half_pipe), '--no-pypinyin'])
        self.assertEqual(code, 2)
        self.assertIn('INVALID_DUAL_TEXT', err)

    def test_missing_pypinyin_fails_closed_unless_explicitly_skipped(self):
        script = self._write('s.md', 'P01 今天天气不错。\n')
        with mock.patch.object(
            script_reading,
            '_load_pypinyin',
            side_effect=script_reading.ScriptReadingError('MISSING_PYPINYIN', 'no pypinyin'),
        ):
            code, _, err = _run_main(['--script', str(script)])
            self.assertEqual(code, 2)
            self.assertIn('MISSING_PYPINYIN', err)

        out_json = self.dir / 'out.json'
        code, _, _ = _run_main(['--script', str(script), '--no-pypinyin', '--json', str(out_json)])
        self.assertEqual(code, 0)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        self.assertTrue(rep['pypinyin_skipped'])
        self.assertEqual(rep['schema_version'], 2)
        for key in ('script', 'polyphones', 'common_skipped', 'erhua', 'classical', 'script_sha256', 'file_sha256'):
            self.assertIn(key, rep)

    def test_alignment_mismatch_fails_closed_exit_2(self):
        script = self._write('align.md', 'P01 简短测试句。\n')

        class _FakeStyle:
            TONE3 = 'tone3'

        def _broken_pinyin(text, **kwargs):
            # Intentionally return fewer items than len(text)
            return [['x']]

        with self.assertRaises(script_reading.ScriptReadingError) as ctx:
            script_reading.scan_script(
                script_reading.extract_paragraphs(script.read_text(encoding='utf-8')),
                use_pypinyin=True,
                pinyin_fn=_broken_pinyin,
                style_cls=_FakeStyle,
            )
        self.assertEqual(ctx.exception.code, 'PYPINYIN_ALIGNMENT_MISMATCH')

    def test_dataflow_contract_dual_text_anchors_and_classical(self):
        script = self._write(
            'annotated.md',
            '# 口播标注稿\n'
            'P01 @{hook}他〔得｜DE2〕去看看||，然后说〔对｜队〕了@{/hook}。\n'
            'P02 文献记载《齐民要术》中写道：顺天时，量地利，则用力少而成功多。\n'
            'P03 太空机构〔NASA｜纳萨〕与〔O型｜欧型〕样本，加上〔好｜HAO4〕评。\n',
        )
        out_json = self.dir / 'annotated.json'
        table = self._write(
            'table.md',
            '| 编号 | 词条 | 段号 |\n'
            '|---|---|---|\n'
            '| A01 | 得 | P01 |\n'
            '| A02 | 对 | P01 |\n',
        )
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(table),
            '--no-pypinyin',
            '--strict',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 0, err)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        self.assertEqual(rep['non_zh_leaks'], [])
        # “对”已由 〔对｜队〕 钉死，spoken_text 不再报儿化风险
        self.assertFalse(any(e['hit'] == '对' for e in rep['erhua']))
        # classical 扫 display_text，保留书名号与文言引句
        classical_texts = [c['text'] for c in rep['classical']]
        self.assertIn('《齐民要术》', classical_texts)
        self.assertTrue(any('则用力少' in t for t in classical_texts))
        # 表中“得”和“对”通过 display_text ∪ spoken_text 命中，零幽灵、零错段
        self.assertEqual(rep['table_verification']['ghost_terms'], [])
        self.assertEqual(rep['table_verification']['wrong_paragraphs'], [])
        # 历史手工表缺指纹头在 --strict 下仅记 warning，不硬阻断
        self.assertIn('MISSING_SCRIPT_HASH_HEADER', rep['warnings'])

    def test_non_zh_tts_leak_and_allowlists(self):
        script = self._write(
            'latin.md',
            'P01 这里有O型血和NASA项目。\n'
            'P02 双文本偷渡〔NASA｜NASA〕和〔O型｜O型〕，以及裸写DE2和H2O。\n',
        )
        code, _, _ = _run_main(['--script', str(script), '--no-pypinyin', '--fail-on', 'NON_ZH_TTS_LEAK'])
        self.assertEqual(code, 1)

        out_json = self.dir / 'latin_allow.json'
        code, _, err = _run_main([
            '--script', str(script),
            '--no-pypinyin',
            '--allow-latin', 'NASA,O,DE2',
            '--allow-latin-regex', '^(H2O)$',
            '--fail-on', 'NON_ZH_TTS_LEAK',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 0, err)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        self.assertEqual(rep['non_zh_leaks'], [])
        self.assertEqual(rep['thresholds']['allow_latin'], ['NASA', 'O', 'DE2'])
        self.assertEqual(rep['thresholds']['allow_latin_regex'], ['^(H2O)$'])

    def test_table_parser_parenthesis_depth_and_ranges(self):
        table_md = (
            '<!-- script_sha256: abcdef0123456789 -->\n'
            '## 变更记录\n'
            '| 日期 | 修改说明 |\n'
            '|---|---|\n'
            '| 2026-01-01 | 初版 |\n'
            '## 读音核定表\n'
            '| 编号 | 词/字 | 读音 | 段落 | 状态 |\n'
            '|---|---|---|---|---|\n'
            '| B01 | 冷血(P03/P10) / 较量(P05) | xuè / liàng | | 在用 |\n'
            '| B02 | 对不上(P04/P09) | duì bù shàng | | 在用 |\n'
            '| B03 | 大行(xíng) | xíng | P4-P6 | 在用 |\n'
            '| B04 | ~~废弃词~~ | fèi | P01 | 已删 |\n'
        )
        parsed = script_reading.parse_pronunciation_table(table_md, table_section='读音表|读音核定')
        self.assertEqual(parsed['table_script_sha'], 'abcdef0123456789')
        self.assertEqual(len(parsed['skipped_rows']), 1)
        by_term = {e['term']: e for e in parsed['entries']}
        self.assertEqual(set(by_term.keys()), {'冷血', '较量', '对不上', '大行'})
        self.assertEqual(by_term['冷血']['para_keys'], [('P', 3), ('P', 10)])
        self.assertEqual(by_term['较量']['para_keys'], [('P', 5)])
        self.assertEqual(by_term['对不上']['para_keys'], [('P', 4), ('P', 9)])
        self.assertEqual(by_term['大行']['para_keys'], [('P', 4), ('P', 5), ('P', 6)])

    def test_empty_or_unparseable_table_exits_2(self):
        script = self._write('s.md', 'P01 测试正文。\n')
        empty_tbl = self._write('empty.md', '# 无效文档\n这里没有读音表。\n')
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(empty_tbl),
            '--no-pypinyin',
            '--strict',
        ])
        self.assertEqual(code, 2)
        self.assertIn('EMPTY_OR_UNPARSEABLE_TABLE', err)

    def test_ghost_wrong_missing_and_single_char_exemption(self):
        script = self._write(
            'story.md',
            'P01 他走得很快。\n'
            'P02 大家干得漂亮。\n'
            'P03 这种做法冷血无情，而且跑得飞快。\n'
            'P04 众人得见真相，看得明白。\n'
            'P05 双方较量一番。\n'
            'P07 后来再也不得见他，说得清楚。\n'
            'P10 有人大行其道，甚至同样冷血。\n',
        )
        bad_table = self._write(
            'bad_table.md',
            '| 编号 | 词条 | 段号 |\n'
            '|---|---|---|\n'
            '| B09 | 就会(P13) | |\n'
            '| A11 | 大行 | P12 |\n'
            '| B10 | 冷血(xuè) | P03 |\n'
            '| B01 | 较量(liàng) | P05 |\n',
        )
        out_json = self.dir / 'bad_verify.json'
        code, _, _ = _run_main([
            '--script', str(script),
            '--verify-table', str(bad_table),
            '--no-pypinyin',
            '--strict',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 1)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        codes = {v['code'] for v in rep['gate_violations']}
        self.assertIn('GHOST_TERM', codes)
        self.assertIn('WRONG_PARAGRAPH', codes)
        self.assertIn('MISSING_PARAGRAPH', codes)
        self.assertIn('UNCOVERED_MULTI_READING', codes)

        # 修正后：单字“得(dé)”只列 P04/P07，绝不误报 P01/P02/P03/P07 普通轻声“得”为漏段
        good_table = self._write(
            'good_table.md',
            f'<!-- script_sha256: {rep["script_sha256"]} -->\n'
            '| 编号 | 词条 | 段号 |\n'
            '|---|---|---|\n'
            '| A01 | 得(dé) | P4/P7 |\n'
            '| A02 | 大行 | P10 |\n'
            '| B10 | 冷血(xuè) | P03/P10 |\n'
            '| B01 | 较量(liàng) | P05 |\n',
        )
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(good_table),
            '--no-pypinyin',
            '--strict',
        ])
        self.assertEqual(code, 0, err)

    def test_stale_script_hash_three_sources(self):
        script = self._write('v1.md', 'P01 原始正文第一段。\n')
        v1_json = self.dir / 'v1.json'
        v1_md = self.dir / 'v1_cand.md'
        code, _, err = _run_main(['--script', str(script), '--no-pypinyin', '--json', str(v1_json), '--md', str(v1_md)])
        self.assertEqual(code, 0, err)
        v1_sha = json.loads(v1_json.read_text(encoding='utf-8'))['script_sha256']
        self.assertIn(f'<!-- script_sha256: {v1_sha} -->', v1_md.read_text(encoding='utf-8'))

        # 匹配前缀 PASS
        code, _, err = _run_main([
            '--script', str(script),
            '--no-pypinyin',
            '--prev-json', str(v1_json),
            '--expect-script-sha', v1_sha[:12],
            '--fail-on', 'STALE_SCRIPT_HASH',
        ])
        self.assertEqual(code, 0, err)

        # 改 1 字后触发 STALE_SCRIPT_HASH
        script.write_text('P01 原始正文第贰段。\n', encoding='utf-8')
        stale_table = self._write(
            'stale_tbl.md',
            f'稿件指纹：{v1_sha[:12]}\n'
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 原始 | P01 |\n',
        )
        out_json = self.dir / 'stale_out.json'
        code, _, _ = _run_main([
            '--script', str(script),
            '--verify-table', str(stale_table),
            '--prev-json', str(v1_json),
            '--expect-script-sha', v1_sha[:12],
            '--no-pypinyin',
            '--fail-on', 'STALE_SCRIPT_HASH',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 1)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        stale_items = {v['item'] for v in rep['gate_violations'] if v['code'] == 'STALE_SCRIPT_HASH'}
        self.assertEqual(stale_items, {'expect_script_sha', 'prev_json', 'verify_table'})

    def test_erhua_span_dedup_repeated_hits_in_same_paragraph(self):
        script = self._write('erhua.md', 'P01 每对都要核对，再对一次；一点不差，再加一点。\n')
        scan = script_reading.scan_script(
            script_reading.extract_paragraphs(script.read_text(encoding='utf-8')),
            use_pypinyin=False,
        )
        combo_hits = [e for e in scan['erhua'] if e['kind'] == '组合（易顺口儿化）']
        single_dui = [e for e in scan['erhua'] if e['kind'] == '口语儿化字' and e['hit'] == '对']
        # “每对” 1 次，“一点” 2 次 -> 共 3 处组合
        self.assertEqual(len(combo_hits), 3)
        # “核对”和“再对”里的两个“对”均不在“每对”span内，应精确命中 2 次
        self.assertEqual(len(single_dui), 2)

    def test_plain_text_line_fallback_L_numbers(self):
        script = self._write('plain.txt', '第一行有冷血场面。\n第二行同样冷血。\n')
        table = self._write(
            'plain_tbl.md',
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 冷血 | L1/L2 |\n',
        )
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(table),
            '--no-pypinyin',
            '--strict',
        ])
        self.assertEqual(code, 0, err)

    def test_subprocess_fail_closed_when_pypinyin_absent(self):
        script = self._write('bare.md', 'P01 测试缺少依赖时失败闭环。\n')
        runner = (
            'import sys; '
            f'sys.path.insert(0, {str(QA_DIR)!r}); '
            'sys.modules["pypinyin"] = None; '
            'import script_reading; '
            f'sys.exit(script_reading.main(["--script", {str(script)!r}]))'
        )
        res = subprocess.run(
            [sys.executable, '-c', runner],
            capture_output=True,
            text=True,
            encoding='utf-8',
            check=False,
        )
        self.assertEqual(res.returncode, 2)
        self.assertIn('MISSING_PYPINYIN', res.stderr)


@unittest.skipUnless(HAS_PYPINYIN, 'pypinyin required for real pronunciation integration tests')
class ScriptReadingPypinyinIntegrationTests(unittest.TestCase):
    """Real pypinyin integration tests (0 skips under pron_python)."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)

    def _write(self, name, content):
        p = self.dir / name
        p.write_text(content, encoding='utf-8')
        return p

    def test_d77_r1_punctuation_and_latin_alignment_never_clears_readings(self):
        script = self._write(
            'r1.md',
            'P01 他说：“救不了。”结束了。\n'
            'P02 发射了NASA，大行其道，银行。\n'
            'P03 ——2026年，O型血和〔得｜DE2〕一起出现。\n',
        )
        out_json = self.dir / 'r1.json'
        code, _, err = _run_main(['--script', str(script), '--json', str(out_json)])
        self.assertEqual(code, 0, err)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        self.assertFalse(rep['pypinyin_skipped'])
        multi_map = {x['char']: x for x in rep['same_script_multi_reading']}
        self.assertIn('了', multi_map)
        self.assertEqual(set(multi_map['了']['readings']), {'liao3', 'le5'})
        self.assertIn('行', multi_map)
        self.assertEqual(set(multi_map['行']['readings']), {'xing2', 'hang2'})
        leak_tokens = {x['token'] for x in rep['non_zh_leaks']}
        self.assertEqual(leak_tokens, {'NASA', 'O'})

    def test_p2_2_tie_both_readings_required_for_non_common_multi_reading(self):
        script = self._write(
            'tie.md',
            'P01 这家公司倒闭了。\n'
            'P02 反倒是件好事。\n',
        )
        # 仅覆盖 P01 倒闭，漏覆盖 P02 反倒（1:1 平票）-> 必须拦截
        partial_table = self._write(
            'partial.md',
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 倒闭 | P01 |\n',
        )
        out_json = self.dir / 'tie_partial.json'
        code, _, _ = _run_main([
            '--script', str(script),
            '--verify-table', str(partial_table),
            '--strict',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 1)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        uncovered = rep['table_verification']['uncovered_multi_reading']
        self.assertTrue(any(u['char'] == '倒' and u['p'] == 'P02' for u in uncovered))

        # 覆盖两处后 PASS
        full_table = self._write(
            'full.md',
            f'<!-- script_sha256: {rep["script_sha256"]} -->\n'
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 倒闭 | P01 |\n'
            '| 反倒 | P02 |\n',
        )
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(full_table),
            '--strict',
        ])
        self.assertEqual(code, 0, err)

    def test_de_construction_plus_other_with_real_pypinyin(self):
        script = self._write(
            'de_case.md',
            'P04 众人得见此物。\n'
            'P05 他走得很快，干得漂亮，跑得飞快，写得清楚，说得明白。\n'
            'P07 后来再也不得见。\n',
        )
        # 漏掉 P04/P07 -> 拦截
        miss_table = self._write(
            'miss.md',
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 众人 | P04 |\n',
        )
        out_json = self.dir / 'de_miss.json'
        code, _, _ = _run_main([
            '--script', str(script),
            '--verify-table', str(miss_table),
            '--strict',
            '--json', str(out_json),
        ])
        self.assertEqual(code, 1)
        rep = json.loads(out_json.read_text(encoding='utf-8'))
        uncovered_de = {u['p'] for u in rep['table_verification']['uncovered_multi_reading'] if u['char'] == '得'}
        self.assertEqual(uncovered_de, {'P04', 'P07'})

        # 补上得(dé) P04/P07 后 PASS（P05 五处普通轻声得不误报）
        ok_table = self._write(
            'ok.md',
            f'<!-- script_sha256: {rep["script_sha256"]} -->\n'
            '| 词条 | 段落 |\n'
            '|---|---|\n'
            '| 得(dé) | P04/P07 |\n',
        )
        code, _, err = _run_main([
            '--script', str(script),
            '--verify-table', str(ok_table),
            '--strict',
        ])
        self.assertEqual(code, 0, err)

    def test_end_to_end_all_six_gates_dirty_fail_then_clean_pass(self):
        dirty_script = self._write(
            'dirty.md',
            'P01 他说：“救不了。”结束了。\n'
            'P02 现场出现O型血和NASA器材，大家走了，又散了，也累了。\n'
            'P03 对手冷血无情，横行乡里。\n'
            'P04 众人得见内幕，后来再也不得见，他们走得快、干得稳、跑得远。\n'
            'P05 双方较量之后，公司倒闭，反倒是件好事。\n'
            'P10 调查报告披露真相，有人大行其道，依然冷血，进了银行。\n',
        )
        bad_table = self._write(
            'bad_table.md',
            '<!-- script_sha256: 0000000000000000 -->\n'
            '| 编号 | 词条 | 段落 |\n'
            '|---|---|---|\n'
            '| B09 | 就会(P13) | |\n'
            '| A11 | 大行 | P12 |\n'
            '| B10 | 冷血(xuè) | P03 |\n',
        )
        dirty_json = self.dir / 'dirty.json'
        code, _, _ = _run_main([
            '--script', str(dirty_script),
            '--verify-table', str(bad_table),
            '--strict',
            '--json', str(dirty_json),
        ])
        self.assertEqual(code, 1)
        dirty_rep = json.loads(dirty_json.read_text(encoding='utf-8'))
        self.assertFalse(dirty_rep['gate_passed'])
        hit_codes = {v['code'] for v in dirty_rep['gate_violations']}
        self.assertEqual(hit_codes, set(script_reading.ALL_GATE_CODES))

        # 修订为净稿 + 净表 -> exit 0 & gate_passed=True
        clean_script = self._write(
            'clean.md',
            'P01 @{hook}他说：“救不了。”||结束了。@{/hook}\n'
            'P02 现场出现〔O型｜欧型〕血和〔NASA｜纳萨〕器材，大家走了，又散了，也累了。\n'
            'P03 对手冷血无情，横行乡里。\n'
            'P04 众人〔得｜DE2〕见内幕，后来再也不得见，他们走得快、干得稳、跑得远。\n'
            'P05 双方较量之后，公司倒闭，反倒是件好事。\n'
            'P10 调查报告披露真相，有人大行其道，依然冷血，进了银行。\n',
        )
        clean_sha = script_reading.compute_script_sha256(
            script_reading.extract_paragraphs(clean_script.read_text(encoding='utf-8'))
        )
        good_table = self._write(
            'good_table.md',
            f'<!-- script_sha256: {clean_sha} -->\n'
            '| 编号 | 词条 | 段落 |\n'
            '|---|---|---|\n'
            '| A01 | 救不了 | P01 |\n'
            '| A02 | 欧型血 | P02 |\n'
            '| A03 | 冷血(xuè) | P03/P10 |\n'
            '| A04 | 横行 | P03 |\n'
            '| A05 | 得(dé) | P04 |\n'
            '| A06 | 较量(liàng) | P05 |\n'
            '| A07 | 倒闭 / 反倒 | P05 |\n'
            '| A08 | 披露 | P10 |\n'
            '| A09 | 大行其道 / 银行 | P10 |\n',
        )
        clean_json = self.dir / 'clean.json'
        code, _, err = _run_main([
            '--script', str(clean_script),
            '--verify-table', str(good_table),
            '--strict',
            '--json', str(clean_json),
        ])
        self.assertEqual(code, 0, err)
        clean_rep = json.loads(clean_json.read_text(encoding='utf-8'))
        self.assertTrue(clean_rep['gate_passed'])
        self.assertEqual(clean_rep['gate_violations'], [])


if __name__ == '__main__':
    unittest.main()
