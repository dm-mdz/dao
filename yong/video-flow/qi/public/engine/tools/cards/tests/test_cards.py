"""Behaviour of cards.py on small synthetic libraries."""
import datetime as dt
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

import importlib.util

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location('cards_tool', HERE.parent / 'cards.py')
cards = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(cards)

EVIDENCE = '\n## 证据记录\n\n| 日期 | 期次 | 信号 | 说明 |\n|---|---|---|---|\n'


def card(id, layer, supports='', uses='', status='可用', checked='2026-10-01', rows=(), extra=''):
    head = ['---', f'id: {id}', f'layer: {layer}', f'title: {id} 标题', 'version: 1',
            f'status: {status}', f'checked: {checked}', f'use_when: 测试 {id}']
    if supports is not None:
        head.append(f'supports: [{supports}]')
    if uses:
        head.append(f'uses: [{uses}]')
    head.append('---')
    body = '\n'.join(head) + f'\n# {id}\n{extra}\n' + EVIDENCE
    body += ''.join(f'| {d} | {e} | {s} | {n} |\n' for d, e, s, n in rows)
    return body


class CardsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.rules = cards.load_rules()

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text):
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')

    def base(self):
        self.write('dao/public/cards/dao-0.md', card('dao-0', '道', supports=None))
        self.write('dao/public/cards/dao-1.md', card('dao-1', '道', 'dao-0'))
        self.write('fa/public/flow.md', card('fa-flow', '法', 'dao-1', uses='shu-a'))
        self.write('fa/public/README.md', '# 法层入口\n')
        self.write('fa/public/old-flow.md', '# 还没加卡头的流程\n')

    def lib(self):
        return cards.Library(self.root, self.rules)

    def test_valid_library_has_no_errors_and_counts_dependents(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', uses='qi/x.py'))
        self.write('qi/x.py', '')
        lib = self.lib()
        errors, warnings = lib.check()
        self.assertEqual(errors, [])
        self.assertEqual(lib.dependents['dao-1'], {'fa-flow'})
        self.assertEqual(lib.dependents['shu-a'], {'fa-flow'})
        self.assertIn('fa/public/old-flow.md', lib.unconverted)
        self.assertNotIn('fa/public/README.md', lib.unconverted)   # entry pages are skipped
        self.assertFalse(any('dao-1' in w and '没有任何卡支撑' in w for w in warnings))

    def test_objective_errors_are_reported(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-missing', uses='qi/none.py'))
        self.write('shu/public/cards/b.md', card('shu-a', '术', 'fa-flow'))
        self.write('shu/public/cards/c.md', card('qi-wrong', '术', 'fa-flow', status='很好'))
        self.write('shu/public/cards/d.md', card('shu-d', '术', None))
        errors, _ = self.lib().check()
        text = '\n'.join(errors)
        for expected in ('不存在的卡 fa-missing', '文件不存在 qi/none.py', '重复', '应以 shu- 开头',
                         '未知的状态 很好', '缺少 supports'):
            self.assertIn(expected, text)

    def test_unterminated_front_matter_is_an_error(self):
        self.write('fa/public/x.md', '---\nid: fa-x\n')
        errors, _ = self.lib().check()
        self.assertTrue(any('结束的 ---' in e for e in errors))

    def test_direction_and_dead_principle_are_warnings_only(self):
        self.base()
        self.write('dao/public/cards/dao-2.md', card('dao-2', '道', 'dao-0'))
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'qi-t', uses='dao-1'))
        self.write('qi/public/tool-cards/t.md', card('qi-t', '器', 'fa-flow'))
        errors, warnings = self.lib().check()
        self.assertEqual(errors, [])
        text = '\n'.join(warnings)
        self.assertIn('dao-2 没有任何卡支撑', text)
        self.assertIn('supports 指向了下层卡 qi-t', text)
        self.assertIn('uses 指向了上层卡 dao-1', text)

    def test_health_counts_only_evidence_after_last_review(self):
        self.base()
        rows = [('2026-09-20', '一', '−', '旧问题，已处理'), ('2026-10-05', '二', '−', '新'),
                ('2026-10-06', '二', '张力', '违背'), ('2026-10-07', '三', '+', '好'), ('2026-10-08', '三', '用', '')]
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', rows=rows))
        lib = self.lib()
        a = lib.by_id['shu-a']
        fresh = lib.health(a, since=a.checked)
        self.assertEqual((fresh['negative'], fresh['tension'], fresh['positive'], fresh['uses']), (1, 1, 1, 3))
        self.assertEqual(lib.health(a)['negative'], 2)
        self.assertEqual(lib.health(a)['last'], '2026-10-08')

    def test_review_threshold_depends_on_dependents(self):
        self.base()
        rows = [('2026-10-05', '二', '−', ''), ('2026-10-06', '三', '−', '')]
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', rows=rows))
        self.write('fa/public/flow.md', card('fa-flow', '法', 'dao-1', uses='shu-a', rows=rows))
        for i in range(4):
            self.write(f'shu/public/cards/u{i}.md', card(f'shu-u{i}', '术', 'fa-flow'))
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertTrue(any(i.startswith('复核 shu-a') for i in items))      # 1 dependent: 2 negatives enough
        self.assertFalse(any(i.startswith('复核 fa-flow') for i in items))   # 4 dependents: needs 3

    def test_severe_triggers_at_once_and_upstream_change_asks_for_review(self):
        self.base()
        change = '\n## 变更记录\n\n| 版本 | 日期 | 改了什么 | 依据 |\n|---|---|---|---|\n| 2 | 2026-10-09 | 改原则 | 测试 |\n'
        self.write('dao/public/cards/dao-1.md', card('dao-1', '道', 'dao-0', checked='2026-10-09', extra=change))
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', rows=[('2026-10-05', '二', '严重', '整片')]))
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertTrue(items[0].startswith('修订 shu-a'))
        self.assertTrue(any(i.startswith('上层已改 dao-1') and 'fa-flow' in i for i in items))

    def test_stale_cards_and_tool_gaps_are_proposed(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', checked='2026-01-01'))
        self.write('qi/public/reference/TOOL-GAPS.md',
                   '# 缺口\n\n## 记录\n\n| 日期 | 期次 | 能力卡 | 操作 | 当时用的入口 | 耗时 | 次数 | 状态 |\n'
                   '|---|---|---|---|---|---|---|---|\n| 2026-10 | 一 | x | 拼时间线 | 插件 | 30 分 | 2 | 待建：生成器 |\n'
                   '| 2026-10 | 一 | x | 套 LUT | 插件 | — | 已知限制 | 待建 |\n')
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertTrue(any(i.startswith('待复核 shu-a') for i in items))
        self.assertTrue(any('拼时间线 已出现 2 次' in i for i in items))
        self.assertFalse(any('套 LUT' in i for i in items))

    def test_report_limits_items_and_cli_exit_codes(self):
        self.base()
        for i in range(7):
            self.write(f'dao/public/cards/dao-x{i}.md', card(f'dao-x{i}', '道', 'dao-0'))
        out = io.StringIO()
        with redirect_stdout(out):
            code = cards.main(['--root', str(self.root), 'report', '--max', '3', '--today', '2026-10-11'])
        self.assertEqual(code, 0)
        self.assertIn('（3 / 7）', out.getvalue())
        self.assertIn('其余 4 条', out.getvalue())
        self.write('fa/public/bad.md', card('fa-bad', '法', 'dao-nope'))
        with redirect_stdout(io.StringIO()):
            self.assertEqual(cards.main(['--root', str(self.root), 'check']), 1)

    def test_index_and_trace(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow'))
        out = io.StringIO()
        with redirect_stdout(out):
            cards.main(['--root', str(self.root), 'index', '--json'])
        rows = json.loads(out.getvalue())
        self.assertEqual([r['id'] for r in rows], ['dao-0', 'dao-1', 'fa-flow', 'shu-a'])
        out = io.StringIO()
        with redirect_stdout(out):
            cards.main(['--root', str(self.root), 'trace', 'fa-flow'])
        text = out.getvalue()
        self.assertIn('↑ dao-1', text)
        self.assertIn('↓ shu-a', text)

    def test_parse_values(self):
        fields, body, error = cards.split_front_matter('---\nid: x\nversion: 2\nsupports: [a, "b"]\nweighted: true\n---\n# t')
        self.assertIsNone(error)
        self.assertEqual(fields, {'id': 'x', 'version': 2, 'supports': ['a', 'b'], 'weighted': True})
        self.assertEqual(body.strip(), '# t')


    def test_bom_crlf_and_quoted_lists(self):
        self.write('fa/public/x.md', '\ufeff---\r\nid: fa-x\r\nsupports: ["dao-0", "a, b"]\r\n---\r\n# x\r\n')
        lib = self.lib()
        self.assertEqual(lib.by_id['fa-x'].supports, ['dao-0', 'a, b'])

    def test_dates_undated_and_month_only(self):
        self.base()
        rows = [('', '一', '严重', '没写日期'), ('2026-10', '二', '−', '只写到月'), ('2026-10', '二', '−', '只写到月')]
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', checked='2026-10-05', rows=rows))
        lib = self.lib()
        _, warnings = lib.check()
        self.assertTrue(any('没写日期' in w for w in warnings))
        fresh = lib.health(lib.by_id['shu-a'], since='2026-10-05')
        self.assertEqual((fresh['severe'], fresh['negative']), (0, 2))   # month-only counts as month end
        self.assertEqual(lib.health(lib.by_id['shu-a'])['severe'], 1)

    def test_change_log_not_review_date_drives_upstream_prompts(self):
        self.base()
        log = '\n## 变更记录\n\n| 版本 | 日期 | 改了什么 | 依据 |\n|---|---|---|---|\n| 1 | {d} | x | y |\n'
        # Re-reviewed on 10-09 without a new change-log row: no cascade.
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', checked='2026-10-09') + log.format(d='2026-09-01'))
        self.write('shi/public/style-versions/s.md', card('shi-s', '势', 'dao-0', uses='shu-a'))
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertFalse(any(i.startswith('上层已改 shu-a') for i in items))
        # A real change on 10-09 prompts the style card that only *uses* it.
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', checked='2026-10-09') + log.format(d='2026-10-09'))
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertTrue(any(i.startswith('上层已改 shu-a') and 'shi-s' in i for i in items))

    def test_path_references_resolve_to_cards_and_retired_cards_do_not_count(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa/public/flow.md#某节'))
        self.write('shu/public/cards/b.md', card('shu-b', '术', 'fa-flow', status='退役'))
        lib = self.lib()
        self.assertEqual(lib.check()[0], [])
        self.assertEqual(lib.dependents['fa-flow'], {'shu-a'})

    def test_trial_expiry_and_retired_style(self):
        self.base()
        self.write('fa/public/flow.md', card('fa-flow', '法', 'dao-1', status='试行', rows=[('2026-10-08', '二', '用', '')]))
        self.write('shi/public/style-versions/old.md', card('shi-old', '势', 'dao-0', status='退役'))
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow').replace('use_when:', 'scope: 风格:old\nuse_when:'))
        items = self.lib().proposals(dt.date(2026, 10, 11))
        self.assertTrue(any(i.startswith('试行期满 fa-flow') for i in items))
        self.assertTrue(any(i.startswith('待复核 shu-a') and 'shi-old' in i for i in items))

    def test_evidence_table_stops_at_blank_line(self):
        body = '## 证据记录\n\n| 日期 | 信号 | 说明 |\n|---|---|---|\n| 2026-10-01 | + | a \\| b |\n\n| 其他 | 表 |\n|---|---|\n| x | y |\n'
        rows = cards.table_after_heading(body, '证据记录')
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]['说明'], 'a | b')

    def test_runs_when_stdout_is_gbk(self):
        import os, subprocess
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow', rows=[('2026-10-05', '二', '−', '')]))
        env = dict(os.environ, PYTHONIOENCODING='gbk')
        result = subprocess.run([sys.executable, str(HERE.parent / 'cards.py'), '--root', str(self.root), 'index'],
                                capture_output=True, env=env)
        self.assertEqual(result.returncode, 0, result.stderr.decode('utf-8', 'replace'))
        self.assertIn('−'.encode('utf-8'), result.stdout)


    def test_review_without_change_log_does_not_ask_dependents(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow'))
        self.write('fa/public/flow.md', card('fa-flow', '法', 'dao-1', uses='shu-a', checked='2026-10-12'))
        self.assertFalse(any(i.startswith('上层已改') for i in self.lib().proposals(dt.date(2026, 10, 12))))

    def test_external_library_references_are_not_errors(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow'))
        self.write('shi/public/style-versions/s.md', card('shi-s', '势', 'fa-flow', uses='lib:meme-cheems, lib-typo'))
        errors, _ = self.lib().check()
        self.assertEqual(errors, ['shi/public/style-versions/s.md: 引用了不存在的卡 lib-typo'])

    def test_repeat_counts_rounds_not_comments(self):
        self.base()
        extra = 'problem_types: [转场]'
        def pc(id, rows):
            text = card(id, '术', 'fa-flow', rows=rows)
            return text.replace('use_when:', extra + '\nuse_when:', 1)
        today = dt.date(2026, 10, 16)
        # one comment logged on two cards in the same round counts once
        self.write('shu/public/cards/a.md', pc('shu-a', [('2026-10-14', '期 R4', '−', '原话')]))
        self.write('shu/public/cards/b.md', pc('shu-b', [('2026-10-14', '期 R4', '−', '原话')]))
        items = ' '.join(self.lib().proposals(today))
        self.assertNotIn('链路排查', items)
        # a later round on the same spot counts again
        self.write('shu/public/cards/b.md', pc('shu-b', [('2026-10-14', '期 R4', '−', '原话'), ('2026-10-15', '期 R5', '−', '补充')]))
        self.assertIn('链路排查', ' '.join(self.lib().proposals(today)))
        self.write('shu/public/cards/a.md', pc('shu-a', [('2026-10-14', '期 R4', '−', '原话'), ('2026-10-16', '期 样片', '−', '又一轮')]))
        self.assertIn('换办法', ' '.join(self.lib().proposals(today)))

    def test_split_gate_and_deviation(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow'))
        for k in 'bcd':
            self.write(f'shu/public/cards/{k}.md', card(f'shu-{k}', '术', 'fa-flow').replace('use_when:', 'derived_from: [shu-a]\nuse_when:', 1))
        self.write('shu/public/cards/e.md', card('shu-e', '术', 'fa-flow', rows=[
            ('2026-10-15', '期 R1', '偏差', '〔偏差:代理数字〕感受翻成数字'),
            ('2026-10-16', '期 R2', '偏差', '〔偏差:代理数字〕又一次')]))
        items = ' '.join(self.lib().proposals(dt.date(2026, 10, 16)))
        self.assertIn('分裂排查：shu-a 已衍生出 3 张', items)
        self.assertIn('理解偏差：「代理数字」', items)

    def test_style_version_using_other_style_card_is_hinted(self):
        self.base()
        self.write('shu/public/cards/a.md', card('shu-a', '术', 'fa-flow').replace('use_when:', 'scope: 风格:sf-x-v1\nuse_when:', 1))
        self.write('shi/public/style-versions/sf-x-v1.md', card('shi-sf-x-v1', '势', 'dao-0', status='退役'))
        self.write('shi/public/style-versions/sf-x-v2.md', card('shi-sf-x-v2', '势', 'dao-0', uses='shu-a'))
        _, warnings = self.lib().check()
        self.assertTrue(any('属于另一个风格版本' in w for w in warnings))


LIBRARY_RULES = {
    'card_globs': ['通用/*/*/card.md'], 'skip_names': [], 'skip_paths': [],
    'layers': {'梗': {'prefix': 'meme-'}, '音效': {'prefix': 'sfx-'}},
    'root_ids': [], 'require_supports': False, 'evidence_heading': '使用记录',
    'file_fields': ['files'],
    'required': ['id', 'layer', 'title', 'version', 'status', 'checked', 'use_when'],
    'statuses': ['收录', '可用', '存疑', '退役'],
    'signals': {'用': 'used', '+': 'positive', '−': 'negative'},
    'review_thresholds': [{'max_dependents': None, 'negative': 3, 'pressure': 3, 'min_episodes': 1}],
    'review_route': {}, 'overuse': {'梗': {'window_days': 60, 'max_uses': 2}},
}


def meme(id, files='', rows=()):
    head = ['---', f'id: {id}', 'layer: 梗', f'title: {id} 名', 'aliases: [狗头, 神烦狗]', 'version: 1',
            'status: 可用', 'checked: 2026-10-01', 'use_when: 装傻 反差']
    if files:
        head.append(f'files: [{files}]')
    body = '\n'.join(head) + '\n---\n# 卡\n\n## 使用记录\n\n| 日期 | 期次 | 信号 | 说明 |\n|---|---|---|---|\n'
    return body + ''.join(f'| {d} | {e} | {s} | |\n' for d, e, s in rows)



class LibraryModeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / 'card-rules.json').write_text(json.dumps(LIBRARY_RULES, ensure_ascii=False), encoding='utf-8')

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text):
        path = self.root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding='utf-8')

    def lib(self):
        return cards.Library(self.root, cards.load_rules(root=self.root))

    def test_root_rules_no_supports_and_media_files_checked(self):
        self.write('通用/梗/meme-a/card.md', meme('meme-a', files='素材/原片.mp4, 素材/缺.mp3'))
        self.write('通用/梗/meme-a/素材/原片.mp4', 'x')
        errors, warnings = self.lib().check()
        self.assertEqual(errors, ['通用/梗/meme-a/card.md: files 里的文件不存在 素材/缺.mp3'])
        self.assertFalse(any('使用记录' in w for w in warnings))

    def test_overuse_is_advice_not_retirement(self):
        rows = [('2026-09-01', '一', '用'), ('2026-09-20', '二', '用'), ('2026-10-05', '三', '+')]
        self.write('通用/梗/meme-a/card.md', meme('meme-a', rows=rows))
        self.write('通用/梗/meme-b/card.md', meme('meme-b', rows=rows[:2]))
        items = self.lib().proposals(dt.date(2026, 10, 12))
        self.assertEqual(len([i for i in items if i.startswith('用得太密')]), 1)
        self.assertIn('meme-a', items[0])
        self.assertEqual(self.lib().proposals(dt.date(2027, 3, 1)), [])

    def test_index_search_matches_aliases_and_use_when(self):
        self.write('通用/梗/meme-a/card.md', meme('meme-a'))
        out = io.StringIO()
        with redirect_stdout(out):
            cards.main(['--root', str(self.root), 'index', '--q', '神烦狗 反差', '--json'])
        self.assertEqual([r['id'] for r in json.loads(out.getvalue())], ['meme-a'])
        out = io.StringIO()
        with redirect_stdout(out):
            cards.main(['--root', str(self.root), 'index', '--q', '没有这个', '--json'])
        self.assertEqual(json.loads(out.getvalue()), [])


if __name__ == '__main__':
    unittest.main()
