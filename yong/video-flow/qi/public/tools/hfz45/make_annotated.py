# 读音定稿 → 供应端标注稿 + 读音表数据 + tts_lines.json（写稿阶段；第四、五期沿用 005 做法，规则表改为 JSON 输入）
# 用法：python make_annotated.py <工程根>   读 drafts/文案.md、drafts/读音/读音规则.json → 文案_供应端标注稿.md、tts_lines.json
import sys, re, json, os
R = sys.argv[1].rstrip('\\/') + '/'
src = R + 'drafts/文案.md'; rules = json.load(open(R + 'drafts/读音/读音规则.json', encoding='utf-8'))
text = open(src, encoding='utf-8', newline='').read()
lines = text.split('\n'); idx = {re.match(r'P\d+', l).group(): i for i, l in enumerate(lines) if re.match(r'P\d+ ', l)}
marks = {}; rows = []
for r in rules:
    p, phrase, ch, sp = r['p'], r['word'], r['char'], r['spoken']
    li = idx[p]; s = lines[li]; k = phrase.index(ch); n = 0; start = 0
    while True:
        j = s.find(phrase, start)
        if j < 0: break
        col = j + k; assert s[col] == ch
        if (li, col) not in marks: marks[(li, col)] = (ch, sp); n += 1
        start = j + 1
    assert n >= 1, (p, phrase)
    rows.append(dict(r, n=n))
ann = list(lines)
for (li, col) in sorted(marks, reverse=True):
    ch, sp = marks[(li, col)]; s = ann[li]; ann[li] = s[:col] + f'〔{ch}｜{sp}〕' + s[col + 1:]
open(R + 'drafts/读音/文案_供应端标注稿.md', 'w', encoding='utf-8', newline='').write('\n'.join(ann))
tts = []
for l in ann:
    m = re.match(r'(P\d+) (.*)$', l)
    if not m: continue
    spoken = re.sub(r'〔(.)｜([A-Z]+\d)〕', lambda x: x.group(2), m.group(2))
    script = re.sub(r'〔(.)｜([A-Z]+\d)〕', lambda x: x.group(1), m.group(2))
    tts.append(dict(id=m.group(1), script=script, spoken=spoken))
orig = {re.match(r'(P\d+) ', l).group(1): l.split(' ', 1)[1] for l in lines if re.match(r'P\d+ ', l)}
assert all(orig[t['id']] == t['script'] for t in tts), 'strip mismatch'
json.dump(tts, open(R + 'drafts/读音/tts_lines.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
json.dump(rows, open(R + 'drafts/读音/读音规则_展开.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('marks', len(marks), 'rules', len(rules), 'lines', len(tts))
