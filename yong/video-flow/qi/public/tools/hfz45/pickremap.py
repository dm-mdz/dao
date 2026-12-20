"""镜头库新入库后重跑了 cands（候选顺序会变），把选镜表里的 R行/列 引用按镜头本身（md5+镜头号）对到新候选上；找不到的去掉并列出。
可选再给一份新增选镜（AI 看新候选图挑的），插到对应段的最前面（先用）。
用法：python pickremap.py <工程根> <picks 文件名> <旧 cands.json> [新增选镜.json] [基底选镜.json]
  新增选镜.json：{"P07": [["@pexels_7593891|0", "备注"], ["R0/0", "备注"], ...], ...}；'@标题开头|镜头号' 按镜头找（推荐），'R行/列' 按新候选；'P10:R2/6' 跨段写法同 edl。
基底用 picks*_AI挑.json（pickext 补全前的 AI 原挑）；结果写回 picks 文件，原文件另存 *_重排前.json。之后照常跑 pickext.py 补全。"""
import json, sys, shutil, os
R = sys.argv[1].rstrip('\\/') + '/'; PF = R + 'production/' + sys.argv[2]
BASE = sys.argv[5] if len(sys.argv) > 5 else PF.replace('.json', '_AI挑.json'); BASE = BASE if os.path.exists(BASE) else PF   # 基底要和 <旧 cands> 是同一版候选
OLD = json.load(open(sys.argv[3], encoding='utf-8')); NEW = json.load(open(R + 'review/cands/cands.json', encoding='utf-8'))
ADD = json.load(open(sys.argv[4], encoding='utf-8')) if len(sys.argv) > 4 else {}
NEED = json.load(open(R + 'production/画面需求_v1.json', encoding='utf-8'))
P = json.load(open(BASE, encoding='utf-8')); shutil.copyfile(PF, PF.replace('.json', '_重排前.json'))
def qlist(p): return [q for b in NEED.get(p, []) if b['kind'] in ('broll', 'modern') for q in b['q']]
def key(C, p, ref):
    if ':' in ref: p, ref = ref.split(':')
    r, c = ref.split('/'); q = qlist(p)[int(r[1:])]; lst = C.get(f'{p}|{q}', [])
    return (p, q, int(r[1:])), (lst[int(c)]['md5'], lst[int(c)]['idx']) if int(c) < len(lst) else None
out = {}; lost = []
for p, items in P.items():
    if p.startswith('_'): out[p] = items; continue
    res = []
    for ref, note in items:
        (pp, q, ri), shot = key(OLD, p, ref)
        new = [i for i, x in enumerate(NEW.get(f'{pp}|{q}', [])) if (x['md5'], x['idx']) == shot]
        if new: res.append([(f'{pp}:' if pp != p else '') + f'R{ri}/{new[0]}', note])
        else: lost.append((p, ref, note))
    out[p] = res
def byname(p, ref):   # 新增选镜可写 '@标题开头|镜头号'（如 '@pexels_7593891|0'），按镜头找，不怕候选顺序再变
    if not ref.startswith('@'): return ref
    t, i = ref[1:].rsplit('|', 1)
    for pp in [p] + [k for k in NEED if not k.startswith('_') and k != p]:   # 本段候选里没有就借别段的候选（写成 'P10:R2/6'）
        for ri, q in enumerate(qlist(pp)):
            for ci, x in enumerate(NEW.get(f'{pp}|{q}', [])):
                if (x.get('title') or '').startswith(t) and x['idx'] == int(i): return (f'{pp}:' if pp != p else '') + f'R{ri}/{ci}'
    lost.append((p, ref, '新增选镜在本段新候选里找不到')); return None
for p, items in ADD.items():   # 键写 'P01' 插到最前（先用）；写 'P01+' 接在 AI 原挑后面（只补位）
    if p.startswith('_'): continue
    tail = p.endswith('+'); p = p.rstrip('+')
    items = [[byname(p, r), n] for r, n in items]; items = [x for x in items if x[0]]
    shots = {key(NEW, p, r)[1] for r, _ in items}
    rest = [x for x in out.get(p, []) if key(NEW, p, x[0])[1] not in shots]
    out[p] = rest + items if tail else items + rest
out['_说明'] = (P.get('_说明', '') + ' 2026-10-28 现代实拍入库（新片场会员免费 + Pexels）后重跑 cands，用 pickremap.py 按镜头对回新候选并插入新挑的镜头。').strip()
json.dump(out, open(PF, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('丢失（旧候选在新候选里没了）:', lost or '无')
print({p: len(v) for p, v in out.items() if not p.startswith('_')})
