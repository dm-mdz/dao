# 返工段候选比较（pron venv）：每个候选 wav 转写 + 关注字的拼音/F3，并算出“压回原段长”所需语速（让全片时间轴不变）。
# 用法：python pickredo.py <工程根> <ver> <候选目录> <关注.json>   关注.json：{段: [[字串, 期望拼音或"", 是否查F3(1/0)], ...]}
import json, sys, os, re, glob, difflib, subprocess, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import pjoin, norm_root, to_local, ffmpeg_bin
FF = ffmpeg_bin('ffmpeg')
from funasr import AutoModel
from pypinyin import lazy_pinyin, Style
import parselmouth
from parselmouth.praat import call
R = norm_root(sys.argv[1]); VER = sys.argv[2]; D = norm_root(sys.argv[3]); FOCUS = json.load(open(sys.argv[4], encoding='utf-8'))
T = json.load(open(pjoin(R, 'review', 'v1', f'narr_timing_{VER}.json'), encoding='utf-8')); CFG = T['config']
SC = {l['id']: l['script'] for l in json.load(open(pjoin(R, 'drafts', '读音', 'tts_lines.json'), encoding='utf-8'))}
CK = json.load(open(pjoin(R, 'review', 'v1', f'check_{VER}.json'), encoding='utf-8'))
MED = {c['char']: c['med'] for c in CK['C']}
HAN = re.compile(r'[一-鿿0-9A-Za-z]'); SR = 48000
exec(open(os.path.join(os.path.dirname(__file__), 'narr_core.py'), encoding='utf-8').read())   # load/trim/capgaps/atempo 与 narr.py 相同
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR')
out = {}
for k, items in FOCUS.items():
    L0 = T['ST'][k]['t1'] - T['ST'][k]['t0']; res = []
    for f in sorted(glob.glob(os.path.join(D, f'{k}_*.wav'))) + [os.path.join(to_local(CFG['raw_dir']), f'{k}_a.wav')]:
        x = trim(capgaps(trim(load(f)), k in set(CFG['keep_gap']))); L1 = len(x) / SR; r = round(L1 / L0, 4)
        w16 = os.path.join(D, '_c16.wav'); subprocess.run([FF, '-v', 'error', '-y', '-i', f, '-ac', '1', '-ar', '16000', w16], check=True)
        heard, ts = [], []
        for g in m.generate(input=w16):
            txt = ''.join(HAN.findall(g.get('text', ''))); tt = g.get('timestamp') or []; n = min(len(txt), len(tt)); heard += list(txt[:n]); ts += [(a / 1000, b / 1000) for a, b in tt[:n]]
        src = HAN.findall(SC[k]); sm = difflib.SequenceMatcher(None, src, heard, autojunk=False); mp = {}
        for tag, i1, i2, j1, j2 in sm.get_opcodes():
            if tag in ('equal', 'replace') and i2 - i1 == j2 - j1:
                for d in range(i2 - i1): mp[i1 + d] = j1 + d
        diff = sum(1 for op in sm.get_opcodes() if op[0] != 'equal')
        snd = parselmouth.Sound(f); notes = []
        s = ''.join(src)
        for word, want, f3 in items:
            for mt in re.finditer(re.escape(word), s):
                hs = ''.join(heard[mp[i]] for i in range(mt.start(), mt.end()) if i in mp); hp = ' '.join(lazy_pinyin(hs, style=Style.TONE3)) if hs else '?'
                note = f'{word}→{hs or "?"}'
                if f3:
                    for i in range(mt.start(), mt.end()):
                        c = s[i]
                        if c not in MED or i not in mp: continue
                        a, b = ts[mp[i]]
                        try:
                            part = snd.extract_part(a + (b - a) * 0.4, b, preserve_times=True); fm = part.to_formant_burg(0.005, 5, 5000, 0.025, 50)
                            v = [call(fm, 'Get value at time', 3, tt, 'hertz', 'Linear') for tt in np.arange(part.xmin + 0.01, part.xmax, 0.005)]; v = [q for q in v if q == q]
                            note += f' {c}F3={int(np.percentile(v, 15)) if v else 0}/{MED[c]}'
                        except Exception: pass
                notes.append(note)
        heard_s = ''.join(heard)
        if '儿' in heard_s: notes.append('儿x' + str(heard_s.count('儿')) + '/' + str(s.count('儿')))
        res.append(dict(file=os.path.basename(f), len=round(L1, 2), tempo=r, diff=diff, notes=notes))
        print(k, os.path.basename(f), round(L1, 2), r, diff, ' | '.join(notes), flush=True)
    out[k] = dict(L0=round(L0, 3), cands=res)
json.dump(out, open(os.path.join(D, 'pick.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1); print('DONE')
