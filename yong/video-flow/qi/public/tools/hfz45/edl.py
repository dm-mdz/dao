# 剪辑表（006/007 共用）：全屏图形窗口（events.json）优先 → 主持人块（plan：从某段某句到某段某句，按停顿切 1–4 镜，全/中/近相邻换档、镜内不推）
# → 其余时间铺 B-roll（按句子边界切 2.2–5 s 一镜，按段取 AI 看图挑好的镜头 picks；自动取镜不重复用同一镜头，防止凑数；
#   picks 备注写“回切：理由”的镜头是有意回切，即使前面用过也放行，理由写进剪辑表（用户 2026-10-29 定））。
# 用法：python edl.py <工程根> <ver> <picks.json> <videos.json> → review/v1/edl_<ver>.json
import json, sys, re, os, glob
R = sys.argv[1].rstrip('\\/') + '/'; VER = sys.argv[2]; PK = json.load(open(sys.argv[3], encoding='utf-8')); VID = json.load(open(sys.argv[4], encoding='utf-8')); FR = 30
W = json.load(open(R + f'review/v1/words_{VER}.json', encoding='utf-8'))
T = json.load(open(R + f'review/v1/narr_timing_{VER}.json', encoding='utf-8')); ST = T['ST']; END = T['END']
EV = json.load(open(R + 'fx/G_v1/ae/events.json', encoding='utf-8'))
PLAN = json.load(open(R + 'production/plan_v1.json', encoding='utf-8'))
NEED = json.load(open(R + 'production/画面需求_v1.json', encoding='utf-8'))
C = json.load(open(R + 'review/cands/cands.json', encoding='utf-8'))
SC = {l['id']: l['script'] for l in json.load(open(R + 'drafts/读音/tts_lines.json', encoding='utf-8'))}
ARI = {it['id']: it for it in json.load(open(R + '../../共用素材/A-roll动作库/动作索引.json', encoding='utf-8'))['items']}
HAN = re.compile(r'[一-鿿0-9A-Za-z]')
def at(k, s, end=False):
    if s is None: return ST[k]['t1'] if end else ST[k]['t0']
    cs = ''.join(c for _, _, c in W[k]); i = cs.index(s); return W[k][i + len(s) - 1][1] if end else W[k][i][0]
# 句读边界：原稿标点后一个字的起点（停顿处）；记录停顿长度
BND = []
for k in ST:
    s = SC[k]; ws = W[k]; n = 0
    for ch in s:
        if HAN.match(ch): n += 1
        elif ch in '，。？！：；、' and 0 < n < len(ws):
            gap = ws[n][0] - ws[n - 1][1]; BND.append((round((ws[n - 1][1] + ws[n][0]) / 2, 3), ch, gap, k))
    BND.append((round(ST[k]['t1'] + 0.05, 3), '¶', 0.5, k))
BND.sort()
def para_at(t):
    best = None
    for k, v in ST.items():
        if v['t0'] - 0.7 <= t: best = k
    return best or 'P01'
# ---- 1. 图形
iv = []
for g, v in EV.items():
    a, b = max(0.0, v['span'][0]), min(END, v['span'][1]); iv.append(dict(kind='gfx', gfx=g, t0=a, t1=b, p=para_at((a + b) / 2)))
iv.sort(key=lambda x: x['t0'])
for x, y in zip(iv, iv[1:]):
    if x['t1'] > y['t0']: x['t1'] = y['t0']
# ---- 2. 主持人
FRAMES = ['W', 'M', 'C']; hosts = []; USED_H = {}
POOL = ['AR001', 'AR052', 'AR045', 'AR016', 'AR012', 'AR005', 'AR015', 'AR018', 'AR025', 'AR036', 'AR013', 'AR017', 'AR019', 'AR022', 'AR026', 'AR011', 'AR055', 'AR008']
GU = {}   # 全片用量：顶替时选用得最少的（006 v1 自审：AR001 被反复顶上 12 次，同一个动作看多了重复）
MAXS = 3.85   # 一条动作片可用约 3.9 s；超过就要放慢，库里建议不低于 0.9 倍（006 v1 8:53 放到 0.86）
def kwmin(kw): n = len(''.join(kw or [])); return max(2.0, n / 5 + 0.6) + 0.2   # 关键词按字数留读的时间（用户 10-26 评审：1:37.9 字太快看不清）；+0.2：叠层比镜头晚 0.15 s 出、早 0.05 s 收（007 v1.1 字幕检查发现 1.8 s）
HSP = PLAN.get('host_speed', {})   # 2026-10-29：主持人动作按段提速（旁白开头加快后，用户“开头A-roll动作慢了”）：{段: 倍率}，默认 1.0
for hb in PLAN['host']:
    hs = float(HSP.get(hb['a'][0], 1.0)); mx = MAXS / hs   # 提速后一条动作片能撑的时长变短
    a = at(hb['a'][0], hb['a'][1]) - (0.12 if hb['a'][1] is None else 0.05); b = at(hb['b'][0], hb['b'][1], end=hb['b'][1] is None) + (0.25 if hb['b'][1] is None else -0.05)
    if hb['b'][1] is not None: b = at(hb['b'][0], hb['b'][1]) - 0.05
    for g in iv:   # 图形优先
        if g['t0'] < b and g['t1'] > a:
            if g['t0'] <= a: a = g['t1']
            else: b = min(b, g['t0'])
    if b - a < 1.0: print('host too short', hb['a'], round(b - a, 2)); continue
    n = len(hb['shots']); cuts = [a]
    for j in range(1, n):   # 目标均分点附近、停顿最长的句读处
        tgt = a + (b - a) * j / n; cand = [x for x in BND if cuts[-1] + 1.2 < x[0] < b - 1.2 and abs(x[0] - tgt) < (b - a) / n * 0.45]
        cuts.append(max(cand, key=lambda x: x[2] - 0.3 * abs(x[0] - tgt))[0] if cand else tgt)
    cuts.append(b); prev = None
    shots = [list(x) for x in hb['shots']]
    for _ in range(30):   # 镜头长度再平衡：带关键词的第一镜不短于 kwmin，每镜不超过 MAXS，每镜不短于 1.2 s
        d = [cuts[j + 1] - cuts[j] for j in range(len(shots))]; moved = False
        if hb.get('kw') and len(shots) > 1 and d[0] < kwmin(hb['kw']) - 0.01 and d[1] > 1.21:
            cuts[1] += min(kwmin(hb['kw']) - d[0], d[1] - 1.2); moved = True
        for j in range(len(shots)):
            d = [cuts[k + 1] - cuts[k] for k in range(len(shots))]
            if d[j] > mx + 0.01:
                if j + 1 < len(shots) and d[j + 1] < mx - 0.1: cuts[j + 1] -= min(d[j] - mx, mx - d[j + 1]); moved = True
                elif j > 0 and d[j - 1] < mx - 0.1 and not (j - 1 == 0 and hb.get('kw') and d[0] - min(d[j] - mx, mx - d[j - 1]) < kwmin(hb['kw'])): cuts[j] += min(d[j] - mx, mx - d[j - 1]); moved = True
        if not moved: break
    d = [cuts[j + 1] - cuts[j] for j in range(len(shots))]
    if hb.get('kw') and len(shots) > 1 and d[0] < kwmin(hb['kw']) - 0.01:   # 还不够：把第二镜并进第一镜（同一条动作接着用）
        del shots[1]; del cuts[1]
        if len(shots) > 1 and shots[1][1] == shots[0][1]: shots[1][1] = next(f for f in FRAMES if f != shots[0][1] and (len(shots) < 3 or f != shots[2][1]))
        print('kw 镜并镜', hb['a'], round(cuts[1] - cuts[0], 2))
    pool = [x[0] for x in shots if x[0]] + sorted([x for x in POOL if x not in [y[0] for y in shots]], key=lambda x: (GU.get(x, 0), POOL.index(x)))
    for j, (ar, fr) in enumerate(shots):
        t0, t1 = cuts[j], cuts[j + 1]; need = t1 - t0
        if ar is None and (j == 0 or prev is None):   # 2026-10-28：块的第一镜写 null = 自动取全片用量最少的动作（plan 不必每块手填动作编号）
            ar = min([x for x in pool if x not in USED_H.get(hb['a'][0], set()) and (not prev or x != prev['ar'])], key=lambda x: (GU.get(x, 0), pool.index(x))); inn = 0.1
        elif ar is None:
            ar = prev['ar']; inn = prev['out']
            if inn + need * hs > ARI[ar]['duration'] - 0.1:      # 同一条片子不够长：换下一条动作
                ar = min([x for x in pool if x != prev['ar'] and x not in USED_H.get(hb['a'][0], set())], key=lambda x: (GU.get(x, 0), pool.index(x))); inn = 0.1
        else:
            inn = 0.1
            if ar in USED_H.get(hb['a'][0], set()) or (prev and ar == prev['ar']):
                ar = next(x for x in pool if x not in USED_H.get(hb['a'][0], set()) and (not prev or x != prev['ar']))
        USED_H.setdefault(hb['a'][0], set()).add(ar)
        if inn > 0.2 or j == 0 or ar != prev['ar']: GU[ar] = GU.get(ar, 0) + (0 if inn > 0.2 else 1)
        st = ARI[ar]['status']
        if not st.startswith(('顺滑', '可用')): raise SystemExit(f'{ar} 状态 {st}')
        if j > 0 and fr == prev['framing']: raise SystemExit(f'{hb["a"]} 相邻同景别')   # 只查同一块里相邻两镜（块之间隔着补充画面）
        L = ARI[ar]['duration']; sp = hs
        if inn + need * hs > L - 0.1:
            sp = (L - 0.1 - inn) / need
            if sp < 0.9: print('WARN host clip short', hb['a'], ar, round(inn, 2), round(need, 2), round(sp, 2)); sp = max(sp, 0.6)
        seg = dict(kind='host', p=para_at((t0 + t1) / 2), t0=t0, t1=t1, ar=ar, inn=round(inn, 3), framing=fr, speed=round(min(hs, sp), 4), out=inn + need * min(hs, sp), kw=hb.get('kw') if j == 0 else None)
        hosts.append(seg); prev = seg
# ---- 3. B-roll：其余空隙
occ = sorted(iv + hosts, key=lambda x: x['t0'])
gaps = []; t = 0.0
for o in occ:
    if o['t0'] > t + 0.05: gaps.append((t, o['t0']))
    t = max(t, o['t1'])
if END > t + 0.05: gaps.append((t, END))
LEND = PLAN.get('lend', {})
def qlist(p):
    return [q for b in NEED.get(p, []) if b['kind'] in ('broll', 'modern') for q in b['q']]
def resolve(p, ref):
    if ':' in ref: p, ref = ref.split(':')      # 跨段借镜：'P13:R1/1'（按画面内容人工指定，2026-10-26 自审后加）
    r, c = ref.split('/'); q = qlist(p)[int(r[1:])]; return C[f'{p}|{q}'][int(c)]
ptr = {}; used = set(); brolls = []; MISS = []
# 2026-10-29（用户定）：避免没有理由的重复；有意回切（同一故事回头讲、同一人物再出现、前后呼应）在 picks 备注写“回切：理由”，放行。
def is_back(note): return str(note).startswith('回切')
BACKUSED = set()   # 每条回切只放行一次，防止回切镜头被循环取用变成凑数
for _k, _lst in PK.items():
    if _k.startswith('_'): continue
    for _ref, _note in _lst:
        if is_back(_note) and len(str(_note)[2:].strip(' ：:，,')) < 2:
            sys.exit(f'{_k} {_ref}：写了“回切”但没写理由，格式“回切：理由”')
# 2026-10-28：pickext 补进来的备选（备注以“补”开头）不许抢任何段 AI 亲手挑的镜头——否则前面段的备选会把后面段专门挑的镜头先用掉（009 实测 P07 的备选吃掉了 P10、P16 挑的现代镜头）
RESERVED = set()
for _k, _lst in PK.items():
    if _k.startswith('_'): continue
    for _ref, _note in _lst:
        if not str(_note).startswith('补'):
            _x = resolve(_k, _ref); RESERVED.add((_x['md5'], _x['idx']))
ANC_SERIES = ('中国古代史180集', '中国通史100集', '纪录片中国')   # 和 cands.py 的 ANC 一致：这些系列算古代，其余（新片场、Pexels、本地图库）算现代
def era(x): return 'old' if str(VID.get(x['md5'], {}).get('series', '')).startswith(ANC_SERIES) else 'new'
def nextpick(p, need, want=None):
    if want:   # 按这句该是古代还是现代取镜；本段没有对得上的再放宽
        r = nextpick_(p, need, want)
        if r: return r
        print('ERA 放宽', p, want, round(need, 2))
    return nextpick_(p, need, None)
def nextpick_(p, need, want):
    order = [p]; k = p
    while k in LEND: k = LEND[k]; order.append(k)
    for k in order:   # 2026-10-28：只在本段和 plan 里明写的 lend 段里找（Codex 测试 F13：原来会遍历全片别的段，破坏古今不混、同一故事同组人物）
        lst = PK.get(k, []); i0 = ptr.get(k, 0)
        for d in range(len(lst)):
            i = (i0 + d) % len(lst); ref, note = lst[i]
            if (k, i) in ANCH_IDX: continue   # 钉在某句上的镜头只在那一句用
            x = resolve(k, ref)
            if want and era(x) != want: continue
            if is_back(note):
                if (k, i) in BACKUSED: continue
            elif (x['md5'], x['idx']) in used: continue
            if str(note).startswith('补') and (x['md5'], x['idx']) in RESERVED: continue
            have = x['t1'] - x['t0'] - 0.3
            if have / need < 0.85: continue
            ptr[k] = i + 1; used.add((x['md5'], x['idx']))
            if is_back(note): BACKUSED.add((k, i))
            return k, ref, note, x
    return None
# 2026-10-29（008/009 S6 独立复查）：挑镜备注里写“@旁白短语”，这条镜头就钉在那一句开头（同时加切点）；
#   原来按列表顺序往空位里填、不看句子，古今会落错句、挑好的短镜头会被补位镜头顶掉。
ANCH = {}   # 切点时间 → (段, 列表序号, ref, note)
ANCH_IDX = set()
for _k, _lst in PK.items():
    if _k.startswith('_'): continue
    for _i, (_ref, _note) in enumerate(_lst):
        _m = re.search(r'@([^\s@，,；;）)]+)', str(_note))
        if not _m: continue
        try: _ta = round(at(_k, _m.group(1)) - 0.05, 3)   # 短语在本段旁白里找（借别段的镜头也一样）
        except ValueError: sys.exit(f'{_k} {_ref} 的锚点“{_m.group(1)}”在旁白里找不到（逐字时间里没有这几个字）')
        ANCH[_ta] = (_k, _i, _ref, _note); ANCH_IDX.add((_k, _i))
FORCED = sorted([at(p, ph) - 0.05 for p, ph in PLAN.get('bcut', [])] + list(ANCH))
# 2026-10-29：同一段里有古有今时，钉住的镜头同时定了“从这句起是古代还是现代”，没钉的空位按这条时间线取同年代的镜头
ERA_T = sorted((ta, v[0], era(resolve(v[0], v[2]))) for ta, v in ANCH.items())
def era_at(p, t):
    e = [x[2] for x in ERA_T if x[1] == p and x[0] <= t + 0.15]
    if e: return e[-1]
    f = [x[2] for x in ERA_T if x[1] == p]
    return f[0] if f else None   # 人工指定的 B-roll 切点（画面要跟着旁白换：如“南门外面有头小黄牛”）
g2 = []
for a, b in gaps:
    fs = [t for t in FORCED if a + 1.0 < t < b - 1.0]
    for x, y in zip([a] + fs, fs + [b]): g2.append((x, y))
gaps = g2
for a, b in gaps:
    d = b - a
    if d < 1.2:   # 太短的空隙：让旁边的主持人镜头补上，否则并给前一个 B-roll
        nx = next((h for h in hosts if abs(h['t0'] - b) < 0.02), None); pv = next((h for h in hosts if abs(h['t1'] - a) < 0.02), None)
        if nx: nx['t0'] = a; continue
        if pv: pv['t1'] = b; continue
        if brolls and abs(brolls[-1]['t1'] - a) < 0.02: brolls[-1]['t1'] = b; continue
        pg = next((g for g in iv if abs(g['t1'] - a) < 0.02), None)
        if pg: pg['t1'] = b; continue      # 图形多停一会儿（回写 events.json 的 span，AE 按新长度建）
    n = max(1, round(d / 3.6)); cuts = [a]
    for j in range(1, n):
        tgt = a + d * j / n; cand = [x for x in BND if cuts[-1] + 2.0 < x[0] < b - 2.0 and abs(x[0] - tgt) < d / n * 0.4]
        cuts.append(max(cand, key=lambda x: x[2] - 0.3 * abs(x[0] - tgt))[0] if cand else tgt)
    cuts.append(b)
    slots = [(cuts[j], cuts[j + 1]) for j in range(n)]
    while slots:
        t0, t1 = slots.pop(0); p = para_at((t0 + t1) / 2)
        ak = min((ta for ta in ANCH if ANCH[ta] is not None and t0 - 0.15 <= ta < max(t0 + 0.15, t1 - 0.5)), default=None)   # 锚点离空隙边上不到 1 秒时不单独切，就落在这个空位
        r = None
        if ak is not None:   # 钉在这一句的镜头：比空位短就只占它自己的长度，剩下的再取下一条
            k, _i, ref, note = ANCH[ak]; ANCH[ak] = None; x = resolve(k, ref); have = x['t1'] - x['t0'] - 0.3
            if (x['md5'], x['idx']) in used and not is_back(note):   # 钉住的镜头前面已经用过、又没写回切理由：不重复用，按年代另取
                print('ANCHOR 重复（没写回切理由，不用）', k, ref)
            else:
                if have < (t1 - t0) * 0.85:   # 镜头比空位短：最多放慢到 0.85，剩下的时间交给后面
                    t_end = t0 + have / 0.85 * 0.98 if (t1 - t0) - have < 1.2 else t0 + have
                    left = t1 - t_end
                    if left >= 1.2: slots.insert(0, (t_end, t1)); t1 = t_end
                    elif slots: slots[0] = (t_end, slots[0][1]); t1 = t_end   # 剩下不到 1.2 秒：并进后一个空位
                    # 再短就不切（这一条会被标 SHORT，S6 关口列出来判断）
                used.add((x['md5'], x['idx'])); r = (k, ref, note, x)
        if r is None:
            r = nextpick(p, t1 - t0, era_at(p, t0))
        if not r and t1 >= END - 0.01 and t1 - t0 < 2.5: print('片尾零头不铺 B-roll（主持人延到片尾）', round(t0, 2)); continue
        if not r: MISS.append(dict(p=p, t0=round(t0, 2), dur=round(t1 - t0, 2))); print('NO PICK', p, round(t0, 2), round(t1 - t0, 2)); continue
        k, ref, note, x = r; v = VID[x['md5']]
        brolls.append(dict(kind='broll', p=p, t0=t0, t1=t1, src_p=k, ref=ref, note=note, back=is_back(note), md5=x['md5'], idx=x['idx'], st0=x['t0'], st1=x['t1'], sub=x['sub'], series=v['series'], title=v['title'], src=v['local'], fps=v['fps'], w=v['w'], h=v['h']))
_left = [v for v in ANCH.values() if v is not None]
if _left: print('ANCHOR 没用上（锚点落在图形或主持人里）', [(a, b, c) for a, _, b, c in _left])
if MISS:   # 缺镜头会在画面上留空：一次列全，停下补选镜（plan 的 picks 或 lend），不静默往下拉长别的镜头
    json.dump(MISS, open(R + f'review/v1/edl_missing_{VER}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
    sys.exit(f'缺镜头 {len(MISS)} 处，见 review/v1/edl_missing_{VER}.json：补选镜后重跑 edl')
segs = sorted(iv + hosts + brolls, key=lambda s: s['t0'])
if len(segs) > 1 and segs[-1]['kind'] == 'broll' and segs[-2]['kind'] == 'host' and END - segs[-1]['t0'] < 2.5:
    segs.pop()   # 片尾告别后的零头不切 B-roll，主持人镜头延到片尾
for x, y in zip(segs, segs[1:]): x['t1'] = y['t0']
segs[0]['t0'] = 0.0; segs[-1]['t1'] = END
for s in segs: s['f0'] = int(round(s['t0'] * FR)); s['f1'] = int(round(s['t1'] * FR))
for x, y in zip(segs, segs[1:]): y['f0'] = x['f1']
segs = [s for s in segs if s['f1'] > s['f0']]
# 2026-10-29（S6 独立复查）：主持人段被延长（并短空隙、片尾零头）以后，再核一次动作素材够不够长；不够就从不够处切开，接一条别的动作（换景别）
_out = []
for s in segs:
    _out.append(s)
    while s['kind'] == 'host':
        L = ARI[s['ar']]['duration']; avail = (L - 0.1 - s['inn']) / s['speed']; need = (s['f1'] - s['f0']) / FR
        if avail >= need - 1.0 / FR: break
        slow = (L - 0.1 - s['inn']) / need
        if slow >= s['speed'] * 0.95:   # 放慢不到 5%：这一条稍微放慢补上（差几帧切出来的镜头太碎）
            s['speed'] = round(slow, 4); print('host 素材差一点，放慢补足', s['p'], s['ar'], s['speed']); break
        cut = s['f1'] - int(max(need - avail + 1.0 / FR, min(1.5, need / 2)) * FR)   # 后一镜至少 1.5 秒（块短时对半分），不在块尾接一个闪一下的短镜（S6 独立复查第 2 轮）
        if cut - s['f0'] < 15: raise SystemExit(f"{s['p']} 主持人 {s['ar']} 素材太短，补不上")
        nb = _out[-2]['framing'] if len(_out) > 1 and _out[-2]['kind'] == 'host' else None
        fr2 = next(f for f in FRAMES if f != s['framing'] and f != nb)
        ar2 = min([x for x in POOL if x != s['ar'] and ARI[x]['status'].startswith(('顺滑', '可用')) and ARI[x]['duration'] - 0.2 >= (s['f1'] - cut) / FR * s['speed']] or [x for x in POOL if x != s['ar']], key=lambda x: (GU.get(x, 0), POOL.index(x)))
        GU[ar2] = GU.get(ar2, 0) + 1
        s2 = dict(s, ar=ar2, inn=0.1, framing=fr2, kw=None, f0=cut); s['f1'] = cut; s['t1'] = cut / FR; s2['t0'] = cut / FR
        print('host 素材不够，切开接一镜', s['p'], s['ar'], '→', ar2, round(s2['t0'], 2), round((s2['f1'] - cut) / FR, 2))
        _out.append(s2); s = s2
segs = _out
for s in segs:
    if s['kind'] != 'broll': continue
    need = (s['f1'] - s['f0']) / FR; a, b = s['st0'] + 0.15, s['st1'] - 0.15; have = b - a; sp = min(1.0, have / need)
    if sp < 0.85: print('SHORT', s['p'], s['ref'], round(have, 2), round(need, 2))
    sp = max(sp, 0.85); src_len = need * sp; inn = a + max(0.0, (have - src_len) * 0.35)
    s.update(inn=round(inn, 3), speed=round(sp, 4), src_len=round(src_len, 3))
for s in segs:
    if s['kind'] == 'gfx': EV[s['gfx']]['span'] = [round(s['f0'] / FR, 4), round(s['f1'] / FR, 4)]
json.dump(EV, open(R + 'fx/G_v1/ae/events.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
json.dump(dict(END=END, segs=segs), open(R + f'review/v1/edl_{VER}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
from collections import Counter
print(len(segs), Counter(s['kind'] for s in segs), {k: round(sum((s['f1'] - s['f0']) / FR for s in segs if s['kind'] == k), 1) for k in ('gfx', 'host', 'broll')})
BK = [(s['p'], round(s['t0'], 2), s['note']) for s in segs if s.get('back')]
if BK: print('回切', len(BK), BK)
print('shortest', sorted(((s['f1'] - s['f0']) / FR, s['kind'], s['p']) for s in segs)[:6])
