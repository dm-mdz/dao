# audfast 前核对：旁白每段的起止时间、总长、句间停顿挪动（对拍 moves）都和上次整片出片时一样（容差 1 帧 = 0.034 s）。
# 只有这样，换了配音的声音才能直接套回上一版的画面、字幕、关键词。python timing_same.py <narr_timing_出片时.json> <narr_timing_现在.json>
# （不比转写的每字时间：同一段声音，转写的字时间会差 0.1–0.2 s，比不出真变化）
import sys, json
a, b = (json.load(open(p, encoding='utf-8')) for p in sys.argv[1:3]); bad = []
if abs(a['END'] - b['END']) > 0.034: bad.append(f"总长 {a['END']} → {b['END']}")
if set(a['ST']) != set(b['ST']): bad.append('段落不同')
for k in a['ST']:
    if k in b['ST'] and any(abs(a['ST'][k][x] - b['ST'][k][x]) > 0.034 for x in ('t0', 't1')): bad.append(f"{k} {a['ST'][k]} → {b['ST'][k]}")
if json.dumps(a['config'].get('moves'), sort_keys=True) != json.dumps(b['config'].get('moves'), sort_keys=True): bad.append('句间停顿挪动（moves）变了')
print(f"{len(a['ST'])} 段，总长 {b['END']} s；" + ('一样' if not bad else '变了：' + '；'.join(bad[:6]))); sys.exit(1 if bad else 0)
