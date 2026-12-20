# 旁白逐段转写（FunASR paraformer-zh）→ ①逐字时间 words_<ver>.json（原稿逐字对齐，对不上的插值）②读音/儿化检查 check_<ver>.json
# 检查：P 拼音不同（按上下文取原稿拼音 vs 转写字拼音；同音字不报）；A 转写多出原稿没有的“儿”；A2 原稿写了“儿”没听到；
#       C 同字 F3 比较（风险字出现 ≥3 次时，字段后 60% 的 F3 低谷比该字中位数低 15% 以上且 <2100 Hz）。
# 用法（pron venv）：python asr.py <out_dir> <ver> <tts_lines.json>
import json, sys, re, difflib, subprocess, numpy as np
from funasr import AutoModel
from pypinyin import lazy_pinyin, Style
import parselmouth
from parselmouth.praat import call
O = sys.argv[1].rstrip('\\/') + '/'; VER = sys.argv[2]; LINES = sys.argv[3]; INTERP = {}
T = json.load(open(O + f'narr_timing_{VER}.json', encoding='utf-8'))['ST']
SC = {l['id']: l['script'] for l in json.load(open(LINES, encoding='utf-8'))}
HAN = re.compile(r'[一-鿿0-9A-Za-z]')
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
w16 = O + f'_asr16_{VER}.wav'; w44 = O + f'_asr44_{VER}.wav'
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', O + f'narration_{VER}.wav', '-ac', '1', '-ar', '16000', w16], check=True)
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', O + f'narration_{VER}.wav', '-ac', '1', '-ar', '44100', w44], check=True)
words = {}; rep = {'P': [], 'A': [], 'A2': [], 'C': [], 'heard': {}}
for k, st in T.items():
    a, b = st['t0'] - 0.05, st['t1'] + 0.05; seg = O + '_asrseg.wav'
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-ss', f'{a:.3f}', '-to', f'{b:.3f}', '-i', w16, seg], check=True)
    heard, ts = [], []
    for r in m.generate(input=seg):
        txt = ''.join(HAN.findall(r.get('text', ''))); tt = r.get('timestamp') or []
        n = min(len(txt), len(tt)); heard += list(txt[:n]); ts += [(a + x / 1000, a + y / 1000) for x, y in tt[:n]]
    rep['heard'][k] = ''.join(heard)
    src = HAN.findall(SC[k]); res = [None] * len(src)
    srcpy = lazy_pinyin(''.join(src), style=Style.TONE3, neutral_tone_with_five=True)
    if len(srcpy) != len(src): srcpy = [lazy_pinyin(c, style=Style.TONE3)[0] for c in src]
    for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, src, heard, autojunk=False).get_opcodes():
        if tag in ('equal', 'replace') and (i2 - i1) == (j2 - j1):
            for d in range(i2 - i1): res[i1 + d] = ts[j1 + d]
        if tag == 'replace':
            hp = [lazy_pinyin(c, style=Style.TONE3, neutral_tone_with_five=True)[0] for c in heard[j1:j2]]
            sp = srcpy[i1:i2]
            if [p.rstrip('12345') for p in hp] != [p.rstrip('12345') for p in sp]:
                rep['P'].append(dict(p=k, t=round(ts[j1][0], 2), script=''.join(src[max(0, i1 - 3):i2 + 3]), part=''.join(src[i1:i2]), heard=''.join(heard[j1:j2]), sp=' '.join(sp), hp=' '.join(hp)))
        if tag in ('delete',) or (tag == 'insert' and '儿' not in heard[j1:j2]):
            rep['P'].append(dict(p=k, t=round(ts[min(j1, len(ts) - 1)][0], 2) if ts else st['t0'], kind=tag, script=''.join(src[max(0, i1 - 3):i2 + 3]), part=''.join(src[i1:i2]), heard=''.join(heard[j1:j2])))
        if tag in ('insert', 'replace') and '儿' in heard[j1:j2] and '儿' not in src[i1:i2]:
            j = j1 + heard[j1:j2].index('儿')
            rep['A'].append(dict(p=k, t=round(ts[j][0], 2), heard=''.join(heard[max(0, j - 3):j + 2]), script_ctx=''.join(src[max(0, i1 - 4):i1 + 4])))
        if tag in ('delete', 'replace') and '儿' in src[i1:i2] and '儿' not in heard[j1:j2]:
            rep['A2'].append(dict(p=k, script=''.join(src[max(0, i1 - 3):i2 + 1]), heard=''.join(heard[max(0, j1 - 3):j2 + 1])))
    known = [i for i, v in enumerate(res) if v]; INTERP[k] = [i for i in range(len(src)) if not res[i]]   # 2026-10-28：插值得到时间的字单独记（Codex 测试 F11），这些字不当精确锚点
    for i in range(len(src)):
        if res[i]: continue
        p = max([j for j in known if j < i], default=None); q = min([j for j in known if j > i], default=None)
        t0 = res[p][1] if p is not None else st['t0']; t1 = res[q][0] if q is not None else st['t1']
        lo = p if p is not None else -1; hi = q if q is not None else len(src)
        res[i] = (t0 + (t1 - t0) * (i - lo) / (hi - lo), t0 + (t1 - t0) * (i - lo + 1) / (hi - lo))
    words[k] = [[round(x, 3), round(y, 3), c] for (x, y), c in zip(res, src)]
    print(k, len(src), 'matched', len(known), flush=True)
json.dump(words, open(O + f'words_{VER}.json', 'w', encoding='utf-8'), ensure_ascii=False)
json.dump({'说明': '按段列出时间是插值估出来的字的序号（不是转写实测）：做切点、对拍、字幕锚点时不要当精确时间', 'interp': INTERP}, open(O + f'words_{VER}_interp.json', 'w', encoding='utf-8'), ensure_ascii=False)
RISK = set('对会头事门货点块边样玩活花味好空')
snd = parselmouth.Sound(w44); by = {}
for k, ws in words.items():
    for t0, t1, c in ws:
        if c in RISK and t1 - t0 >= 0.08: by.setdefault(c, []).append((k, t0, t1))
for c, L in by.items():
    if len(L) < 3: continue
    vals = []
    for k, t0, t1 in L:
        part = snd.extract_part(t0 + (t1 - t0) * 0.4, t1, preserve_times=True)
        try:
            fm = part.to_formant_burg(0.005, 5, 5000, 0.025, 50); f3 = [call(fm, 'Get value at time', 3, tt, 'hertz', 'Linear') for tt in np.arange(part.xmin + 0.01, part.xmax, 0.005)]
            f3 = [v for v in f3 if v == v]; vals.append(np.percentile(f3, 15) if f3 else np.nan)
        except Exception: vals.append(np.nan)
    v = np.array(vals, float); med = np.nanmedian(v)
    for (k, t0, t1), x in zip(L, v):
        if x == x and x < med * 0.85 and x < 2100:
            i = [w[0] for w in words[k]].index(t0); ctx = ''.join(w[2] for w in words[k][max(0, i - 3):i + 3])
            rep['C'].append(dict(p=k, t=round(t0, 2), char=c, f3=int(x), med=int(med), ctx=ctx))
json.dump(rep, open(O + f'check_{VER}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('done', {k: len(v) for k, v in rep.items() if k != 'heard'})
