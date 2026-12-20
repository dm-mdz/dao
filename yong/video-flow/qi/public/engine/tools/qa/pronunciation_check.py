#!/usr/bin/env python3
"""读音与儿化交叉检查（listening-proxy 卡的两种独立手段）。

用法：
  python pronunciation_check.py --script 稿.txt --audio 旁白.wav [--json 报告.json] [--md 报告.md]
        [--model paraformer-zh] [--f3-drop 0.22] [--same-char 0.15] [--offset 秒]

做什么：
  1. FunASR paraformer-zh 转写（会写出“儿”，并给出逐字时间）。
  2. 原稿与转写逐字对齐；用 pypinyin 按上下文取原稿拼音，与转写字的拼音逐字比较：
     - 字不同但拼音相同：识别的同音字，不提交（按评审规则）。
     - 拼音不同：读音疑点（多音字读错、错读、漏读、多读）。
  3. 儿化两种手段：
     A. 转写多出原稿没有的“儿”；
     B. 声学：该字时间段后 40% 的第三共振峰（F3）比前段明显下降（儿化的卷舌会把 F3 压低），用 Praat（parselmouth）测。
     C. 同字比较（2026-10-22 加）：同一条旁白里同一个字出现多次时，比各次的 F3 低谷（字段内 F3 的 15 分位）。
        某一次明显低于其他各次（默认低于同字中位数 15% 以上），判疑似儿化。
        起因：004「每对桓公好」被模型读成“每对儿”，B 没报——那一处 F3 在字头就已经被 u 介音压低，“前后相对下降”只有 0.16；
        同一条旁白里不儿化的“对”（P03「他们对桓公好」）F3 低谷约 2280 Hz，儿化那处约 1790 Hz，差 21%。
        实测：用准确的逐字时间（另行对齐）时，全片 13 个“对”里 12 个在 2247–2596 Hz，“每对”1806 Hz，一眼分开；
        但用本工具整轨 Paraformer 的逐字时间跑，报了 40 处、反而漏了“每对”（字边界不准）。所以 C 默认关闭（--same-char 0），
        只在有准确逐字时间、或分段旁白里同字够多时打开，结果交人耳。
     D. 文本风险（2026-10-22 加）：原稿里“每/一/两/几/半 + 对/点/块/会/下/片/份/边”这类组合，配音模型容易顺口加儿化。
        “对”作介词（每对桓公好）不该儿化，作量词（一对儿）可以——要看语义，工具只列出来交人判断；
        生成时的处理办法：TTS 输入里用不带儿化习惯的同音字（004 用“队”代“对”，字幕仍是原稿），比加拼音提示可靠（DUI4 提示无效）。
     两种都命中 → 确认；只有一种 → 疑似，交给人耳（每期最多 5 条）。
  4. 读音、漏读、多读候选再用 faster-whisper 第二次转写交叉核对：Whisper 听到的是原稿 → 误报；两种转写都不同 → 确认。
依赖（建议单独 venv）：funasr modelscope torch pypinyin praat-parselmouth soundfile numpy faster-whisper
"""
import argparse, json, re, sys, difflib
from pathlib import Path

PUNC = re.compile(r'[^一-鿿0-9A-Za-z]')

def clean(s):
    return PUNC.sub('', s)

def transcribe(audio, model_name):
    from funasr import AutoModel
    m = AutoModel(model=model_name, vad_model='fsmn-vad', punc_model='ct-punc', disable_update=True, log_level='ERROR')
    res = m.generate(input=str(audio), batch_size_s=300)
    chars, times = [], []
    for r in res:
        text = clean(r.get('text', ''))
        ts = r.get('timestamp') or []
        # paraformer 时间戳按 token 给出；中文一般一字一 token
        if len(ts) != len(text):
            n = min(len(ts), len(text))
            text, ts = text[:n], ts[:n]
        chars += list(text)
        times += [(a / 1000.0, b / 1000.0) for a, b in ts]
    return chars, times

def whisper_segments(audio, size):
    """第二种独立转写：faster-whisper。返回 [(start, end, text)]；没装就返回 None。"""
    try:
        from faster_whisper import WhisperModel
    except ImportError:
        return None
    import soundfile as sf, numpy as np
    x, sr = sf.read(str(audio), dtype='float32', always_2d=True)
    x = x.mean(1)
    if sr != 16000:
        import scipy.signal as ss
        x = ss.resample_poly(x, 16000, sr).astype('float32')
    m = WhisperModel(size, device='cpu', compute_type='int8')
    segs, _ = m.transcribe(x, language='zh', initial_prompt='以下是普通话的句子。')
    return [(v.start, v.end, clean(v.text)) for v in segs]

def pinyins(chars):
    from pypinyin import lazy_pinyin, Style
    return lazy_pinyin(''.join(chars), style=Style.TONE3, neutral_tone_with_five=True, errors=lambda x: list(x))

def f3_drop(snd, t0, t1):
    """返回该字后 40% 段相对前段的 F3 下降比例（0–1），测不出时返回 None。"""
    import numpy as np
    if t1 - t0 < 0.08:
        return None
    seg = snd.extract_part(from_time=max(0, t0), to_time=t1, preserve_times=True)
    fm = seg.to_formant_burg(time_step=0.005, max_number_of_formants=5, maximum_formant=5500)
    ts = np.linspace(t0 + 0.01, t1 - 0.01, 24)
    f3 = np.array([fm.get_value_at_time(3, t) for t in ts], dtype=float)
    f3 = f3[np.isfinite(f3)]
    if len(f3) < 10:
        return None
    k = int(len(f3) * 0.6)
    head, tail = np.median(f3[:k]), np.median(f3[k:])
    if head <= 0:
        return None
    return float(max(0.0, (head - tail) / head)), float(head), float(tail)

def f3_floor(snd, t0, t1, max_formant=5000):
    """字韵母段（字段后 60%）里、响度在峰值 10 dB 以内的帧，F3 的 15 分位（Hz）。测不出返回 None。
    只看韵母：儿化只改韵尾；只看够响的帧：避开字间过渡和气声（转写的字边界常偏晚，会带进下一个字的声母）。"""
    import numpy as np
    if t1 - t0 < 0.06:
        return None
    a = t0 + 0.4 * (t1 - t0)
    seg = snd.extract_part(from_time=max(0, t0 - 0.05), to_time=t1 + 0.05, preserve_times=True)
    fm = seg.to_formant_burg(time_step=0.005, max_number_of_formants=5, maximum_formant=max_formant)
    it = seg.to_intensity(time_step=0.005)
    ts = np.arange(a, t1, 0.005)
    f3 = np.array([fm.get_value_at_time(3, t) for t in ts], dtype=float)
    iv = np.array([it.get_value(t) for t in ts], dtype=float)
    ok = np.isfinite(f3) & np.isfinite(iv)
    if ok.sum() < 5:
        return None
    ok &= iv > np.nanmax(iv[ok]) - 10
    return float(np.percentile(f3[ok], 15)) if ok.sum() >= 5 else None

def main(argv=None):
    ap = argparse.ArgumentParser(description='读音与儿化交叉检查')
    ap.add_argument('--script', required=True, help='已审定原稿（纯文本，可含标点）')
    ap.add_argument('--audio', required=True, help='旁白 wav')
    ap.add_argument('--json'); ap.add_argument('--md')
    ap.add_argument('--model', default='paraformer-zh')
    ap.add_argument('--f3-drop', type=float, default=0.22, help='F3 下降比例门槛（起点值）')
    ap.add_argument('--f3-abs', type=float, default=2000.0, help='字尾 F3 的绝对上限（Hz，起点值；女声可调高到 2300）')
    ap.add_argument('--max-formant', type=float, default=5000.0, help='同字比较用的共振峰上限（男声 5000，女声 5500）')
    ap.add_argument('--same-char', type=float, default=0.0, help='同字比较 C：F3 低谷低于同字中位数的比例门槛；0=关（默认，见说明）。起点值 0.15')
    ap.add_argument('--whisper', default='medium', help='第二种转写用的 faster-whisper 模型；none 表示不用')
    ap.add_argument('--offset', type=float, default=0.0, help='报告时间加上的偏移（秒），用于分段旁白')
    a = ap.parse_args(argv)

    script = clean(Path(a.script).read_text(encoding='utf-8-sig'))
    asr, times = transcribe(a.audio, a.model)
    sp, ap_ = pinyins(list(script)), pinyins(asr)
    import parselmouth
    snd = parselmouth.Sound(str(a.audio))

    items = []
    sm = difflib.SequenceMatcher(a=script, b=''.join(asr), autojunk=False)
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        t = times[j1][0] if j1 < len(times) else (times[-1][1] if times else 0)
        ctx = script[max(0, i1 - 6):i2 + 6]
        if op == 'equal':
            continue
        if op == 'replace' and (i2 - i1) == (j2 - j1):
            for k in range(i2 - i1):
                s_ch, r_ch = script[i1 + k], asr[j1 + k]
                if sp[i1 + k] == ap_[j1 + k]:
                    continue  # 同音字：识别差异，不提交
                items.append(dict(kind='读音', time=round(times[j1 + k][0] + a.offset, 2), script=s_ch, heard=r_ch,
                                  script_py=sp[i1 + k], heard_py=ap_[j1 + k], context=ctx))
            continue
        heard = ''.join(asr[j1:j2]); want = script[i1:i2]
        if heard.replace('儿', '') == want and '儿' in heard:
            continue  # 交给儿化检查
        if pinyins(list(want)) == pinyins(list(heard)):
            continue
        items.append(dict(kind={'delete': '漏读', 'insert': '多读'}.get(op, '读音'), time=round(t + a.offset, 2),
                          script=want, heard=heard, context=ctx))

    # 儿化：A 转写多出的“儿”；B 声学 F3
    erhua = {}
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op in ('insert', 'replace'):
            for j in range(j1, j2):
                if asr[j] == '儿' and '儿' not in script[i1:i2]:
                    prev = j - 1 if j > 0 else j
                    erhua.setdefault(prev, {})['asr'] = True
    for j, (t0, t1) in enumerate(times):
        if asr[j] == '儿':
            continue
        r = f3_drop(snd, t0, t1)
        if r is None:
            continue
        d, head, tail = r
        # 卷舌（儿化）会把 F3 压到很低；同时要求相对下降和绝对值，避免元音过渡造成的误报
        if d >= a.f3_drop and tail <= a.f3_abs:
            erhua.setdefault(j, {})['f3'] = dict(drop=round(d, 3), head=round(head), tail=round(tail))
    # C. 同字比较：同一个字出现 ≥3 次才比（2 次时无法判断哪一次是异常）
    from collections import defaultdict
    import numpy as np
    occ = defaultdict(list)
    apy = pinyins(asr)
    for j, (t0, t1) in enumerate(times):
        # 卷舌声母（zh ch sh r）和 er 本身就把 F3 压低，同字比较会误报，跳过
        if asr[j] == '儿' or re.match(r'(zh|ch|sh|r|er)', apy[j] or ''):
            continue
        fl = f3_floor(snd, t0, t1, a.max_formant)
        if fl: occ[asr[j]].append((j, fl))
    for ch, lst in occ.items():
        if a.same_char <= 0 or len(lst) < 3:
            continue
        med = float(np.median([fl for _, fl in lst]))
        for j, fl in lst:
            if fl < med * (1 - a.same_char) and fl <= a.f3_abs:
                erhua.setdefault(j, {})['same_char'] = dict(floor=round(fl), median=round(med), n=len(lst))
    for j, ev in sorted(erhua.items()):
        both = ev.get('asr') and ('f3' in ev or 'same_char' in ev)
        items.append(dict(kind='儿化', time=round(times[j][0] + a.offset, 2), heard=asr[j],
                          evidence=ev, verdict='确认' if both else '疑似（交人耳）',
                          context=''.join(asr[max(0, j - 6):j + 6])))

    # D. 文本风险：数词/“每” + 可作量词的字，配音模型容易顺口儿化；介词/动词用法不该儿化。只列出来交人判断
    for m in re.finditer(r'[每一两几半][对点块会下片份边]', script):
        items.append(dict(kind='儿化风险（原稿）', time=None, script=m.group(), context=script[max(0, m.start() - 6):m.end() + 6],
                          verdict='生成前看语义：不该儿化时 TTS 文本换同音字（如 对→队），字幕不变'))

    # 读音类候选用第二种转写交叉核对：Whisper 在该处听到的是原稿，就判为第一种转写的误识别
    segs = None if a.whisper == 'none' else whisper_segments(a.audio, a.whisper)
    for i in items:
        if i['kind'].startswith('儿化') or segs is None:
            i.setdefault('verdict', '待判（未交叉核对）' if i['kind'] != '儿化' else i.get('verdict'))
            continue
        t = i['time'] - a.offset
        near = ''.join(x[2] for x in segs if x[0] - 1.5 <= t <= x[1] + 1.5)
        want = i.get('script', '')
        ctx = clean(i.get('context', ''))
        heard = i.get('heard', '')
        want_ok = (not want) or (want in near)          # 原稿的字 Whisper 也听到了
        heard_absent = (not heard) or (heard not in near.replace(want, '') if want else heard not in near)
        if want_ok and heard_absent:
            i['verdict'] = '误报（Whisper 听到的是原稿）'
        else:
            i['verdict'] = '确认（两种转写都与原稿不同）'
        i['whisper'] = near
    items.sort(key=lambda x: (x['time'] is None, x['time'] or 0))
    rep = dict(tool='qa/pronunciation_check', audio=str(a.audio), script_chars=len(script), heard_chars=len(asr),
               thresholds=dict(f3_drop=a.f3_drop, f3_abs=a.f3_abs, same_char=a.same_char), items=items,
               summary=dict(读音=sum(i['kind'] == '读音' for i in items), 漏读=sum(i['kind'] == '漏读' for i in items),
                            多读=sum(i['kind'] == '多读' for i in items),
                            读音确认=sum(i.get('verdict', '').startswith('确认') and i['kind'] != '儿化' for i in items),
                            儿化确认=sum(i.get('verdict') == '确认' for i in items),
                            儿化疑似=sum(i.get('verdict', '').startswith('疑似') for i in items),
                            儿化风险原稿=sum(i['kind'] == '儿化风险（原稿）' for i in items)))
    out = json.dumps(rep, ensure_ascii=False, indent=1)
    if a.json: Path(a.json).write_text(out, encoding='utf-8')
    if a.md:
        L = ['| 时间 | 类型 | 原稿 | 听到 | 依据 | 结论 |', '|---|---|---|---|---|---|']
        for i in items:
            ev = i.get('evidence') or (f"{i.get('script_py','')}→{i.get('heard_py','')}" if i.get('script_py') else '')
            L.append(f"| {'' if i['time'] is None else format(i['time'], '.2f')} | {i['kind']} | {i.get('script','')} | {i.get('heard','')} | {ev} | {i.get('verdict','待判')} |")
        Path(a.md).write_text('\n'.join(L) + '\n', encoding='utf-8')
    print(json.dumps(rep['summary'], ensure_ascii=False))
    return 0

if __name__ == '__main__':
    sys.exit(main())
