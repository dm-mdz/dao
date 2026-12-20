#!/usr/bin/env python3
"""写稿阶段读音候选扫描与读音表机械门禁（不需要音频）。

用法：
  # 1) 写稿候选扫描（向后兼容，默认 exit 0）
  python script_reading.py --script 稿.md [--md 候选表.md] [--json 候选.json]

  # 2) 读音表机械核验与交付门禁（命中门禁项 exit 1；入参/环境错误 exit 2）
  python script_reading.py --script 稿.md \
    --verify-table 读音表.md [--table-section "读音表|读音核定"] \
    [--prev-json 上版候选.json | --expect-script-sha <sha256或前8~64位>] \
    [--allow-latin "URL,API" | --allow-latin-regex "^(H2O)$"] \
    [--fail-on all | GHOST_TERM,WRONG_PARAGRAPH,MISSING_PARAGRAPH,UNCOVERED_MULTI_READING,NON_ZH_TTS_LEAK,STALE_SCRIPT_HASH] \
    [--strict] [--no-pypinyin] [--md 候选表.md] [--json 报告.json]

退出码契约：
  0：扫描完成；启用 --fail-on / --strict 时所有选中门禁 0 违规
  1：启用 --fail-on / --strict 且至少命中 1 条对应门禁违规
  2：入参/环境错误（文件不可读、非法双文本未闭合、空表不可解析、未传 --no-pypinyin 但缺少 pypinyin、拼音对齐异常）
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import re
import sys

ALL_GATE_CODES = (
    'GHOST_TERM',
    'WRONG_PARAGRAPH',
    'MISSING_PARAGRAPH',
    'UNCOVERED_MULTI_READING',
    'NON_ZH_TTS_LEAK',
    'STALE_SCRIPT_HASH',
)

COMMON = set('的了着地得一不么个和都还为那哪什看只啊吧呢呀吗么就要会说没有过来去上下中长大好行少多重')
ERHUA_CHARS = set('活货点对花事门边会样玩头块味空片份')

# 领域中立的高危多音字构式表：弥补 pypinyin 上下文分词盲区（如“得”补语全判 de2）并兜底高频误读多音词
HIGH_RISK_CONSTRUCTIONS = {
    '得': (
        '不得见', '得见', '不得', '得以', '可得', '得势', '得失', '心得',
        '值得', '获得', '取得', '求得', '赢得', '非得', '总得', '只得',
        '难得', '就得', '还得', '得力', '得手', '得罪', '得当', '得益',
    ),
    '了': (
        '救不了', '受不了', '少不了', '免不了', '忘不了', '跑不了', '逃不了',
        '了不起', '一了百了', '没完没了', '不了', '了结', '了断', '了解',
        '了然', '了无',
    ),
    '露': (
        '披露', '暴露', '揭露', '透露', '显露', '吐露', '败露',
        '露面', '露脸', '露馅', '露马脚', '露一手',
    ),
    '横': (
        '飞来横祸', '横行', '蛮横', '专横', '横财', '横祸', '横死', '强横',
    ),
    '血': (
        '血淋淋', '冷血', '热血', '鲜血', '血脉', '血统', '血本', '血压',
        '血迹', '血债', '吐血', '流血', '贫血', '充血', '淤血',
    ),
    '量': (
        '较量', '打量', '思量', '掂量', '估量', '衡量', '丈量', '测量',
        '考量', '商量',
    ),
    '倒': (
        '倒打一耙', '倒闭', '倒塌', '倒台', '倒霉', '倒戈', '倾倒',
        '颠倒', '反倒', '倒是', '倒腾', '倒车',
    ),
    '行': (
        '大行其道', '横行', '大行', '银行', '行业', '行当', '行家',
        '行情', '排行', '德行', '道行', '央行',
    ),
    '为': (
        '为难', '为首', '为主', '为止', '为期', '为限', '为荣', '为耻',
        '颇为', '甚为', '极为', '成为', '认为', '以为', '行为', '作为',
    ),
    '还': (
        '归还', '偿还', '返还', '退还', '交还', '还手', '还嘴', '还价',
        '还原', '奉还',
    ),
    '长': (
        '成长', '增长', '生长', '滋长', '长大', '长辈', '长官', '校长',
        '部长', '局长', '厂长', '县长', '省长', '擅长', '长处',
    ),
    '重': (
        '重蹈覆辙', '重创', '重演', '重逢', '重申', '重现', '重复', '重新',
    ),
    '好': (
        '好逸恶劳', '好高骛远', '好客', '好胜', '好战', '好色', '嗜好',
        '爱好', '癖好', '喜好', '好奇',
    ),
    '说': ('游说', '说客'),
    '大': ('大夫', '大王'),
}

# 单次出现也高概率被 TTS 读错的多音词（即使全稿该字只出现 1 次也须进读音表核验）
MANDATORY_SINGLE_HIGH_RISK_WORDS = frozenset({
    '披露', '暴露', '揭露', '透露', '显露', '吐露', '败露', '露面', '露脸', '露馅', '露马脚', '露一手',
    '飞来横祸', '横行', '蛮横', '专横', '横财', '横祸', '横死', '强横',
    '血淋淋', '冷血', '热血', '血脉', '血统', '血本', '血迹', '血债', '吐血', '流血',
    '较量', '打量', '思量', '掂量', '估量', '衡量', '丈量',
    '倒打一耙', '倒戈', '倒腾',
    '大行其道', '行当', '德行', '道行',
    '重蹈覆辙', '重创',
    '好逸恶劳', '好高骛远', '好客', '好胜', '好战', '好色', '嗜好', '癖好',
    '游说', '说客',
    '大夫', '大王',
})

PARA_LINE_RE = re.compile(r'^\s*(P\d+)\s+(.*)$')
CJK_RE = re.compile(r'[\u4e00-\u9fff]')
ANCHOR_RE = re.compile(r'@\{(?:~)?(?:/)?[A-Za-z][A-Za-z0-9_.-]{0,63}(?:!)?\}')
LATIN_TOKEN_RE = re.compile(r'[A-Za-z](?:[A-Za-z0-9_.-]*[A-Za-z0-9])?')
PINYIN_HINT_RE = re.compile(r'^[A-Z]+[1-5]$')
COMBO_RE = re.compile(r'[每一两几半这那][对点块会下片份边样]|会儿|一会|一点|有点|差点')
ER_LITERAL_RE = re.compile(r'\S{0,6}儿\S{0,2}')
CLASSICAL_RE = re.compile(r'《[^》]+》|：[^：。？！]{2,20}[，。]')
CLASSICAL_CHAR_RE = re.compile(r'[则之也矣乎焉哉曰]')
HEADING_RE = re.compile(r'^(#{1,6})\s+(.*)$')
SEP_CELL_RE = re.compile(r'^:?-+:?$')
HASH_HEADER_PATTERNS = (
    re.compile(r'<!--\s*script_sha256\s*:\s*([0-9a-fA-F]{8,64})\s*-->'),
    re.compile(r'script_sha256\s*[:：]\s*`?([0-9a-fA-F]{8,64})`?'),
    re.compile(r'稿件指纹\s*[:：]\s*`?([0-9a-fA-F]{8,64})`?'),
)
PARA_RANGE_RE = re.compile(r'([PLpl])(\d+)\s*[-–—~至到]\s*([PLpl])?(\d+)')
PARA_SINGLE_RE = re.compile(r'([PLpl])(\d+)')
ALL_SCRIPT_RE = re.compile(r'全篇|全文|全稿|通篇')
MULTI_UNSPEC_RE = re.compile(r'多处|若干处|各处')
SKIP_STATUS_RE = re.compile(r'已删|废弃|免检')
STRIKE_RE = re.compile(r'~~.+?~~')
ROW_ID_PREFIX_RE = re.compile(r'^[A-Za-z]\d{1,3}[\s.:：、]+')
PAREN_BLOCK_RE = re.compile(r'\([^()]*\)|（[^（）]*）')
HEX_SHA_RE = re.compile(r'^[0-9a-fA-F]{8,64}$')

# 预构建按词长降序排列的高危构式索引：(char, word, char_offsets_in_word)
_HIGH_RISK_INDEX = []
for _ch, _words in HIGH_RISK_CONSTRUCTIONS.items():
    for _w in sorted(_words, key=len, reverse=True):
        _offsets = tuple(idx for idx, c in enumerate(_w) if c == _ch)
        if _offsets:
            _HIGH_RISK_INDEX.append((_ch, _w, _offsets))


class ScriptReadingError(Exception):
    """输入、语法或环境不可恢复错误（对应退出码 2）。"""

    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


def _load_pypinyin():
    """惰性导入 pypinyin，避免裸 Python 测试发现因顶层导入崩溃。"""
    try:
        from pypinyin import pinyin, Style  # type: ignore
        return pinyin, Style
    except ImportError as exc:
        raise ScriptReadingError(
            'MISSING_PYPINYIN',
            f'缺少 pypinyin 依赖（{exc}）；请使用 pron_python 运行，或显式传 --no-pypinyin 执行离线门禁校验',
        ) from exc


def extract_paragraphs(text):
    """按 P\\d+ 抽取段落；若无 P\\d+ 行则回退非空行 L1..Ln。"""
    out = []
    for line in text.splitlines():
        m = PARA_LINE_RE.match(line)
        if m:
            out.append((m.group(1), m.group(2)))
    if not out:
        out = [(f'L{i + 1}', ln) for i, ln in enumerate(text.splitlines()) if ln.strip()]
    return out


# 保持向后兼容函数别名
paras = extract_paragraphs


def para_key(pid):
    """把 P04 / P4 / L02 归一化为 (prefix, int_num) 用于语义等价比对。"""
    m = re.fullmatch(r'([PLpl])(\d+)', pid.strip())
    if not m:
        return (pid.strip().upper(), -1)
    return (m.group(1).upper(), int(m.group(2)))


def parse_annotated_line(raw):
    """与 projection.py:76-114 同口径解析双文本、锚点、字幕断点与转义。

    返回 dict:
      raw: 原行文本
      display_text: 左侧显示文本（给 classical 及 --verify-table 并集）
      spoken_text: 右侧发音文本（给多音字/高危构式/儿化/NON_ZH_TTS_LEAK 及 --verify-table 并集）
      dual_right_spans: [(start, end), ...] spoken_text 中来自 〔left｜right〕 右侧的区间
    """
    display_parts = []
    spoken_parts = []
    dual_right_spans = []
    spoken_len = 0
    i = 0
    n = len(raw)

    while i < n:
        ch = raw[i]
        if ch == '\\':
            if i + 1 < n and raw[i + 1] in '\\〔〕@|':
                nxt = raw[i + 1]
                display_parts.append(nxt)
                spoken_parts.append(nxt)
                spoken_len += 1
                i += 2
            else:
                display_parts.append(ch)
                spoken_parts.append(ch)
                spoken_len += 1
                i += 1
        elif ch == '〔':
            end = raw.find('〕', i + 1)
            if end < 0:
                raise ScriptReadingError('UNCLOSED_DUAL_TEXT', f'非法未闭合双文本标记：{raw[i:i + 24]}')
            inner = raw[i + 1:end]
            if inner.count('｜') != 1 or '〔' in inner or '@{' in inner or '||' in inner:
                raise ScriptReadingError('INVALID_DUAL_TEXT', f'非法双文本格式（需唯一全角｜且不可嵌套）：〔{inner}〕')
            left, right = inner.split('｜')
            if not left or not right:
                raise ScriptReadingError('EMPTY_DUAL_TEXT', f'双文本左/右段不可为空：〔{inner}〕')
            display_parts.append(left)
            spoken_parts.append(right)
            dual_right_spans.append((spoken_len, spoken_len + len(right)))
            spoken_len += len(right)
            i = end + 1
        elif ch == '〕':
            raise ScriptReadingError('UNMATCHED_DUAL_CLOSE', f'发现未配对双文本闭合符 〕：{raw[max(0, i - 12):i + 12]}')
        elif raw.startswith('@{', i):
            m = ANCHOR_RE.match(raw, i)
            if m:
                i = m.end()
            else:
                display_parts.append(ch)
                spoken_parts.append(ch)
                spoken_len += 1
                i += 1
        elif raw.startswith('||', i):
            i += 2
        else:
            j = i + 1
            while j < n and raw[j] not in '\\〔〕' and not raw.startswith(('@{', '||'), j):
                j += 1
            seg = raw[i:j]
            display_parts.append(seg)
            spoken_parts.append(seg)
            spoken_len += len(seg)
            i = j

    return {
        'raw': raw,
        'display_text': ''.join(display_parts),
        'spoken_text': ''.join(spoken_parts),
        'dual_right_spans': dual_right_spans,
    }


def compute_script_sha256(paragraphs):
    """计算规范化段落序列的 SHA-256 指纹。"""
    canonical = '\n'.join(f'{pid}\t{raw.strip()}' for pid, raw in paragraphs)
    return hashlib.sha256(canonical.encode('utf-8')).hexdigest()


def _is_in_spans(start, end, spans):
    return any(a <= start and end <= b for a, b in spans)


def _match_high_risk_constructions(spoken):
    """在 spoken_text 中查找高危构式，按 (char_index) 去重优先保留更长构式。"""
    by_pos = {}
    for ch, word, offsets in _HIGH_RISK_INDEX:
        start = 0
        while True:
            idx = spoken.find(word, start)
            if idx < 0:
                break
            for off in offsets:
                cpos = idx + off
                prev = by_pos.get(cpos)
                if prev is None or len(word) > len(prev['construction']):
                    by_pos[cpos] = {
                        'char': ch,
                        'pos': cpos,
                        'construction': word,
                        'mandatory_single': word in MANDATORY_SINGLE_HIGH_RISK_WORDS,
                        'ctx': spoken[max(0, idx - 6):idx + len(word) + 6],
                    }
            start = idx + 1
    return by_pos


def scan_script(paragraphs, *, use_pypinyin=True, allow_latin=(), allow_latin_regex=(), pinyin_fn=None, style_cls=None):
    """扫描段落，返回结构化扫描结果。

    数据流契约（D77-R2）：
      - spoken_text -> polyphones / same_script_multi_reading / high_risk_constructions / erhua / non_zh_leaks
      - display_text -> classical
      - display_text ∪ spoken_text -> 保留在 parsed_paragraphs 供 verify_table 消费
    """
    pypinyin_skipped = not use_pypinyin
    if use_pypinyin and (pinyin_fn is None or style_cls is None):
        pinyin_fn, style_cls = _load_pypinyin()

    allow_set = {x.strip() for x in allow_latin if x.strip()}
    allow_rx_list = []
    for pat in allow_latin_regex:
        pat = pat.strip()
        if not pat:
            continue
        try:
            allow_rx_list.append(re.compile(pat))
        except re.error as exc:
            raise ScriptReadingError('INVALID_ALLOW_LATIN_REGEX', f'非法 --allow-latin-regex 正则 "{pat}": {exc}') from exc

    parsed_paragraphs = []
    for pid, raw in paragraphs:
        parsed = parse_annotated_line(raw)
        parsed['p'] = pid
        parsed['key'] = para_key(pid)
        parsed_paragraphs.append(parsed)

    # 收集全稿信息
    char_hits = defaultdict(list)  # char -> list of hit dicts
    char_is_polyphone = {}
    heteronym_cache = {}
    high_risk_hits = []
    erh = []
    quotes = []
    non_zh_leaks = []

    for item in parsed_paragraphs:
        pid = item['p']
        spoken = item['spoken_text']
        display = item['display_text']
        dual_spans = item['dual_right_spans']

        # 1) 高危构式匹配（在 spoken_text 上，无 pypinyin 也可运行）
        hr_by_pos = _match_high_risk_constructions(spoken)
        for pos in sorted(hr_by_pos):
            hr = hr_by_pos[pos]
            high_risk_hits.append({
                'char': hr['char'],
                'construction': hr['construction'],
                'mandatory_single': hr['mandatory_single'],
                'p': pid,
                'ctx': hr['ctx'],
            })

        # 2) pypinyin 对齐与多音字统计（D77-R1：errors=lambda c: list(c)，绝不静默清零）
        ctx_py = None
        if use_pypinyin:
            if spoken:
                raw_py = pinyin_fn(
                    spoken,
                    style=style_cls.TONE3,
                    neutral_tone_with_five=True,
                    errors=lambda c: list(c),
                )
                ctx_py = [x[0] for x in raw_py]
                if len(ctx_py) != len(spoken):
                    raise ScriptReadingError(
                        'PYPINYIN_ALIGNMENT_MISMATCH',
                        f'{pid} 拼音对齐长度异常：len(ctx_py)={len(ctx_py)} != len(spoken)={len(spoken)}',
                    )
            else:
                ctx_py = []

        for i, ch in enumerate(spoken):
            if not CJK_RE.match(ch):
                continue
            hr_info = hr_by_pos.get(i)
            construction = hr_info['construction'] if hr_info else None
            mandatory_single = hr_info['mandatory_single'] if hr_info else False

            if use_pypinyin:
                cands = heteronym_cache.get(ch)
                if cands is None:
                    cands = list(dict.fromkeys(
                        pinyin_fn(ch, style=style_cls.TONE3, heteronym=True, neutral_tone_with_five=True)[0]
                    ))
                    heteronym_cache[ch] = cands
                is_poly = len(cands) > 1
                char_is_polyphone[ch] = is_poly
                if is_poly or ch in HIGH_RISK_CONSTRUCTIONS:
                    char_hits[ch].append({
                        'p': pid,
                        'reading': ctx_py[i],
                        'construction': construction,
                        'mandatory_single': mandatory_single,
                        'ctx': spoken[max(0, i - 8):i + 9],
                        'cands': '/'.join(cands),
                    })
            else:
                if ch in HIGH_RISK_CONSTRUCTIONS:
                    char_hits[ch].append({
                        'p': pid,
                        'reading': None,
                        'construction': construction,
                        'mandatory_single': mandatory_single,
                        'ctx': spoken[max(0, i - 8):i + 9],
                        'cands': '',
                    })

        # 3) 儿化扫描（在 spoken_text 上，使用精确 span 集合去重）
        covered_spans = []
        for m in ER_LITERAL_RE.finditer(spoken):
            if '儿' in m.group():
                covered_spans.append((m.start(), m.end()))
                erh.append({
                    'p': pid,
                    'kind': '原稿写明“儿”',
                    'hit': m.group(),
                    'ctx': spoken[max(0, m.start() - 4):m.end() + 4],
                })
        for m in COMBO_RE.finditer(spoken):
            covered_spans.append((m.start(), m.end()))
            erh.append({
                'p': pid,
                'kind': '组合（易顺口儿化）',
                'hit': m.group(),
                'ctx': spoken[max(0, m.start() - 8):m.end() + 8],
            })
        for i, ch in enumerate(spoken):
            if ch in ERHUA_CHARS and not any(a <= i < b for a, b in covered_spans):
                erh.append({
                    'p': pid,
                    'kind': '口语儿化字',
                    'hit': ch,
                    'ctx': spoken[max(0, i - 8):i + 9],
                })

        # 4) 文言引句与篇名（D77-R2：在 display_text 上扫描）
        for m in CLASSICAL_RE.finditer(display):
            if CLASSICAL_CHAR_RE.search(m.group()) or m.group().startswith('《'):
                quotes.append({'p': pid, 'text': m.group()})

        # 5) 非中文 TTS 缩写泄漏（在 spoken_text 上扫描，放行双文本右侧合法声调拼音）
        for m in LATIN_TOKEN_RE.finditer(spoken):
            tok = m.group()
            if _is_in_spans(m.start(), m.end(), dual_spans) and PINYIN_HINT_RE.fullmatch(tok):
                continue
            if tok in allow_set or any(rx.search(tok) for rx in allow_rx_list):
                continue
            non_zh_leaks.append({
                'p': pid,
                'token': tok,
                'ctx': spoken[max(0, m.start() - 8):m.end() + 8],
            })

    # 汇总同稿双读提升（same_script_multi_reading）与常规 polyphones / common_skipped
    same_script_multi = []
    promoted_chars = set()

    for ch, hits in char_hits.items():
        distinct_readings = list(dict.fromkeys(h['reading'] for h in hits if h['reading'] is not None))
        has_construction = any(h['construction'] is not None for h in hits)
        has_non_construction = any(h['construction'] is None for h in hits)

        reason = None
        if len(distinct_readings) >= 2:
            reason = 'multi_reading'
        elif has_construction and has_non_construction:
            reason = 'construction_plus_other'

        if reason is not None:
            promoted_chars.add(ch)
            same_script_multi.append({
                'char': ch,
                'reason': reason,
                'in_common': ch in COMMON,
                'readings': distinct_readings,
                'hits': [
                    {
                        'p': h['p'],
                        'reading': h['reading'],
                        'construction': h['construction'],
                        'ctx': h['ctx'],
                    }
                    for h in hits
                ],
            })

    poly = defaultdict(list)
    common_skipped = defaultdict(int)
    if use_pypinyin:
        for ch, hits in char_hits.items():
            if not char_is_polyphone.get(ch, False):
                continue
            if ch in COMMON and ch not in ERHUA_CHARS and ch not in promoted_chars:
                common_skipped[ch] += len(hits)
                continue
            for h in hits:
                poly[(ch, h['reading'])].append({
                    'p': h['p'],
                    'ctx': h['ctx'],
                    'cands': h['cands'],
                })

    polyphones = [
        {'char': k[0], 'reading': k[1], 'n': len(v), 'where': v}
        for k, v in sorted(poly.items(), key=lambda kv: (-len(kv[1]), kv[0][0], kv[0][1] or ''))
    ]

    return {
        'pypinyin_skipped': pypinyin_skipped,
        'parsed_paragraphs': parsed_paragraphs,
        'polyphones': polyphones,
        'common_skipped': dict(common_skipped),
        'erhua': erh,
        'classical': quotes,
        'same_script_multi_reading': same_script_multi,
        'high_risk_constructions': high_risk_hits,
        'non_zh_leaks': non_zh_leaks,
    }


def extract_table_script_sha(text):
    """从读音表 Markdown 头部提取 script_sha256 / 稿件指纹。"""
    for rx in HASH_HEADER_PATTERNS:
        m = rx.search(text)
        if m:
            return m.group(1).lower()
    return None


def split_outside_parens(text, seps=('/', '、', '；', ';', ',')):
    """括号深度感知拆分：仅在 () / （） 外部按分隔符拆词（P2-3）。"""
    parts = []
    buf = []
    depth = 0
    for ch in text:
        if ch in '（(':
            depth += 1
            buf.append(ch)
        elif ch in '）)':
            depth = max(0, depth - 1)
            buf.append(ch)
        elif depth == 0 and ch in seps:
            seg = ''.join(buf).strip()
            if seg:
                parts.append(seg)
            buf = []
        else:
            buf.append(ch)
    tail = ''.join(buf).strip()
    if tail:
        parts.append(tail)
    return parts


def parse_paragraph_specs(spec_text):
    """解析段号表达式，支持 P04/P09、P04-P06、P4、L12、全篇、多处。"""
    all_script = bool(ALL_SCRIPT_RE.search(spec_text))
    multi_unspec = bool(MULTI_UNSPEC_RE.search(spec_text))
    keys = []
    raw_refs = []
    seen = set()

    def _add(prefix, num, label):
        k = (prefix.upper(), int(num))
        if k not in seen:
            seen.add(k)
            keys.append(k)
            raw_refs.append(label)

    for m in PARA_RANGE_RE.finditer(spec_text):
        p1, s1, p2, s2 = m.group(1).upper(), m.group(2), (m.group(3) or m.group(1)).upper(), m.group(4)
        if p1 != p2:
            continue
        start_n, end_n = int(s1), int(s2)
        if start_n <= end_n and (end_n - start_n) <= 500:
            width = max(len(s1), len(s2))
            for n in range(start_n, end_n + 1):
                _add(p1, n, f'{p1}{n:0{width}d}')

    for m in PARA_SINGLE_RE.finditer(spec_text):
        p, s = m.group(1).upper(), m.group(2)
        _add(p, int(s), f'{p}{s}')

    return {
        'para_keys': keys,
        'raw_refs': raw_refs,
        'all_script': all_script,
        'multi_unspecified': multi_unspec,
    }


def _clean_term_text(raw_item):
    """剥离编号前缀、括号注释、Markdown 强调符与引号，提取词条本体。"""
    s = raw_item.strip()
    s = s.replace('**', '').replace('`', '').strip()
    s = ROW_ID_PREFIX_RE.sub('', s).strip()
    # 剥离全部括号块（段号或读音标注均已在外部预先抽离）
    s = PAREN_BLOCK_RE.sub('', s).strip()
    s = s.strip('“”"\'‘’「」『』[]【】 \t')
    if s in ('', '-', '—', '--', '无', 'N/A', 'None'):
        return ''
    return s


def _split_md_row(line):
    """拆分单行 Markdown 管道表为单元格列表。"""
    s = line.strip()
    if s.startswith('|'):
        s = s[1:]
    if s.endswith('|'):
        s = s[:-1]
    cells = []
    buf = []
    escaped = False
    for ch in s:
        if escaped:
            buf.append(ch)
            escaped = False
        elif ch == '\\':
            escaped = True
        elif ch == '|':
            cells.append(''.join(buf).strip())
            buf = []
        else:
            buf.append(ch)
    cells.append(''.join(buf).strip())
    return cells


def _slice_markdown_section(text, section_pattern):
    """仅截取匹配标题正则的 Markdown 章节（含子标题）。"""
    try:
        rx = re.compile(section_pattern)
    except re.error as exc:
        raise ScriptReadingError('INVALID_TABLE_SECTION_REGEX', f'非法 --table-section 正则 "{section_pattern}": {exc}') from exc

    lines = text.splitlines()
    captured = []
    active_level = None
    for idx, line in enumerate(lines, start=1):
        m = HEADING_RE.match(line)
        if m:
            level = len(m.group(1))
            title = m.group(2).strip()
            if active_level is not None and level <= active_level:
                active_level = None
            if active_level is None and rx.search(title):
                active_level = level
                continue
        if active_level is not None:
            captured.append((idx, line))
    return captured


def _identify_table_columns(headers):
    """智能识别读音表列索引（不写死列序号）。"""
    cols = {'term': None, 'para': None, 'id': None, 'reading': None, 'status': None, 'class': None}
    for i, h in enumerate(headers):
        hc = h.strip()
        hl = hc.lower()
        if cols['id'] is None and re.fullmatch(r'(id|编号|序号|#)', hl):
            cols['id'] = i
        elif cols['term'] is None and re.search(r'(词/字|字/词|读音词|字词|词条|条目|命中)', hc):
            cols['term'] = i
        elif cols['para'] is None and re.search(r'(段号|段落|位置|出处|段)', hc):
            cols['para'] = i
        elif cols['reading'] is None and re.search(r'(读音|拼音|注音)', hc):
            cols['reading'] = i
        elif cols['status'] is None and re.search(r'(状态|处置|备注)', hc):
            cols['status'] = i
        elif cols['class'] is None and re.search(r'(分类|级别|类型|类)', hc):
            cols['class'] = i

    if cols['term'] is None:
        for i, h in enumerate(headers):
            if i in cols.values():
                continue
            hc = h.strip()
            if re.search(r'(词|字)', hc) and not re.search(r'(字数|次数|说明)', hc):
                cols['term'] = i
                break
    return cols


def parse_pronunciation_table(text, table_section=None):
    """解析 Markdown 读音表，提取指纹、有效词条行与显式跳过行。"""
    table_script_sha = extract_table_script_sha(text)
    if table_section:
        numbered_lines = _slice_markdown_section(text, table_section)
    else:
        numbered_lines = list(enumerate(text.splitlines(), start=1))

    entries = []
    skipped_rows = []
    tables_matched = 0

    idx = 0
    total = len(numbered_lines)
    while idx < total:
        line_no, line = numbered_lines[idx]
        if not line.strip().startswith('|'):
            idx += 1
            continue
        block = []
        while idx < total and numbered_lines[idx][1].strip().startswith('|'):
            block.append(numbered_lines[idx])
            idx += 1
        if len(block) < 3:
            continue
        headers = _split_md_row(block[0][1])
        sep_cells = _split_md_row(block[1][1])
        if not sep_cells or not all(SEP_CELL_RE.fullmatch(c.replace(' ', '')) for c in sep_cells if c != ''):
            continue
        cols = _identify_table_columns(headers)
        if cols['term'] is None:
            continue
        tables_matched += 1

        for row_line_no, row_text in block[2:]:
            cells = _split_md_row(row_text)
            if cols['term'] >= len(cells):
                continue
            raw_term_cell = cells[cols['term']].strip()
            if not raw_term_cell:
                continue
            row_id = cells[cols['id']].strip() if (cols['id'] is not None and cols['id'] < len(cells)) else ''
            raw_para_cell = cells[cols['para']].strip() if (cols['para'] is not None and cols['para'] < len(cells)) else ''
            raw_status_cell = cells[cols['status']].strip() if (cols['status'] is not None and cols['status'] < len(cells)) else ''

            if STRIKE_RE.search(raw_term_cell) and (SKIP_STATUS_RE.search(raw_status_cell) or SKIP_STATUS_RE.search(row_text)):
                skipped_rows.append({
                    'line': row_line_no,
                    'row_id': row_id,
                    'raw_term': raw_term_cell,
                    'reason': 'strikethrough_marked_skipped',
                })
                continue

            col_para = parse_paragraph_specs(raw_para_cell)
            items = split_outside_parens(raw_term_cell)
            for item in items:
                inline_parens = ' '.join(PAREN_BLOCK_RE.findall(item))
                inline_para = parse_paragraph_specs(inline_parens)
                term = _clean_term_text(item)
                if not term:
                    continue

                if inline_para['para_keys'] or inline_para['all_script']:
                    if len(items) == 1 and (col_para['para_keys'] or col_para['all_script']):
                        merged_keys = list(dict.fromkeys(inline_para['para_keys'] + col_para['para_keys']))
                        merged_refs = list(dict.fromkeys(inline_para['raw_refs'] + col_para['raw_refs']))
                        all_script = inline_para['all_script'] or col_para['all_script']
                        multi_unspec = inline_para['multi_unspecified'] or col_para['multi_unspecified']
                    else:
                        merged_keys = inline_para['para_keys']
                        merged_refs = inline_para['raw_refs']
                        all_script = inline_para['all_script']
                        multi_unspec = inline_para['multi_unspecified']
                else:
                    merged_keys = col_para['para_keys']
                    merged_refs = col_para['raw_refs']
                    all_script = col_para['all_script']
                    multi_unspec = col_para['multi_unspecified']

                entries.append({
                    'line': row_line_no,
                    'row_id': row_id,
                    'raw_item': item,
                    'term': term,
                    'para_keys': merged_keys,
                    'raw_refs': merged_refs,
                    'all_script': all_script,
                    'multi_unspecified': multi_unspec,
                })

    if not entries:
        raise ScriptReadingError(
            'EMPTY_OR_UNPARSEABLE_TABLE',
            '未从 --verify-table 解析到任何有效读音表条目（请检查表头列名或 --table-section 正则）',
        )

    return {
        'table_script_sha': table_script_sha,
        'tables_matched': tables_matched,
        'rows_checked': len(entries),
        'entries': entries,
        'skipped_rows': skipped_rows,
    }


def _compute_required_multi_reading_hits(scan_result):
    """计算 UNCOVERED_MULTI_READING 与单字 MISSING_PARAGRAPH 共同依赖的必覆盖命中集合。

    规则（P2-2）：
      - 仅对 COMMON 内字且存在严格多数（count > total / 2）的非构式主流读音豁免；
      - 其余非主流命中、高危构式命中，以及全部非 COMMON 同稿多读或 1:1 平票（无严格多数）的所有异读命中，均须入表覆盖；
      - 高危单读必审词（MANDATORY_SINGLE_HIGH_RISK_WORDS）即使全稿仅出现 1 次也须入表覆盖。
    """
    required = []  # list of dicts: {char, p, key, reason, construction, reading, ctx}
    seen_char_para = set()

    def _add(ch, pid, reason, construction, reading, ctx):
        k = (ch, para_key(pid))
        if k in seen_char_para:
            return
        seen_char_para.add(k)
        required.append({
            'char': ch,
            'p': pid,
            'key': para_key(pid),
            'reason': reason,
            'construction': construction,
            'reading': reading,
            'ctx': ctx,
        })

    for group in scan_result['same_script_multi_reading']:
        ch = group['char']
        hits = group['hits']
        total = len(hits)
        in_common = ch in COMMON
        reason = group['reason']

        exempt_bucket = None
        if in_common and total > 0:
            if reason == 'multi_reading':
                counts = Counter(h['reading'] for h in hits)
                top_val, top_cnt = counts.most_common(1)[0]
                if top_cnt > total / 2:
                    exempt_bucket = ('reading', top_val)
            elif reason == 'construction_plus_other':
                non_c_cnt = sum(1 for h in hits if h['construction'] is None)
                if non_c_cnt > total / 2:
                    exempt_bucket = ('non_construction', None)

        for h in hits:
            is_mandatory_c = bool(h['construction'] and h['construction'] in MANDATORY_SINGLE_HIGH_RISK_WORDS)
            if not is_mandatory_c and exempt_bucket is not None:
                if exempt_bucket[0] == 'reading' and h['reading'] == exempt_bucket[1] and not h['construction']:
                    continue
                if exempt_bucket[0] == 'non_construction' and h['construction'] is None:
                    continue
            _add(ch, h['p'], reason, h['construction'], h['reading'], h['ctx'])

    for hr in scan_result['high_risk_constructions']:
        if hr['mandatory_single']:
            _add(hr['char'], hr['p'], 'high_risk_construction', hr['construction'], None, hr['ctx'])

    return required


def verify_table(scan_result, table_result, table_path=''):
    """对照脚本文本并集（display_text ∪ spoken_text）与扫描结果核验读音表。"""
    parsed_paras = scan_result['parsed_paragraphs']
    key_to_pid = {p['key']: p['p'] for p in parsed_paras}
    ordered_keys = [p['key'] for p in parsed_paras]
    para_map = {p['key']: p for p in parsed_paras}

    def term_in_para(term, pkey):
        p = para_map.get(pkey)
        if p is None:
            return False
        return (term in p['display_text']) or (term in p['spoken_text'])

    def actual_keys_for(term):
        return [k for k in ordered_keys if term_in_para(term, k)]

    def fmt_key(k, fallback=None):
        if k in key_to_pid:
            return key_to_pid[k]
        if fallback:
            return fallback
        return f'{k[0]}{k[1]:02d}'

    ghost_terms = []
    wrong_paragraphs = []
    missing_paragraphs = []
    uncovered_multi_reading = []

    term_actual_cache = {}
    term_rows = defaultdict(list)
    valid_entries = []

    for entry in table_result['entries']:
        term = entry['term']
        if term not in term_actual_cache:
            term_actual_cache[term] = actual_keys_for(term)
        actual_keys = term_actual_cache[term]
        if not actual_keys:
            ghost_terms.append({
                'row_id': entry['row_id'],
                'term': term,
                'declared': entry['raw_refs'],
                'line': entry['line'],
            })
            continue
        valid_entries.append(entry)
        term_rows[term].append(entry)

        if not entry['all_script']:
            actual_set = set(actual_keys)
            for idx_k, pkey in enumerate(entry['para_keys']):
                if pkey not in actual_set:
                    ref_label = entry['raw_refs'][idx_k] if idx_k < len(entry['raw_refs']) else fmt_key(pkey)
                    wrong_paragraphs.append({
                        'row_id': entry['row_id'],
                        'term': term,
                        'declared_p': fmt_key(pkey, ref_label),
                        'actual': [key_to_pid[k] for k in actual_keys],
                        'line': entry['line'],
                    })

    # 计算必覆盖多音/构式命中（同时用于单字漏段与 UNCOVERED_MULTI_READING）
    required_hits = _compute_required_multi_reading_hits(scan_result)
    required_keys_by_char = defaultdict(list)
    for rh in required_hits:
        if rh['key'] not in required_keys_by_char[rh['char']]:
            required_keys_by_char[rh['char']].append(rh['key'])

    # MISSING_PARAGRAPH：多字词查全稿差集；单字词只查被提升的非主流/高危构式段落
    for term, rows in term_rows.items():
        if any(r['all_script'] for r in rows):
            continue
        covered = set()
        declared_labels = []
        for r in rows:
            for k in r['para_keys']:
                covered.add(k)
            for lbl in r['raw_refs']:
                if lbl not in declared_labels:
                    declared_labels.append(lbl)
        if len(term) >= 2:
            expected_keys = term_actual_cache[term]
        else:
            expected_keys = required_keys_by_char.get(term, [])
        missing = [k for k in expected_keys if k not in covered]
        if missing:
            missing_paragraphs.append({
                'term': term,
                'missing': [key_to_pid[k] for k in missing],
                'declared': declared_labels,
                'actual': [key_to_pid[k] for k in expected_keys],
            })

    # UNCOVERED_MULTI_READING：检查每个必覆盖命中是否被任一有效表行（单字或包含该字的词）覆盖该段或全篇
    for rh in required_hits:
        ch = rh['char']
        pkey = rh['key']
        is_covered = False
        for entry in valid_entries:
            if ch not in entry['term']:
                continue
            if entry['all_script']:
                is_covered = True
                break
            if pkey in entry['para_keys'] and term_in_para(entry['term'], pkey):
                is_covered = True
                break
        if not is_covered:
            uncovered_multi_reading.append({
                'char': ch,
                'p': rh['p'],
                'reason': rh['reason'],
                'construction': rh['construction'],
                'reading': rh['reading'],
                'ctx': rh['ctx'],
            })

    return {
        'table_path': str(table_path),
        'rows_checked': table_result['rows_checked'],
        'table_script_sha': table_result['table_script_sha'],
        'ghost_terms': ghost_terms,
        'wrong_paragraphs': wrong_paragraphs,
        'missing_paragraphs': missing_paragraphs,
        'uncovered_multi_reading': uncovered_multi_reading,
        'skipped_rows': table_result['skipped_rows'],
    }


def _check_script_hashes(actual_sha, *, expect_sha=None, prev_json_sha=None, table_sha=None):
    """核对全部传入来源的 script_sha256，任一不一致即报 STALE_SCRIPT_HASH。"""
    mismatches = []
    sources = (
        ('expect_script_sha', expect_sha),
        ('prev_json', prev_json_sha),
        ('verify_table', table_sha),
    )
    for source_name, expected in sources:
        if not expected:
            continue
        exp_norm = expected.strip().lower()
        if not actual_sha.startswith(exp_norm):
            mismatches.append({
                'source': source_name,
                'expected': exp_norm,
                'actual': actual_sha,
            })
    return mismatches


def evaluate_gates(scan_result, table_verification, *, fail_on=(), hash_mismatches=()):
    """按选中门禁集收集全部违规项并计算 gate_passed。"""
    selected = set(fail_on)
    all_violations = []

    if table_verification is not None:
        for g in table_verification['ghost_terms']:
            all_violations.append({
                'code': 'GHOST_TERM',
                'p': '/'.join(g['declared']) if g['declared'] else '-',
                'item': g['term'],
                'detail': f"第 {g['line']} 行词条在全稿 0 命中",
            })
        for w in table_verification['wrong_paragraphs']:
            all_violations.append({
                'code': 'WRONG_PARAGRAPH',
                'p': w['declared_p'],
                'item': w['term'],
                'detail': f"第 {w['line']} 行声明 {w['declared_p']} 为 0 命中，实际出现在 {'/'.join(w['actual'])}",
            })
        for mp in table_verification['missing_paragraphs']:
            for p_id in mp['missing']:
                all_violations.append({
                    'code': 'MISSING_PARAGRAPH',
                    'p': p_id,
                    'item': mp['term'],
                    'detail': f"词条在 {p_id} 出现但未被表内行收录（已登记：{'/'.join(mp['declared']) or '无'}）",
                })
        for u in table_verification['uncovered_multi_reading']:
            extra = f"构式 {u['construction']}" if u['construction'] else f"读音 {u['reading']}"
            all_violations.append({
                'code': 'UNCOVERED_MULTI_READING',
                'p': u['p'],
                'item': u['construction'] or u['char'],
                'detail': f"字“{u['char']}”（{u['reason']}，{extra}）未被读音表覆盖：{u['ctx']}",
            })

    for leak in scan_result['non_zh_leaks']:
        all_violations.append({
            'code': 'NON_ZH_TTS_LEAK',
            'p': leak['p'],
            'item': leak['token'],
            'detail': f"spoken_text 残留非中文拉丁缩写：{leak['ctx']}",
        })

    for hm in hash_mismatches:
        all_violations.append({
            'code': 'STALE_SCRIPT_HASH',
            'p': '-',
            'item': hm['source'],
            'detail': f"稿件指纹不匹配（来源 {hm['source']} 期望 {hm['expected'][:12]}，实际 {hm['actual'][:12]}）",
        })

    effective = [v for v in all_violations if v['code'] in selected] if selected else all_violations
    gate_passed = len(effective) == 0
    return all_violations, effective, gate_passed


def _parse_fail_on(raw_fail_on, strict):
    codes = []
    if strict:
        codes.extend(ALL_GATE_CODES)
    if raw_fail_on:
        for part in raw_fail_on.split(','):
            tok = part.strip()
            if not tok:
                continue
            if tok.lower() == 'all':
                codes.extend(ALL_GATE_CODES)
            else:
                up = tok.upper()
                if up not in ALL_GATE_CODES:
                    raise ScriptReadingError(
                        'INVALID_FAIL_ON_CODE',
                        f'未知 --fail-on 门禁码 "{tok}"；可选：all 或 {",".join(ALL_GATE_CODES)}',
                    )
                codes.append(up)
    return list(dict.fromkeys(codes))


def _render_markdown(rep):
    lines = [
        f"<!-- script_sha256: {rep['script_sha256']} -->",
        '# 读音候选（写稿阶段，自动扫描）\n',
        f"稿件：{rep['script']}｜稿件指纹：`{rep['script_sha256'][:12]}`。"
        '只列候选与机械门禁结果，读音由人按语义定；工具上下文取的读音可能错，尤其是专名和文言。\n',
    ]

    if rep['same_script_multi_reading']:
        lines += [
            '## 同稿多读多音字（必核）\n',
            '| 字 | 触发原因 | 读音分布 | 命中位置与上下文 |',
            '|---|---|---|---|',
        ]
        for x in rep['same_script_multi_reading']:
            r_str = '/'.join(x['readings']) if x['readings'] else '构式兜底'
            where = '；'.join(
                f"{h['p']}({h['construction'] or h['reading'] or ''}) {h['ctx']}"
                for h in x['hits'][:6]
            ) + (' ……' if len(x['hits']) > 6 else '')
            lines.append(f"| {x['char']} | {x['reason']} | {r_str} | {where} |")
        lines.append('')

    if rep['high_risk_constructions']:
        lines += [
            '## 高危多音构式（必审）\n',
            '| 段 | 字 | 构式 | 上下文 |',
            '|---|---|---|---|',
        ]
        for h in rep['high_risk_constructions']:
            lines.append(f"| {h['p']} | {h['char']} | {h['construction']} | {h['ctx']} |")
        lines.append('')

    lines += [
        '## 多音字（按“字＋工具取的读音”分组）\n',
        '| 字 | 工具取音 | 次数 | 候选读音 | 位置与上下文 |',
        '|---|---|---|---|---|',
    ]
    for x in rep['polyphones']:
        lines.append(
            f"| {x['char']} | {x['reading']} | {x['n']} | {x['where'][0]['cands']} | "
            + '；'.join(f"{w['p']} {w['ctx']}" for w in x['where'][:6])
            + (' ……' if x['n'] > 6 else '')
            + ' |'
        )
    common = rep['common_skipped']
    lines += [
        '',
        '常见虚词等未逐条列（只计数）：'
        + '、'.join(f'{k}{v}' for k, v in sorted(common.items(), key=lambda kv: -kv[1])),
        '',
        '## 儿化风险\n',
        '| 段 | 类型 | 命中 | 上下文 |',
        '|---|---|---|---|',
    ]
    lines += [f"| {e['p']} | {e['kind']} | {e['hit']} | {e['ctx']} |" for e in rep['erhua']]
    lines += ['', '## 文言引句与篇名（逐字定读音）\n'] + [f"- {q['p']} {q['text']}" for q in rep['classical']]

    if rep['non_zh_leaks']:
        lines += ['', '## 非中文 TTS 缩写泄漏\n', '| 段 | 缩写 | 上下文 |', '|---|---|---|']
        lines += [f"| {x['p']} | {x['token']} | {x['ctx']} |" for x in rep['non_zh_leaks']]

    if rep['table_verification'] is not None or rep['gate_violations']:
        lines += ['', '## 机械门禁核验\n']
        lines.append(f"- 门禁结论：{'PASS' if rep['gate_passed'] else 'FAIL'}（违规 {len(rep['gate_violations'])} 条）")
        if rep['warnings']:
            lines.append(f"- 提示：{', '.join(rep['warnings'])}")
        if rep['gate_violations']:
            lines += ['', '| 门禁码 | 段 | 条目 | 说明 |', '|---|---|---|---|']
            for v in rep['gate_violations']:
                lines.append(f"| {v['code']} | {v['p']} | {v['item']} | {v['detail']} |")

    return '\n'.join(lines) + '\n'


def build_parser():
    ap = argparse.ArgumentParser(description='写稿阶段读音候选扫描与读音表机械门禁')
    ap.add_argument('--script', required=True, help='待扫描口播稿或标注稿路径')
    ap.add_argument('--md', help='输出 Markdown 候选/核验报告路径')
    ap.add_argument('--json', help='输出 JSON 报告路径')
    ap.add_argument('--verify-table', help='待核验读音表 Markdown 路径')
    ap.add_argument('--table-section', help='仅解析匹配此标题正则的读音表章节')
    ap.add_argument('--prev-json', help='上一版候选 JSON 路径（核对 script_sha256）')
    ap.add_argument('--expect-script-sha', help='期望稿件 script_sha256（支持 8~64 位前缀）')
    ap.add_argument('--allow-latin', action='append', default=[], help='放行的拉丁词（逗号分隔，可重复传参）')
    ap.add_argument('--allow-latin-regex', action='append', default=[], help='放行拉丁词正则（可重复传参）')
    ap.add_argument('--fail-on', help=f'命中即返回 exit 1 的门禁码：all 或逗号分隔（{",".join(ALL_GATE_CODES)}）')
    ap.add_argument('--strict', action='store_true', help='等价 --fail-on all，并对缺少指纹头的读音表记警告')
    ap.add_argument('--no-pypinyin', action='store_true', help='显式跳过 pypinyin 扫描，仅跑离线门禁（记 pypinyin_skipped=true）')
    return ap


def main(argv=None):
    ap = build_parser()
    a = ap.parse_args(argv)

    try:
        fail_on = _parse_fail_on(a.fail_on, a.strict)

        if a.expect_script_sha and not HEX_SHA_RE.fullmatch(a.expect_script_sha.strip()):
            raise ScriptReadingError(
                'INVALID_EXPECT_SHA',
                f'--expect-script-sha 须为 8~64 位十六进制指纹，收到：{a.expect_script_sha}',
            )

        script_path = Path(a.script)
        if not script_path.is_file():
            raise ScriptReadingError('SCRIPT_NOT_FOUND', f'稿件文件不存在或不可读：{a.script}')
        try:
            raw_bytes = script_path.read_bytes()
            script_text = raw_bytes.decode('utf-8-sig')
        except OSError as exc:
            raise ScriptReadingError('SCRIPT_READ_ERROR', f'读取稿件失败：{exc}') from exc

        file_sha256 = hashlib.sha256(raw_bytes).hexdigest()
        paragraphs = extract_paragraphs(script_text)
        script_sha256 = compute_script_sha256(paragraphs)

        allow_latin = []
        for chunk in a.allow_latin:
            for item in chunk.split(','):
                tok = item.strip()
                if tok:
                    allow_latin.append(tok)

        scan_res = scan_script(
            paragraphs,
            use_pypinyin=not a.no_pypinyin,
            allow_latin=allow_latin,
            allow_latin_regex=a.allow_latin_regex,
        )

        prev_json_sha = None
        if a.prev_json:
            prev_path = Path(a.prev_json)
            if not prev_path.is_file():
                raise ScriptReadingError('PREV_JSON_NOT_FOUND', f'--prev-json 文件不存在：{a.prev_json}')
            try:
                with open(prev_path, encoding='utf-8') as f:
                    prev_data = json.load(f)
            except (OSError, json.JSONDecodeError) as exc:
                raise ScriptReadingError('PREV_JSON_INVALID', f'解析 --prev-json 失败：{exc}') from exc
            prev_json_sha = prev_data.get('script_sha256')
            if not isinstance(prev_json_sha, str) or not HEX_SHA_RE.fullmatch(prev_json_sha.strip()):
                raise ScriptReadingError('PREV_JSON_NO_SHA', f'--prev-json 缺少有效 script_sha256 字段：{a.prev_json}')

        table_verification = None
        table_sha = None
        warnings = []
        if a.verify_table:
            table_path = Path(a.verify_table)
            if not table_path.is_file():
                raise ScriptReadingError('TABLE_NOT_FOUND', f'读音表文件不存在或不可读：{a.verify_table}')
            try:
                with open(table_path, encoding='utf-8-sig') as f:
                    table_text = f.read()
            except OSError as exc:
                raise ScriptReadingError('TABLE_READ_ERROR', f'读取读音表失败：{exc}') from exc
            table_res = parse_pronunciation_table(table_text, table_section=a.table_section)
            table_sha = table_res['table_script_sha']
            if a.strict and table_sha is None:
                warnings.append('MISSING_SCRIPT_HASH_HEADER')
            table_verification = verify_table(scan_res, table_res, table_path=a.verify_table)

        hash_mismatches = _check_script_hashes(
            script_sha256,
            expect_sha=a.expect_script_sha,
            prev_json_sha=prev_json_sha,
            table_sha=table_sha,
        )

        all_violations, triggered_violations, gate_passed = evaluate_gates(
            scan_res,
            table_verification,
            fail_on=fail_on,
            hash_mismatches=hash_mismatches,
        )

        gate_summary = dict(Counter(v['code'] for v in triggered_violations))
        rep = {
            'schema_version': 2,
            'script': a.script,
            'script_sha256': script_sha256,
            'file_sha256': file_sha256,
            'pypinyin_skipped': scan_res['pypinyin_skipped'],
            'thresholds': {
                'allow_latin': allow_latin,
                'allow_latin_regex': list(a.allow_latin_regex),
                'fail_on': fail_on,
            },
            'polyphones': scan_res['polyphones'],
            'common_skipped': scan_res['common_skipped'],
            'erhua': scan_res['erhua'],
            'classical': scan_res['classical'],
            'same_script_multi_reading': scan_res['same_script_multi_reading'],
            'high_risk_constructions': [
                {k: v for k, v in h.items() if k != 'mandatory_single'}
                for h in scan_res['high_risk_constructions']
            ],
            'non_zh_leaks': scan_res['non_zh_leaks'],
            'table_verification': table_verification,
            'warnings': warnings,
            'gate_summary': gate_summary,
            'gate_violations': triggered_violations,
            'gate_passed': gate_passed,
        }

        if a.json:
            with open(a.json, 'w', encoding='utf-8') as f:
                json.dump(rep, f, ensure_ascii=False, indent=1)
        if a.md:
            with open(a.md, 'w', encoding='utf-8') as f:
                f.write(_render_markdown(rep))

        summary_line = (
            f"多音字 {sum(x['n'] for x in rep['polyphones'])} 处（{len(rep['polyphones'])} 组），"
            f"同稿双读 {len(rep['same_script_multi_reading'])} 字，"
            f"高危构式 {len(rep['high_risk_constructions'])} 处，"
            f"儿化风险 {len(rep['erhua'])} 处，"
            f"文言/篇名 {len(rep['classical'])} 处，"
            f"非中文泄漏 {len(rep['non_zh_leaks'])} 处"
        )
        print(summary_line)
        if fail_on:
            if gate_passed:
                print(f'门禁通过（PASS，已启用：{",".join(fail_on)}）')
            else:
                print(f'门禁拦截（FAIL，命中 {len(triggered_violations)} 条违规）：', file=sys.stderr)
                for v in triggered_violations:
                    print(f"  - [{v['code']}] {v['p']} {v['item']}: {v['detail']}", file=sys.stderr)
                return 1
        return 0
    except ScriptReadingError as exc:
        print(f'错误 [{exc.code}]: {exc.message}', file=sys.stderr)
        return 2


if __name__ == '__main__':
    sys.exit(main())
