# 把上一份已校准节奏表的逐句修正系数（rate_cmd/rate）套到新节奏表上（原稿和源旁白不变、只改设计参数时用，省一遍校准）。
# 用法：python pace_carry.py <已校准节奏表.json> <新节奏表.json>（就地写回新表）
import json, sys
A = json.load(open(sys.argv[1], encoding='utf-8')); B = json.load(open(sys.argv[2], encoding='utf-8'))
assert [u['text'] for u in A['units']] == [u['text'] for u in B['units']], '两份节奏表的小句对不上'
for a, b in zip(A['units'], B['units']): b['rate_cmd'] = round(b['rate'] * a.get('rate_cmd', a['rate']) / a['rate'], 3)
B['_carry'] = sys.argv[1]; json.dump(B, open(sys.argv[2], 'w', encoding='utf-8'), ensure_ascii=False, indent=0); print('carried', len(B['units']))
