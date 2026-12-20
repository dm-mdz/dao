"""字幕与关键词检查（3.0 shu 字幕错字越界检查；007 v1.1 起）：
  错字/漏字：字幕逐字拼回去和原稿（tts_lines 的 script）逐字比，多字、少字、错字都报（读音另由 asr.py 查）。
  缺字形：字幕、关键词用到的每个字在对应字体里都有字形（没有会显示成方框）。
  越界：字幕 PNG、关键词叠层（kwc/kwa 取中间帧、kwb）的不透明区域在安全区内（默认左右各 5%、上下各 5%）；字幕一行 ≤16 字。
  拆词：一句里没标点的断行处，必须落在词边界上（jieba 分词；“那一/条”“做小/组”这类报错）。
  留读：字幕跟着旁白走，按每秒字数报（>9 字/秒或 <0.6 s）；关键词 ≥ 字数/5+0.6 s（且 ≥2 s），不够的报。
用法（PC，gpu-tools）：python subcheck.py <工程根> <ver>  → review/v1/subcheck_<ver>.json，打印摘要；有“错”退出码 1
"""
import json, sys, os, re, subprocess, difflib, numpy as np
from PIL import Image, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, find_font, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = norm_root(sys.argv[1]); VER = sys.argv[2]
FF = ffmpeg_bin('ffmpeg')
SUBS = json.load(open(pjoin(R, 'review', 'v1', f'subs_{VER}.json'), encoding='utf-8')); KW = json.load(open(pjoin(R, f'pkg_{VER}', 'kw.json'), encoding='utf-8'))
LINES = json.load(open(pjoin(R, 'drafts', '读音', 'tts_lines.json'), encoding='utf-8')); W = json.load(open(pjoin(R, 'review', 'v1', f'words_{VER}.json'), encoding='utf-8'))
HAN = re.compile(r'[一-鿿0-9A-Za-z]'); SAFE = float(os.environ.get('SAFE', '0.05'))
FONTS = {'sub': find_font('sub'), 'kw': find_font('kw')}
out = dict(err=[], warn=[], info={})
def han(s): return ''.join(c for c in s if HAN.match(c))
# 1. 逐字对原稿
for ln in LINES:
    k = ln['id']; a = han(ln['script']); b = han(''.join(s['text'] for s in SUBS if s['k'] == k))
    if a != b:
        for op, i1, i2, j1, j2 in difflib.SequenceMatcher(None, a, b, autojunk=False).get_opcodes():
            if op != 'equal': out['err'].append(dict(kind='字幕≠原稿', p=k, op=op, script=a[max(0, i1 - 4):i2 + 4], sub=b[max(0, j1 - 4):j2 + 4]))
# 1b. 拆词：同一段里，前一条字幕不以标点结尾（强行断行）时，断点要在词边界上
def seg(t):
    try:
        import jieba; jieba.setLogLevel(60); return list(jieba.cut(t))
    except ImportError:
        r = subprocess.run([VP('pron_python'), '-X', 'utf8', '-c',
            'import sys,json,jieba;jieba.setLogLevel(60);print(json.dumps(list(jieba.cut(sys.argv[1]))))', t], capture_output=True, text=True, encoding='utf-8')
        return json.loads(r.stdout.strip().splitlines()[-1])
for ln in LINES:
    k = ln['id']; ss = [s for s in SUBS if s['k'] == k]; sc = ln['script']; pos = 0
    for x, y in zip(ss, ss[1:]):
        hx = han(x['text']); i = sc.find(hx[-1], pos) if hx else -1
        while i >= 0 and han(sc[:i + 1]).endswith(hx) is False: i = sc.find(hx[-1], i + 1)
        if i < 0: continue
        pos = i + 1
        if i + 1 < len(sc) and sc[i + 1] in '，。？！：；、”': continue
        a = max(0, sc.rfind('，', 0, i) + 1); b_ = len(sc)
        for c in '，。？！：；': 
            j = sc.find(c, i + 1); b_ = min(b_, j) if j >= 0 else b_
        cut = i + 1 - a; acc = 0; ok = False
        for tk in seg(sc[a:b_]):
            acc += len(tk)
            if acc == cut: ok = True; break
            if acc > cut: break
        if not ok: out['err'].append(dict(kind='断行拆了词', p=k, left=x['text'], right=y['text']))
# 2. 读音由 asr.py 的 check_<ver>.json 管（words 是原稿逐字对齐，不能拿来比读音），这里只记条数
_ck = pjoin(R, 'review', 'v1', f'check_{VER}.json')
if os.path.exists(_ck): out['info']['asr_check'] = {k: len(v) for k, v in json.load(open(_ck, encoding='utf-8')).items() if isinstance(v, list)}
# 3. 缺字形
def has_glyph(font_path, ch, cache={}):
    if font_path not in cache:
        f = ImageFont.truetype(font_path, 40); cache[font_path] = (f, np.array(f.getmask('\U0010FFFD')).tobytes())
    f, nd = cache[font_path]; m = f.getmask(ch); return m.size[0] > 0 and np.array(m).tobytes() != nd
for s in SUBS:
    for c in set(han(s['text'])):
        if not has_glyph(FONTS['sub'], c): out['err'].append(dict(kind='缺字形', font='字幕', char=c, text=s['text']))
for k in KW:
    for c in set(han(k['text'])):
        if not has_glyph(FONTS['kw'], c): out['err'].append(dict(kind='缺字形', font='关键词', char=c, text=k['text']))
# 4. 越界 + 一行字数 + 留读
X0, X1, Y0, Y1 = 1920 * SAFE, 1920 * (1 - SAFE), 1080 * SAFE, 1080 * (1 - SAFE)
def bbox_alpha(a, th=24):
    ys, xs = np.nonzero(a > th); return (int(xs.min()), int(ys.min()), int(xs.max()), int(ys.max())) if len(xs) else None
def chk(name, bb, t):
    if bb and (bb[0] < X0 or bb[2] > X1 or bb[1] < Y0 or bb[3] > Y1): out['err'].append(dict(kind='越界', what=name, bbox=bb, t=t))
for s in SUBS:
    n = len(han(s['text']))
    if n > 16: out['err'].append(dict(kind='一行超 16 字', text=s['text'], n=n))
    d_ = s['t1'] - s['t0']   # 字幕跟着旁白走（观众同时在听），按每秒字数报：>9 字/秒或 <0.6 s 才算来不及读
    if n / max(d_, 1e-3) > 9 or d_ < 0.6: out['warn'].append(dict(kind='字幕停留偏短', text=s['text'], dur=round(d_, 2), cps=round(n / max(d_, 1e-3), 1)))
    p = pjoin(R, f'sub_{VER}', s['file'])
    if os.path.exists(p): chk('字幕 ' + s['text'], bbox_alpha(np.array(Image.open(p))[..., 3], 128), s['t0'])   # 只量字本身（软阴影 alpha 低，不算越界）
for k in KW:
    n = len(han(k['text'])); need = max(2.0, n / 5 + 0.6)
    if k['t1'] - k['t0'] < need - 0.05: out['warn'].append(dict(kind='关键词停留偏短', text=k['text'], dur=round(k['t1'] - k['t0'], 2), need=round(need, 2)))
    p = pjoin(R, f'pkg_{VER}', k['file'])
    if not os.path.exists(p): out['err'].append(dict(kind='关键词文件缺', file=k['file'])); continue
    mid = (k['t1'] - k['t0']) / 2
    raw = subprocess.run([FF, '-v', 'error', '-ss', f'{mid:.2f}', '-i', p, '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgba', '-'], capture_output=True).stdout
    if len(raw) == 1920 * 1080 * 4:
        a = np.frombuffer(raw, np.uint8).reshape(1080, 1920, 4)[..., 3]
        if k['kind'] == 'kwb': a = a.copy(); a[:300][a[:300] < 130] = 0   # 顶部压暗带不算字
        chk('关键词 ' + k['text'], bbox_alpha(a, 60 if k['kind'] == 'kwb' else 24), k['t0'])
    if k.get('hidden_max', 0) > 0.10: out['warn'].append(dict(kind='关键词被人挡住偏多', text=k['text'], hidden_max=k['hidden_max']))
# 关键词对 plan：主持人关键词按时间顺序要和 plan 按出现位置排的顺序一致（10-27：007 P15 两块曾对调）
_pl_p = pjoin(R, 'production', 'plan_v1.json')
_pl = json.load(open(_pl_p, encoding='utf-8')) if os.path.exists(_pl_p) else {}
_LS = {l['id']: l['script'] for l in LINES}; _ids = list(_LS)
_pk = [' / '.join(h['kw']) for h in sorted([h for h in _pl.get('host', []) if h.get('kw')], key=lambda h: (_ids.index(h['a'][0]) if h['a'][0] in _ids else 999, _LS.get(h['a'][0], '').find(h['a'][1]) if h['a'][1] else 0))]
_hk = [k['text'] for k in sorted([k for k in KW if k['kind'] in ('kwc', 'kwa')], key=lambda k: k['t0'])]
if _pk and len(_pk) == len(_hk):
    for i, (a_, b_) in enumerate(zip(_pk, _hk)):
        if a_ != b_: out['err'].append(dict(kind='关键词和 plan 对不上', i=i, plan=a_, film=b_))
elif _pk: out['warn'].append(dict(kind='关键词条数和 plan 不同（近景镜头不放字时正常）', plan=len(_pk), film=len(_hk)))
out['info'].update(subs=len(SUBS), keywords=len(KW), safe=SAFE)
json.dump(out, open(pjoin(R, 'review', 'v1', f'subcheck_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
print('subcheck', len(out['err']), 'err', len(out['warn']), 'warn', flush=True)
for x in out['err'][:30]: print('ERR', json.dumps(x, ensure_ascii=False))
sys.exit(1 if out['err'] else 0)
