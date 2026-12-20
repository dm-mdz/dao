"""把 AI 挑的选镜补全：先放已挑的（保持顺序和备注），后面按候选图顺序补上同段其余候选，作为剪辑表的备选。
剔除：带台标；古代段里的清代镜头（中国通史 088 集以后，官帽、服饰一眼穿帮）；古代段里的现代镜头；现代段里的古代镜头。
用法：python pickext.py <工程根> <picks 文件名>   → 原地补全，原文件另存 *_AI挑.json"""
import json, sys, re, shutil
R = sys.argv[1].rstrip('\\/') + '/'; PF = R + 'production/' + sys.argv[2]
C = json.load(open(R + 'review/cands/cands.json', encoding='utf-8'))
NEED = json.load(open(R + 'production/画面需求_v1.json', encoding='utf-8'))
P = json.load(open(PF, encoding='utf-8'))
shutil.copyfile(PF, PF.replace('.json', '_AI挑.json'))
import os as _o, sys as _s; _s.path.insert(0, _o.path.dirname(_o.path.dirname(_o.path.abspath(__file__)))); from paths import P as VP   # 本机路径只从 qi/private/config/<电脑名>.json 读
VID = json.load(open(VP('videos_index'), encoding='utf-8'))
LEAF = _o.path.basename(R.rstrip('\\/'))   # 按工程文件夹名比（Z: 和 D: 两种盘符写法都对得上）
def other_ep(c):   # 本地入库的图库原片放在各期 source 里：补备选只补本期自己下的，别的期下的要用就让 AI 明挑（避免相邻两期出现同一个镜头）
    if c.get('source') != '现代实拍图库': return False
    loc = (VID.get(c['md5']) or {}).get('local') or ''
    return LEAF not in loc.replace('/', '\\').split('\\')
def bad(c, modern):
    if other_ep(c): return '别期素材'
    if c.get('verdict') == 'bad': return '标差'   # 镜头库里标了“差”的（成片 OCR 查出烧录字、重复素材等）
    if c.get('logo') and c.get('source') != '现代实拍图库': return 'logo'   # 本地入库的图库原片（新片场会员下载、Pexels）没有台标；镜头库的台标检测对固定机位会误报（实测 37 条里 30 条报“有台标”）
    if modern != (c.get('series') in ('新片场', 'Pexels')): return '古今'   # 与 cands.py 的 MODERN 一致
    m = re.match(r'(\d{3})\.', c.get('title', ''))
    if not modern and m and int(m.group(1)) >= 88: return '清代'
    return None
stat = {}
for p, items in NEED.items():
    if p.startswith('_') or p not in P: continue
    rows = []
    for it in items:
        if it.get('kind') not in ('broll', 'modern'): continue
        for q in it['q']: rows.append((q, it['kind'] == 'modern'))
    have = {x[0] for x in P[p]}; add = 0; drop = 0
    for ri, (q, modern) in enumerate(rows):
        for ci, c in enumerate(C.get(f'{p}|{q}', [])):
            key = f'R{ri}/{ci}'
            if key in have: continue
            if bad(c, modern): drop += 1; continue
            P[p].append([key, '补：候选顺序']); have.add(key); add += 1
    stat[p] = (len(P[p]) - add, add, drop)
P['_说明'] = P.get('_说明', '') + ' 2026-10-28 19:4x 用 pickext.py 补全备选（先 AI 挑的，后候选顺序；剔台标、古代段的清代镜头、古今不符）。'
json.dump(P, open(PF, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print({k: v for k, v in stat.items()})
