# 生成旁白节奏表初稿（给 pace.py 用；编导再按语气手改）。2026-10-29 起。
# 用法：python pace_plan.py <工程根> <源版本> <参数.json> <输出节奏表.json>
# 参数（每期写在 production/pace_params.json，数字都是参考值，理由写在 _why 里，可改）：
#   base_rate  正文目标纯语速（字/秒，不含 ≥0.2 s 的停顿）；open  开头提速 [[到第几秒, 倍率], ...]，中间线性过渡；
#   role       各语气相对 base 的倍率；pause  各级停顿秒数；para_end 段末停顿（designed: {段: 秒} 是编导设计的悬念/小结停顿）；smooth 相邻句平滑权重
# 小句 = 原稿按标点切开；语速按“句”（到 。？！）定，同一句里的小句同速，避免句内忽快忽慢。
import json, sys, re
R = sys.argv[1].rstrip('\\/') + '/'; SRC = sys.argv[2]; P = json.load(open(sys.argv[3], encoding='utf-8')); OUT = sys.argv[4]
V = R + 'review/v1/'
W = json.load(open(V + f'words_{SRC}.json', encoding='utf-8'))
LINES = json.load(open(R + 'drafts/读音/tts_lines.json', encoding='utf-8'))
H = re.compile(r'[一-鿿0-9A-Za-z]')
QUOTES = []
try:
    for l in open(R + 'production/S3_原文清单.md', encoding='utf-8'):
        c = [x.strip() for x in l.split('|')]
        if len(c) > 3 and c[1].startswith('P') and len(c[2]) > 4: QUOTES.append(re.sub(r'[^一-鿿]', '', c[2]))
except OSError: pass
def is_quote(s):
    h = re.sub(r'[^一-鿿]', '', s)
    return len(h) >= 3 and any(h in q for q in QUOTES)
# 语气判定（初稿规则，编导可在输出里改 role）
CFG = {}
try: CFG = json.load(open(V + f'narr_cfg_{SRC}.json', encoding='utf-8'))
except OSError: pass
STORY = {l['id'] for l in LINES} - set(CFG.get('slow', [])) - set(CFG.get('host', []))   # 编导脚本里的段落性质：既不是落点/原文也不是主持表态的，就是故事段
def role(sent, k, first_in_para):
    s = sent.strip()
    if is_quote(s): return '原文'
    if re.match(r'^第[一二三四五六七八九十]+条', s) or re.match(r'^(好，)?[一二三四五六七八九十]+条讲完了', s): return '报条目'
    if s.endswith('？'): return '设问'
    if re.match(r'^(结果|所以|就是说|说白了|这就是|这才是|这叫)', s): return '落点'
    if re.match(r'^(你想想|你看|你算算|好，|比方说|举个例子)', s): return '口语'
    return '叙述·故事' if k in STORY else '叙述'
units = []
for l in LINES:
    k = l['id']
    if k not in W: continue
    sents = [x for x in re.findall(r'[^。？！]*[。？！]?', l['script']) if x.strip()]
    for si, s in enumerate(sents):
        rl = role(s, k, si == 0)
        parts = [x for x in re.findall(r'[^，。？！：；、]*[，。？！：；、]?', s) if x.strip()]
        for pi, p in enumerate(parts):
            n = len(H.findall(p))
            if n == 0: continue
            # 原稿里“原话是，XXX”：引号前的“是，”后停一下
            units.append(dict(k=k, text=p, n=n, sent=len([u for u in units if u.get('last')]), role=rl if not (rl != '原文' and is_quote(p)) else '原文', last=(pi == len(parts) - 1), end=p[-1] if p[-1] in '，。？！：；、' else ''))
# 时间轴估计（用源旁白的累计时长近似，用来套开头提速曲线）
t = P.get('lead', 0.4); base = P['base_rate']
def open_mult(t):
    pts = P['open']; prev = (0.0, pts[0][1])
    for x, m in pts:
        if t <= x: return prev[1] + (m - prev[1]) * ((t - prev[0]) / max(1e-6, x - prev[0]))
        prev = (x, m)
    return pts[-1][1]
# 每句一个倍率：开头曲线 × 语气倍率，再相邻平滑（原文、报条目这种刻意的慢不被平滑掉太多）
sent_ids = sorted(set(u['sent'] for u in units)); S = {}
for sid in sent_ids:
    us = [u for u in units if u['sent'] == sid]; n = sum(u['n'] for u in us)
    S[sid] = dict(n=n, role=us[0]['role'] if all(u['role'] == us[0]['role'] for u in us) else ('原文' if any(u['role'] == '原文' for u in us) else us[0]['role']), t=t)
    t += n / base + sum(0.3 for u in us)
LEN = P.get('length', {})   # 句子长短：长句一口气带过、短句一字一顿（说话的自然规律）
def len_mult(n):
    if n >= LEN.get('long', 99): return LEN.get('long_m', 1.0)
    if n <= LEN.get('short', 0): return LEN.get('short_m', 1.0)
    return 1.0
for sid in sent_ids: S[sid]['m'] = open_mult(S[sid]['t']) * P['role'].get(S[sid]['role'], 1.0) * (len_mult(S[sid]['n']) if S[sid]['role'] not in ('原文',) else 1.0)
SENTTXT = {}
for u in units: SENTTXT[u['sent']] = SENTTXT.get(u['sent'], '') + u['text']
OV = P.get('overrides', [])   # [{"match": 句子里的一段字, "role": 改语气, "mult": 直接给倍率, "pause": 句后停顿}]
for o in OV:
    hit = [sid for sid in sent_ids if o['match'] in SENTTXT[sid]]
    if len(hit) != 1: raise SystemExit(f'overrides 匹配到 {len(hit)} 句：{o["match"]}')
    sid = hit[0]
    if 'role' in o: S[sid]['role'] = o['role']; S[sid]['m'] = open_mult(S[sid]['t']) * P['role'].get(o['role'], 1.0)
    if 'mult' in o: S[sid]['m'] = open_mult(S[sid]['t']) * o['mult']
    S[sid]['ov'] = o
sm = P.get('smooth', 0.25); ms = [S[s]['m'] for s in sent_ids]
for j, sid in enumerate(sent_ids):
    if S[sid]['role'] in ('原文',) or 'ov' in S[sid]: continue   # 刻意的慢（原文、编导手改的句）不被平滑掉
    a = ms[j - 1] if j > 0 else ms[j]; b = ms[j + 1] if j + 1 < len(ms) else ms[j]
    S[sid]['m'] = ms[j] * (1 - 2 * sm) + a * sm + b * sm
# 停顿
PZ = P['pause']; ids = [l['id'] for l in LINES if l['id'] in W]
for j, u in enumerate(units):
    s = S[u['sent']]
    if s['role'] == '原文' and u['role'] != '原文':   # 原文句里的引出语（“韩非的原话是这么说的，”）按叙述速度，只有原文本身放慢
        u['role'] = '引出'; u['rate'] = round(base * open_mult(s['t']) * P['role'].get('叙述', 1.0), 3)
    else:
        u['role'] = s['role'] if u['role'] != '原文' else '原文'; u['rate'] = round(base * s['m'], 3)
    nxt = units[j + 1] if j + 1 < len(units) else None
    if nxt is None: u['pause'] = P.get('tail', 1.5); continue
    if nxt['k'] != u['k']:
        u['pause'] = P['para_end'].get('designed', {}).get(u['k'], P['para_end']['default']); continue
    e = u['end']
    if e in '，、': p = PZ['comma']
    elif e in '：；': p = PZ['colon']
    elif e == '？': p = PZ['question']
    elif e in '。！': p = PZ['period']
    else: p = PZ['comma']
    if nxt['role'] == '原文' and u['role'] != '原文': p = max(p, PZ['before_quote'])
    if u['role'] == '原文' and nxt['role'] != '原文': p = max(p, PZ['after_quote'])
    if nxt['role'] == '落点' and u['last']: p = max(p, PZ['before_punch'])
    if u['role'] == '报条目' and u['last']: p = max(p, PZ['after_heading'])
    if u['text'].rstrip('，').endswith(('呢', '吗', '怎么着')) and e in '，': p = max(p, PZ['question'] * 0.8)   # “什么意思呢，”“你猜怎么着，”：句中的小问，停一下再答
    for o in P.get('unit_pause', []):
        if o['match'] in u['text'] and o.get('k', u['k']) == u['k']: p = o['pause']
    ov = S[u['sent']].get('ov')
    if ov and 'pause' in ov and u['last']: p = ov['pause']
    u['pause'] = p
json.dump(dict(_说明='pace_plan.py 初稿；rate=目标纯语速（字/秒），pause=句后停顿（秒）；role 可手改后重跑 pace.py', params=P, lead=P.get('lead', 0.4), tail=P.get('tail', 1.5),
               units=[{k: u[k] for k in ('k', 'sent', 'text', 'n', 'role', 'rate', 'pause')} for u in units]), open(OUT, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print('units', len(units), 'sents', len(sent_ids), 'quotes', len(QUOTES))
