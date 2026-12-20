"""Five-layer card checks, index, trace and wrap-up report.

Cards are Markdown files whose first lines are a small front matter block
(see dao/public/card-standard.md). Rules live in rules.json next to this file,
so thresholds and vocabularies change without touching code.

Only objective format errors are errors (exit code 1 for ``check``); everything
else is advice for the AI and the user to judge.

The same tool serves card sets outside this repository (for example the asset
library): pass ``--root`` and, if that root holds ``card-rules.json``, those
rules are used unless ``--rules`` says otherwise.
"""
import argparse
import csv
import datetime as dt
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_ROOT = HERE.parents[4]
PATHLIKE = re.compile(r'[/\\]|\.(md|py|json|js|ts|tsx)(#.*)?$')
CELL_SPLIT = re.compile(r'(?<!\\)\|')


# ---------------------------------------------------------------- parsing

def unquote(text):
    text = text.strip()
    if len(text) >= 2 and text[0] == text[-1] and text[0] in '"\'':
        return text[1:-1]
    return text


def parse_value(raw):
    raw = raw.strip()
    if raw.startswith('[') and raw.endswith(']'):
        inner = raw[1:-1].strip()
        if not inner:
            return []
        items = next(csv.reader([inner], skipinitialspace=True, quotechar='"'))
        return [unquote(x) for x in items if x.strip()]
    value = unquote(raw)
    if re.fullmatch(r'-?\d+', value):
        return int(value)
    if value in ('true', 'false'):
        return value == 'true'
    return value


def split_front_matter(text):
    """Return (fields, body, error). fields is None when there is no front matter."""
    text = text.lstrip('﻿')
    lines = text.splitlines()
    if not lines or lines[0].strip() != '---':
        return None, text, None
    fields = {}
    for index, line in enumerate(lines[1:], start=1):
        if line.strip() == '---':
            return fields, '\n'.join(lines[index + 1:]), None
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        key, sep, value = line.partition(':')
        if not sep or not key.strip():
            return fields, '', f'卡头第 {index + 1} 行不是 “字段: 值”'
        fields[key.strip()] = parse_value(value)
    return fields, '', '卡头缺少结束的 ---'


def table_after_heading(body, heading_pattern):
    """Rows (list of dicts) of the first Markdown table after a matching heading.

    Returns None when the heading is missing. The table ends at the first blank
    line or non-table line after it starts, or at the next heading.
    """
    lines = body.splitlines()
    for start, line in enumerate(lines):
        if re.match(r'^#{2,4}\s*' + heading_pattern, line.strip()):
            break
    else:
        return None
    header, rows = None, []
    for line in lines[start + 1:]:
        stripped = line.strip()
        if stripped.startswith('#'):
            break
        if not stripped.startswith('|'):
            if header is not None:
                break
            continue
        cells = [c.strip().replace('\\|', '|') for c in CELL_SPLIT.split(stripped.strip('|'))]
        if header is None:
            header = cells
        elif all(re.fullmatch(r':?-{2,}:?', c) for c in cells if c):
            continue
        else:
            rows.append(dict(zip(header, cells)))
    return rows if header is not None else []


def column(row, *names):
    for key, value in row.items():
        if any(name in key for name in names):
            return value
    return ''


def norm_date(text):
    """'YYYY-MM-DD' stays; 'YYYY-MM' counts as the end of that month; anything else is ''."""
    text = (text or '').strip()
    if re.fullmatch(r'\d{4}-\d{2}-\d{2}', text):
        try:
            dt.date.fromisoformat(text)
            return text
        except ValueError:
            return ''
    if re.fullmatch(r'\d{4}-(0[1-9]|1[0-2])', text):
        return text + '-31'
    return ''


def valid_date(text):
    return bool(re.fullmatch(r'\d{4}-\d{2}-\d{2}', text or '')) and bool(norm_date(text))


class Card:
    def __init__(self, path, rel, fields, body, evidence_heading='证据记录'):
        self.path, self.rel, self.fields, self.body = path, rel, fields, body
        self.id = str(fields.get('id', ''))
        self.layer = str(fields.get('layer', ''))
        self.status = str(fields.get('status', ''))
        self.checked = str(fields.get('checked', ''))
        self.scope = str(fields.get('scope', ''))
        self.derived_from = as_list(fields.get('derived_from'))
        self.supports = as_list(fields.get('supports'))
        self.uses = as_list(fields.get('uses'))
        self.evidence = table_after_heading(body, evidence_heading)
        changes = table_after_heading(body, '变更记录')
        dates = [norm_date(column(r, '日期')) for r in changes or []]
        dates = [d for d in dates if d]
        # Re-reviews move `checked`; only a 变更记录 row marks a substantive change.
        self.changed = max(dates) if dates else ''

    @property
    def retired(self):
        return self.status == '退役'


def as_list(value):
    if value is None or value == '':
        return []
    return [str(v) for v in value] if isinstance(value, list) else [str(value)]


# ---------------------------------------------------------------- loading

ROOT_RULES = 'card-rules.json'


def load_rules(path=None, root=None):
    """Rules from `path`; else `<root>/card-rules.json` if present; else rules.json beside this file."""
    if not path and root and (Path(root) / ROOT_RULES).is_file():
        path = Path(root) / ROOT_RULES
    path = Path(path) if path else HERE / 'rules.json'
    return json.loads(path.read_text(encoding='utf-8-sig'))


def load_cards(root, rules):
    cards, errors, unconverted = [], [], []
    seen = set()
    skip_paths = set(rules.get('skip_paths', []))
    for pattern in rules['card_globs']:
        for path in sorted(root.glob(pattern)):
            rel = path.relative_to(root).as_posix()
            if path in seen or path.name in rules.get('skip_names', []) or rel in skip_paths:
                continue
            seen.add(path)
            fields, body, error = split_front_matter(path.read_text(encoding='utf-8-sig'))
            if error:
                errors.append(f'{rel}: {error}')
                continue
            if fields is None:
                unconverted.append(rel)
                continue
            cards.append(Card(path, rel, fields, body, rules.get('evidence_heading', '证据记录')))
    return cards, errors, unconverted


class Library:
    def __init__(self, root, rules):
        self.root, self.rules = Path(root), rules
        self.cards, self.load_errors, self.unconverted = load_cards(self.root, rules)
        self.by_id, self.by_path = {}, {}
        for card in self.cards:
            self.by_id.setdefault(card.id, card)
            self.by_path.setdefault(card.rel, card.id)
        self.dependents = {card.id: set() for card in self.cards}
        for card in self.cards:
            if card.retired:
                continue
            for ref in card.supports + card.uses:
                target = self.resolve(ref)
                if target and target != card.id:
                    self.dependents[target].add(card.id)

    def resolve(self, ref):
        """Card id for a reference given as an id or as a card's file path; else None."""
        if ref in self.by_id:
            return ref
        return self.by_path.get(ref.split('#', 1)[0])

    def rank(self, layer):
        return self.rules['layers'].get(layer, {}).get('rank')

    def is_external(self, ref):
        """References into another card set (e.g. ``lib:meme-cheems``) are not resolved here."""
        return any(ref.startswith(p) for p in self.rules.get('external_prefixes', []))

    def is_path(self, ref):
        return bool(PATHLIKE.search(ref)) and ref not in self.by_id

    # ------------------------------------------------------------ checks

    def check(self):
        rules, errors, warnings = self.rules, list(self.load_errors), []
        ids = {}
        for card in self.cards:
            where = card.rel
            for field in rules['required']:
                if card.fields.get(field) in (None, ''):
                    errors.append(f'{where}: 缺少字段 {field}')
            if card.id:
                if card.id in ids:
                    errors.append(f'{where}: id {card.id} 与 {ids[card.id]} 重复')
                ids.setdefault(card.id, where)
            layer = rules['layers'].get(card.layer)
            if card.layer and layer is None:
                errors.append(f'{where}: 未知的层 {card.layer}')
            elif layer and card.id and not card.id.startswith(layer['prefix']):
                errors.append(f'{where}: {card.layer}层卡的 id 应以 {layer["prefix"]} 开头')
            if card.status and card.status not in rules['statuses']:
                errors.append(f'{where}: 未知的状态 {card.status}')
            version = card.fields.get('version')
            if version not in (None, '') and (not isinstance(version, int) or version < 1):
                errors.append(f'{where}: version 应为正整数')
            if card.checked and not valid_date(card.checked):
                errors.append(f'{where}: checked 应为 YYYY-MM-DD')
            if rules.get('require_supports', True) and not card.supports and card.id not in rules['root_ids']:
                errors.append(f'{where}: 缺少 supports（除根卡外每张卡都要说明支撑谁）')
            for ref in card.supports + card.uses:
                if self.resolve(ref) or self.is_external(ref):
                    continue
                if self.is_path(ref):
                    if not (self.root / ref.split('#', 1)[0]).exists():
                        errors.append(f'{where}: 引用的文件不存在 {ref}')
                else:
                    errors.append(f'{where}: 引用了不存在的卡 {ref}')
            for field in rules.get('file_fields', []):
                for name in as_list(card.fields.get(field)):
                    if not (card.path.parent / name).exists():
                        errors.append(f'{where}: {field} 里的文件不存在 {name}')
            for ref in card.derived_from:
                if not self.by_id.get(self.resolve(ref) or ''):
                    errors.append(f'{where}: derived_from 指向不存在的卡 {ref}')
            if card.layer == '势' and card.id.startswith('shi-sf-') and not card.retired:
                for ref in card.uses:
                    target = self.by_id.get(self.resolve(ref) or '')
                    if target and target.scope.startswith('风格:'):
                        own = target.scope.split(':', 1)[1].strip()
                        if 'shi-' + own != card.id:
                            warnings.append(f'{where}: 引用了属于另一个风格版本（{own}）的卡 {target.id}；'
                                            f'跨风格借用要先把核心提到通用卡，或注明“借用、待复核”')
            warnings.extend(self.direction_warnings(card))
            if card.evidence is None:
                warnings.append(f'{where}: 没有“{rules.get("evidence_heading", "证据记录")}”表')
            else:
                for row in card.evidence:
                    signal = column(row, '信号')
                    if not signal:
                        continue
                    if signal not in rules['signals']:
                        warnings.append(f'{where}: 证据里有未知信号 “{signal}”')
                    date = column(row, '日期')
                    if not date:
                        warnings.append(f'{where}: 有一条“{signal}”证据没写日期，统计时会被忽略')
                    elif not norm_date(date):
                        warnings.append(f'{where}: 证据日期格式不对 “{date}”（用 YYYY-MM-DD 或 YYYY-MM）')
            for ref in card.supports + card.uses:
                target = self.by_id.get(self.resolve(ref) or '')
                if target and target.retired and not card.retired:
                    warnings.append(f'{where}: 仍在引用已退役的 {target.id}')
        warnings.extend(self.dead_principles())
        warnings.extend(self.cycle_warnings())
        return errors, warnings

    def referenced_unconverted(self):
        """Documents in card scope (matched by card_globs) that cards reference but that have no header yet."""
        found, candidates = set(), set(self.unconverted)
        for card in self.cards:
            for ref in card.supports + card.uses:
                path = ref.split('#', 1)[0]
                if not self.resolve(ref) and path in candidates:
                    found.add(path)
        return sorted(found)

    def direction_warnings(self, card):
        own = self.rank(card.layer)
        if own is None:
            return []
        out = []
        for ref in card.supports:
            target = self.by_id.get(self.resolve(ref) or '')
            if target and self.rank(target.layer) is not None and self.rank(target.layer) > own:
                out.append(f'{card.rel}: supports 指向了下层卡 {target.id}（支撑关系应指向同层或上层）')
        if card.layer not in self.rules.get('free_uses_layers', []):
            for ref in card.uses:
                target = self.by_id.get(self.resolve(ref) or '')
                if target and self.rank(target.layer) is not None and self.rank(target.layer) < own:
                    out.append(f'{card.rel}: uses 指向了上层卡 {target.id}（调用关系应指向同层或下层）')
        return out

    def dead_principles(self):
        out = []
        for card in self.cards:
            if card.layer == '道' and not card.retired and card.id not in self.rules['root_ids'] \
                    and not self.dependents.get(card.id):
                out.append(f'{card.rel}: 道层原则 {card.id} 没有任何卡支撑它：可能是能力缺口，也可能脱离实际')
        return out

    def cycle_warnings(self):
        out, state = [], {}

        def visit(node, stack):
            state[node] = 1
            for ref in self.by_id[node].supports:
                target = self.resolve(ref)
                if not target:
                    continue
                if state.get(target) == 1:
                    out.append('supports 形成循环：' + ' → '.join(stack + [node, target]))
                elif target not in state:
                    visit(target, stack + [node])
            state[node] = 2

        for card_id in self.by_id:
            if card_id not in state:
                visit(card_id, [])
        return out

    # ------------------------------------------------------------ health

    def health(self, card, since=None):
        """Signal counts. With `since`, only evidence dated strictly after it counts."""
        signals = self.rules['signals']
        counts = {'used': 0, 'positive': 0, 'negative': 0, 'severe': 0, 'measure': 0,
                  'tension': 0, 'rejected': 0, 'deviation': 0}
        last, episodes = '', set()
        since = norm_date(since) if since else ''
        for row in card.evidence or []:
            kind = signals.get(column(row, '信号'))
            date = norm_date(column(row, '日期'))
            if not kind or (since and (not date or date <= since)):
                continue
            counts[kind] += 1
            if kind in ('used', 'positive', 'negative', 'severe', 'measure') and date > last:
                last = date
            if kind in ('negative', 'severe', 'tension', 'rejected'):
                episodes.add(column(row, '期次') or date)
        counts['uses'] = counts['used'] + counts['positive'] + counts['negative'] + counts['severe'] + counts['measure']
        counts['last'] = last
        counts['episodes'] = len(episodes)
        return counts

    def threshold(self, card):
        count = len(self.dependents.get(card.id, ()))
        for tier in self.rules['review_thresholds']:
            if tier['max_dependents'] is None or count <= tier['max_dependents']:
                return tier, count
        return self.rules['review_thresholds'][-1], count

    # ------------------------------------------------------------ report

    def label(self, card):
        deps = len(self.dependents.get(card.id, ()))
        return f'{card.id}（{card.layer}，依赖 {deps}）{card.fields.get("title", "")}'

    def proposals(self, today):
        items = []
        route = self.rules['review_route']
        trial_layers = self.rules.get('trial_layers', [])
        # 2026-10-16（用户决定）：计数不随改卡清零，按最近 N 天滚动统计
        window = self.rules.get('review_window_days')
        win_start = (today - dt.timedelta(days=window)).isoformat() if window else None
        for card in self.cards:
            if card.retired:
                continue
            fresh = self.health(card, since=win_start or card.checked or None)
            if card.status == '存疑':
                items.append((0, f'存疑 {self.label(card)}（近 {window or "全部"} 天：{health_text(fresh)}）：'
                                 f'请在 淘汰 / 收窄适用范围 / 修改 三项中选一，AI 须同时给出建议和理由。路线：{route.get(card.layer, "")}'))
                continue
            tier, _ = self.threshold(card)
            label = self.label(card)
            if fresh['severe']:
                items.append((0, f'修订 {label}：上次复核后出现 {fresh["severe"]} 条“严重”。路线：{route.get(card.layer, "")}'))
                continue
            pressure = fresh['tension'] + fresh['rejected']
            hit = fresh['negative'] >= tier['negative'] or pressure >= tier['pressure']
            if hit and fresh['episodes'] >= tier.get('min_episodes', 1):
                items.append((1, f'复核 {label}：近 {window or "全部"} 天负面 {fresh["negative"]}、张力 {fresh["tension"]}、'
                                 f'驳回 {fresh["rejected"]}。先归因（条件不符 / 执行不到位 / 卡本身错），'
                                 f'再定修改。路线：{route.get(card.layer, "")}'))
            elif card.status == '试行' and card.layer in trial_layers and \
                    fresh['uses'] + fresh['tension'] + fresh['rejected']:
                items.append((2, f'试行期满 {label}：试行后已有新证据（{health_text(fresh)}），'
                                 f'对照结果决定转为“可用”或继续修改'))
            if card.scope.startswith('风格:') and card.status not in ('待复核', '退役'):
                style = self.by_id.get('shi-' + card.scope.split(':', 1)[1].strip())
                if style and style.retired:
                    items.append((3, f'待复核 {label}：所属风格版本 {style.id} 已退役，改为只按问题检索借用'))
            fatigue = self.fatigue(card, today)
            if fatigue:
                items.append((3, fatigue))
            stale = self.rules.get('stale_days', {}).get(card.layer)
            if stale and valid_date(card.checked):
                limit = (today - dt.timedelta(days=stale)).isoformat()
                last = self.health(card)['last']
                if card.checked < limit and (not last or last < limit):
                    items.append((4, f'待复核 {label}：超过 {stale} 天没有使用记录，确认是否还需要'))
        # Upstream changes: one item per changed card, listing every dependent to review.
        for upstream in self.cards:
            if upstream.retired or not upstream.changed:
                continue
            stale_deps = sorted(d for d in self.dependents.get(upstream.id, ())
                                if self.by_id[d].checked and upstream.changed > self.by_id[d].checked)
            if stale_deps:
                items.append((2, f'上层已改 {upstream.id} {upstream.fields.get("title", "")}（{upstream.changed}）：'
                                 f'{len(stale_deps)} 张依赖它的卡要复核是否仍成立：{"、".join(stale_deps)}'))
        items.extend(self.repeat_problems(win_start))
        items.extend(self.split_gate())
        items.extend(self.deviation_items(win_start))
        for warning in self.dead_principles():
            items.append((3, warning))
        for gap in self.gap_proposals():
            items.append((3, gap))
        items.sort(key=lambda x: x[0])
        return [text for _, text in items]

    def split_gate(self):
        """分裂门禁（2026-10-16 用户决定）：卡越分越多时要排查原因，结论报给用户。

        触发任一条：① 一张卡衍生出 N 张以上在用卡（derived_from）；② 同一问题类型、同一适用范围下
        在用卡达到 N 张；③ 与上次保存的快照相比，在用卡净增超过 M 张。只要求排查，不禁止建卡。
        """
        rule = self.rules.get('split_gate')
        if not rule:
            return []
        out = []
        active = [c for c in self.cards if not c.retired]
        kids = {}
        for c in active:
            for ref in c.derived_from:
                rid = self.resolve(ref)
                if rid:
                    kids.setdefault(rid, []).append(c.id)
        for parent, ks in sorted(kids.items()):
            if len(ks) >= rule.get('descendants', 3):
                out.append((1, f'分裂排查：{parent} 已衍生出 {len(ks)} 张在用卡（{"、".join(sorted(ks))}）。'
                               f'逐次写分裂原因，判断合理（子问题不同 / 风格不同）还是不合理（同一问题打补丁、换名重复），'
                               f'给出合并或保留建议，交用户勾选'))
        groups = {}
        for c in active:
            raw = c.fields.get('problem_types') or ''
            types = raw if isinstance(raw, list) else [t.strip() for t in str(raw).strip('[]').split(',') if t.strip()]
            for t in types:
                groups.setdefault((t, c.scope or '未标'), []).append(c.id)
        for (t, scope), ids in sorted(groups.items()):
            if len(ids) >= rule.get('same_problem', 3):
                out.append((1, f'分裂排查：问题类型「{t}」在适用范围「{scope}」下有 {len(ids)} 张在用卡（{"、".join(sorted(ids))}）。'
                               f'确认各卡回答的是不同子问题，否则合并'))
        snap_path = self.root / rule.get('snapshot', 'qi/public/engine/tools/cards/snapshot.json')
        if snap_path.exists():
            try:
                snap = json.loads(snap_path.read_text(encoding='utf-8'))
                prev = int(snap.get('active', 0))
                growth = len(active) - prev
                if growth > rule.get('net_growth', 2):
                    out.append((1, f'分裂排查：在用卡从 {prev} 张（{snap.get("date", "上次")}）增加到 {len(active)} 张，净增 {growth}。'
                                   f'列出新增卡与同期退役/合并的卡，说明为什么只增不减'))
            except (ValueError, OSError):
                pass
        return out

    def save_snapshot(self, today):
        rule = self.rules.get('split_gate') or {}
        snap_path = self.root / rule.get('snapshot', 'qi/public/engine/tools/cards/snapshot.json')
        active = [c for c in self.cards if not c.retired]
        by_layer = {}
        for c in active:
            by_layer[c.layer] = by_layer.get(c.layer, 0) + 1
        snap_path.write_text(json.dumps({'date': today.isoformat(), 'active': len(active), 'by_layer': by_layer},
                                        ensure_ascii=False, indent=1), encoding='utf-8')
        return snap_path

    def deviation_items(self, since):
        """理解偏差（2026-10-16 用户决定）：证据里信号为“偏差”、说明里带〔偏差:类型〕的行，按类型统计；
        同一类型达到门槛，提议改方法（例如该类要求进卡前必须复述确认）。"""
        rule = self.rules.get('deviation')
        if not rule:
            return []
        signals = self.rules['signals']
        kinds = {}
        for card in self.cards:
            for row in card.evidence or []:
                if signals.get(column(row, '信号')) != 'deviation':
                    continue
                date = norm_date(column(row, '日期'))
                if since and (not date or date <= since):
                    continue
                m = re.search(r'〔偏差[:：]([^〕]+)〕', column(row, '说明') or '')
                kind = m.group(1).strip() if m else '未分类'
                kinds.setdefault(kind, []).append(f'{date} {card.id}')
        out = []
        for kind, hits in sorted(kinds.items()):
            if len(hits) >= rule.get('repeat', 2):
                out.append((1, f'理解偏差：「{kind}」近期出现 {len(hits)} 次（{"；".join(hits)}）。'
                               f'提议改方法：这类要求写进卡或风格版本前，先写复述（目标状态两侧边界、适用语境、谁来判断、测量是合格线还是只报警）交用户确认；'
                               f'见 fa-understanding-deviations'))
        return out

    def repeat_problems(self, since):
        """同一问题类型在不同评审轮次反复被否时，提示做链路排查或“换办法”（道-2）。

        2026-10-16 用户决定：按“轮次”计，不按“意见条数”计。
        - 一轮 = 同一天、同一期次（如“EP-003 R4”“EP-003 样片 v2”）；同一轮里多条意见、
          或同一条意见记在多张卡上，只算这一轮被否一次（不虚增）。
        - 不同轮次在同一问题上再被否，每轮都算：第一遍没改好、第二遍又没改好，正是要查的信号，
          补充意见放在后一轮也照样计数。
        - 达到 chain 轮：列出链路，要求逐道门（风格→来源→工具→本卡内容→执行与检查）排查；
          达到 negative 轮：换办法，不再在这些卡上调参数。
        """
        rule = self.rules.get('repeat_problem')
        if not rule:
            return []
        signals = self.rules['signals']
        groups = {}
        for card in self.cards:
            raw = card.fields.get('problem_types') or ''
            types = raw if isinstance(raw, list) else [t.strip() for t in str(raw).strip('[]').split(',') if t.strip()]
            for row in card.evidence or []:
                if signals.get(column(row, '信号')) not in ('negative', 'severe'):
                    continue
                date = norm_date(column(row, '日期'))
                if since and (not date or date <= since):
                    continue
                rnd = column(row, '期次') or column(row, '期次 / 风格') or ''
                rnd = rnd.strip()
                # 期次里写了轮次（R4、v1、样片…）就按轮次认，日期记错一天也不会拆成两轮
                key = ('', rnd) if re.search(r'(R\d+|v\d+|样片|整片|成片)', rnd) else (date, rnd)
                g_date = date
                for t in types:
                    g = groups.setdefault(t, {'rounds': {}, 'cards': set()})
                    g['rounds'].setdefault(key, set()).add(card.id)
                    g.setdefault('first', {}).setdefault(key, g_date)
                    g['first'][key] = min(g['first'][key], g_date or g['first'][key])
                    g['cards'].add(card.id)
        out = []
        n_change = rule.get('negative', 3)
        n_chain = rule.get('chain', 2)
        gates = '逐道门排查：①风格版本 ②素材来源 ③工具 ④本卡内容 ⑤执行与检查（卡写了没做 / 检查只量代理指标）；每道门写结论，根因所在的卡记「张力」'
        for t, g in sorted(groups.items()):
            n = len(g['rounds'])
            if n < n_chain:
                continue
            order = sorted(g['rounds'].items(), key=lambda kv: (g['first'].get(kv[0]) or '', kv[0][1]))
            chain = '；'.join(f'{g["first"].get(k) or ""} {k[1]}（{"、".join(sorted(cs))}）' for k, cs in order)
            if n >= n_change:
                out.append((0, f'换办法：问题类型「{t}」已在 {n} 轮评审中被否：{chain}。按道-2 不再在这些卡上调参数；{gates}'))
            else:
                out.append((1, f'链路排查：问题类型「{t}」在 {n} 轮评审中被否：{chain}。第二轮仍被否，说明卡或它的上下游大概率有问题；{gates}'))
        return out

    def fatigue(self, card, today):
        """Advice when one card was used too often recently (audience fatigue), per rules["overuse"]."""
        rule = self.rules.get('overuse', {}).get(card.layer)
        if not rule:
            return ''
        start = (today - dt.timedelta(days=rule['window_days'])).isoformat()
        signals = self.rules['signals']
        episodes = set()
        for row in card.evidence or []:
            date = norm_date(column(row, '日期'))
            if signals.get(column(row, '信号')) in ('used', 'positive', 'negative', 'severe') and date and date > start:
                episodes.add(column(row, '期次') or date)
        if len(episodes) > rule['max_uses']:
            return (f'用得太密 {self.label(card)}：近 {rule["window_days"]} 天用在 {len(episodes)} 期'
                    f'（上限 {rule["max_uses"]}），下一期换一个或换个玩法')
        return ''

    def gap_proposals(self):
        rel = self.rules.get('gaps_file')
        if not rel or not (self.root / rel).is_file():
            return []
        rows = table_after_heading((self.root / rel).read_text(encoding='utf-8-sig'), '记录') or []
        out = []
        for row in rows:
            count = column(row, '次数')
            status = column(row, '状态')
            if count.isdigit() and int(count) >= self.rules.get('gap_build_min_count', 2) and status.startswith('待建'):
                out.append(f'工具缺口：{column(row, "操作")} 已出现 {count} 次，建议做成工具（{status}）')
        return out


# ---------------------------------------------------------------- output

def health_text(h):
    parts = [f'用 {h["uses"]}']
    for key, name in (('positive', '+'), ('negative', '−'), ('severe', '严重'), ('tension', '张力'), ('rejected', '驳回')):
        if h[key]:
            parts.append(f'{name} {h[key]}')
    if h['last']:
        parts.append('最近 ' + h['last'])
    return ' '.join(parts)


def cmd_check(lib, args):
    errors, warnings = lib.check()
    todo = lib.referenced_unconverted()
    if args.json:
        print(json.dumps({'cards': len(lib.cards), 'errors': errors, 'warnings': warnings,
                          'referenced_unconverted': todo, 'unconverted': lib.unconverted},
                         ensure_ascii=False, indent=2))
    else:
        print(f'卡片 {len(lib.cards)} 张；错误 {len(errors)}；提示 {len(warnings)}；'
              f'扫描范围内未加卡头的文档 {len(lib.unconverted)} 份')
        for line in errors:
            print('错误：' + line)
        for line in warnings:
            print('提示：' + line)
        if todo:
            print(f'被卡引用、还没加卡头的文档 {len(todo)} 份（改到时再补）：' + '、'.join(todo))
    return 1 if errors else 0


def cmd_index(lib, args):
    order = list(lib.rules['layers'])
    rows = []
    for card in sorted(lib.cards, key=lambda c: (order.index(c.layer) if c.layer in order else 99, c.id)):
        if args.layer and card.layer != args.layer:
            continue
        if card.retired and not args.all:
            continue
        if args.q and not all(word.lower() in searchable(card) for word in args.q.split()):
            continue
        rows.append({'id': card.id, 'layer': card.layer, 'status': card.status,
                     'version': card.fields.get('version'), 'title': card.fields.get('title', ''),
                     'use_when': card.fields.get('use_when', ''), 'path': card.rel,
                     'dependents': len(lib.dependents.get(card.id, ())), 'health': lib.health(card)})
    if args.json:
        print(json.dumps(rows, ensure_ascii=False, indent=2))
        return 0
    print('| ID | 层 | 状态 | 版本 | 名称 | 什么时候用 | 依赖 | 健康 |')
    print('|---|---|---|---|---|---|---|---|')
    for r in rows:
        print(f'| [{r["id"]}]({r["path"]}) | {r["layer"]} | {r["status"]} | v{r["version"]} | {r["title"]} | '
              f'{r["use_when"]} | {r["dependents"]} | {health_text(r["health"])} |')
    return 0


def searchable(card):
    values = [card.id, card.body]
    for value in card.fields.values():
        values.extend(as_list(value))
    return ' '.join(values).lower()


def cmd_trace(lib, args):
    card_id = lib.resolve(args.id)
    if not card_id:
        print('没有这张卡：' + args.id)
        return 1
    card = lib.by_id[card_id]
    print(f'{card.id}  {card.fields.get("title", "")}（{card.layer}，{card.status}，v{card.fields.get("version")}）')
    print('向上（支撑谁）：')

    def up(node, depth, seen):
        for ref in lib.by_id[node].supports:
            target = lib.resolve(ref)
            print('  ' * depth + '↑ ' + label(lib, target or ref))
            if target and target not in seen:
                up(target, depth + 1, seen | {target})

    up(card.id, 1, {card.id})
    print('向下（谁依赖它）：')

    def down(node, depth, seen):
        if depth > args.depth:
            return
        for ref in sorted(lib.dependents.get(node, ())):
            print('  ' * depth + '↓ ' + label(lib, ref))
            if ref not in seen:
                down(ref, depth + 1, seen | {ref})

    down(card.id, 1, {card.id})
    if card.uses:
        print('调用：' + '、'.join(card.uses))
    return 0


def label(lib, ref):
    card = lib.by_id.get(ref)
    return f'{ref}  {card.fields.get("title", "")}（{card.layer}）' if card else f'{ref}（文档）'


def cmd_report(lib, args):
    today = dt.date.fromisoformat(args.today) if args.today else dt.date.today()
    errors, _ = lib.check()
    items = lib.proposals(today)
    limit = args.max or lib.rules.get('report_max_items', 5)
    print(f'# 卡片收尾报告（{today.isoformat()}）\n')
    if errors:
        print(f'先修 {len(errors)} 个格式错误（运行 `cards.py check` 查看）。\n')
    print(f'## 需要决定的事（{min(limit, len(items))} / {len(items)}）\n')
    if not items:
        print('没有达到门槛的事项，本期不改规则。\n')
    for text in items[:limit]:
        print(f'- {text}\n  - [ ] 接受　- [ ] 不接受　- [ ] 疑问：')
    if len(items) > limit:
        print(f'\n其余 {len(items) - limit} 条优先级较低，下次再看。')
    since = args.since
    rows = []
    for card in lib.cards:
        h = lib.health(card, since=since)
        if h['uses'] or h['tension'] or h['rejected']:
            rows.append((card, h))
    print(f'\n## 健康概览（{"自 " + since if since else "全部记录"}）\n')
    if not rows:
        print('暂无证据记录。')
    else:
        print('| 卡 | 层 | 健康 |\n|---|---|---|')
        for card, h in sorted(rows, key=lambda x: x[0].id):
            print(f'| {card.id} | {card.layer} | {health_text(h)} |')
    if getattr(args, 'save_snapshot', False):
        print(f'\n已保存快照：{lib.save_snapshot(today)}')
    return 0


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding='utf-8')  # Chinese Windows consoles default to GBK
        except (AttributeError, ValueError):
            pass
    parser = argparse.ArgumentParser(description='五层卡片：检查、索引、追溯、收尾报告')
    parser.add_argument('--root', default=str(DEFAULT_ROOT), help='仓库根目录')
    parser.add_argument('--rules', help='规则配置文件（默认：根目录的 card-rules.json，没有则用同目录 rules.json）')
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('check', help='检查卡头、引用和证据格式；有错误时退出码为 1')
    p.add_argument('--json', action='store_true')
    p = sub.add_parser('index', help='列出卡片索引')
    p.add_argument('--layer')
    p.add_argument('--all', action='store_true', help='包括已退役的卡')
    p.add_argument('--q', help='关键词（空格分隔，全部命中才列出；查卡头字段和正文）')
    p.add_argument('--json', action='store_true')
    p = sub.add_parser('trace', help='查看一张卡的上下追溯（可用 ID 或文件路径）')
    p.add_argument('id')
    p.add_argument('--depth', type=int, default=3)
    p = sub.add_parser('report', help='收尾报告：最多 N 条待决定事项和健康概览')
    p.add_argument('--since', help='健康概览只统计这个日期之后的证据（YYYY-MM-DD）')
    p.add_argument('--max', type=int)
    p.add_argument('--save-snapshot', action='store_true', help='每期收尾时保存在用卡数量快照，供下次“净增”比较')
    p.add_argument('--today', help='测试用：指定今天的日期')
    args = parser.parse_args(argv)
    lib = Library(Path(args.root), load_rules(args.rules, args.root))
    return {'check': cmd_check, 'index': cmd_index, 'trace': cmd_trace, 'report': cmd_report}[args.command](lib, args)


if __name__ == '__main__':
    sys.exit(main())
