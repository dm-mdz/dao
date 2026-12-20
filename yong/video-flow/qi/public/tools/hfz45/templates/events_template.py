# 模板：复制到每期工程 production/scripts/ 改名为 events<期>.py，按本期的段落、图形与口播关键词改；run_episode 会自动查找 production/scripts/events*.py。
# 由旁白逐字时间算 AE 图形窗口与动作时间（成片时间，秒）。python events<期>.py <工程根> <ver> → fx/G_v1/ae/events.json
import json, sys
R = sys.argv[1].rstrip('\\/') + '/'; VER = sys.argv[2]
W = json.load(open(R + f'review/v1/words_{VER}.json', encoding='utf-8'))
T = json.load(open(R + f'review/v1/narr_timing_{VER}.json', encoding='utf-8'))['ST']
def at(k, s, nth=1, end=False):
    cs = ''.join(c for _, _, c in W[k]); i = -1
    for _ in range(nth): i = cs.index(s, i + 1)
    return W[k][i + len(s) - 1][1] if end else W[k][i][0]
t0 = lambda k: T[k]['t0']; t1 = lambda k: T[k]['t1']
E = {}
# 以下为占位示例：按本期口播逐字稿替换关键词与段落编号，保持 span / 动作时间点结构不变
E['title'] = dict(span=[at('P02', '示例开场词') - 0.1, at('P02', '示例过渡句') - 0.05], book=at('P02', '示例主题'), last=at('P02', '上期回顾词'), quote=at('P02', '示例原典引文'), key=at('P02', '示例释义词'))
E['deal'] = dict(span=[at('P02', '示例引入句') - 0.1, t1('P02') + 1.0], deal=at('P02', '示例引入句'), mine=at('P02', '示例设问词'))
E['flip1'] = dict(span=[t0('P03') - 0.25, at('P03', '示例展开句') - 0.05], flips=[at('P03', '示例要点一')], quote=at('P03', '示例原典引文一'), plain=at('P03', '示例白话解读一'))
E['case_a'] = dict(span=[at('P04', '示例案例A开端') - 0.1, at('P04', '示例案例A转折') - 0.05], step1=at('P04', '示例案例A经过'), step2=at('P04', '示例案例A结果'))
E['quote_a'] = dict(span=[at('P04', '示例引文引出A') - 0.05, t1('P04') + 0.5], quote=at('P04', '示例原典金句A'), plain=at('P04', '示例白话总结A'))
E['flip2'] = dict(span=[t0('P07') - 0.25, at('P07', '示例案例B引出') - 0.05], flips=[at('P07', '示例要点二')], quote=at('P07', '示例原典引文二'), plain=at('P07', '示例白话解读二'))
E['case_b'] = dict(span=[at('P08', '示例案例B开端') - 0.1, t1('P08') + 0.45], step1=at('P08', '示例案例B经过'), step2=at('P08', '示例案例B落点'), stamp=at('P08', '示例盖章词'))
E['quote_b'] = dict(span=[at('P12', '示例引文引出B') - 0.05, at('P12', '示例联系当下') - 0.05], quote=at('P12', '示例原典金句B'), plain=at('P12', '示例白话总结B'))
E['summary'] = dict(span=[t0('P20') - 0.2, at('P20', '示例收尾转折') - 0.05], all=at('P20', '示例全片回顾'), q=at('P20', '示例总结提问'))
for k, v in E.items():
    for kk, vv in list(v.items()):
        v[kk] = [round(x, 3) for x in vv] if isinstance(vv, list) else round(vv, 3)
json.dump(E, open(R + 'fx/G_v1/ae/events.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print({k: round(v['span'][1] - v['span'][0], 2) for k, v in E.items()})
