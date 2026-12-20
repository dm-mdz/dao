# 按句节奏校准：比较节奏表的目标语速和上一遍实测（words_<ver>.json），逐句修正指令语速 rate_cmd，写新节奏表。
# 用法：python pace_calib.py <工程根> <上一遍版本> <上一遍节奏表.json> <新节奏表.json>
import json, sys, re, statistics as st
R = sys.argv[1].rstrip('\\/') + '/'; VER = sys.argv[2]; PL = json.load(open(sys.argv[3], encoding='utf-8')); OUT = sys.argv[4]
W = json.load(open(R + f'review/v1/words_{VER}.json', encoding='utf-8'))
pos = {}; got = {}
for u in PL['units']:
    k = u['k']; w = W[k]; p0 = pos.get(k, 0); ws = w[p0:p0 + u['n']]; pos[k] = p0 + u['n']
    g = got.setdefault(u['sent'], [0, 0.0]); g[0] += u['n']; g[1] += ws[-1][1] - ws[0][0]
ratio = []
for u in PL['units']:
    n, t = got[u['sent']]; ach = n / t if t > 0 else u['rate']
    c = max(0.85, min(1.18, u['rate'] / ach)); u['rate_cmd'] = round(u.get('rate_cmd', u['rate']) * c, 3); ratio.append(c)
PL['_calib'] = dict(from_ver=VER, median_corr=round(st.median(ratio), 3))
json.dump(PL, open(OUT, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print('calib median', round(st.median(ratio), 3), 'min', round(min(ratio), 3), 'max', round(max(ratio), 3))
