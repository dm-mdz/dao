# 字幕与关键词叠层（006/007 共用；005 subs5/kw5 的做法，改 Windows 字体）。PC gpu-tools 环境运行。
# 字幕：按原稿标点切（每行 ≤16 字，过短并到相邻句），逐字时间定起止，1920×1080 透明 PNG（白字软阴影，字底约 y=1019（007 v1.1 起 y 959 起笔：字形实测底边 1018，在 5% 安全区内；原来 969 起笔实测底边 1028，越界 2–4 px）），字母编号（数字编号会被达芬奇当成序列）。
# 主持人关键词：只放全/中景镜头，眼线高度、头两侧同一行、左右字数接近、与脸留距离（风格 v2：往中间靠拢、不贴脸）；亮墙底用深墨色字。ProRes 4444 带透明、0.25 s 淡入淡出。
# B-roll 关键词：画面上方居中暖白字 + 顶部淡压暗带（第二期 D012）。
# 用法：python kwsub.py <工程根> <ver>（SUB_ONLY=1 只出字幕；KW_DRY=1 只算时间和位置、不画不写，结果写 tmp\kwsub_dry_<ver>\；超 16 字按词断，jieba 不在本环境时借 pron 环境）
# 2026-11-03 v2（开发，008 v1.3 问题收进工具）：①换句空帧——相邻两条缝 <0.25 s 前句接到后句开始，真停顿留空（原来固定留 0.02 s，xmlgrade 取整后落成 1 帧空字幕；008 用 kwsubfix8 绕）；
#   ②关键词落在近景主持人镜头不再静默跳过：plan 的 kw_skip 写了「有意不放」才跳，否则停下报错；③补充画面关键词（kwb）不跨切点：收在本镜切点前 0.05 s，不够读往前提，仍不够才跨到相邻补充画面并提示。  → sub_<ver>/*.png、pkg_<ver>/*.mov、review/v1/subs_<ver>.json、pkg_<ver>/kw.json
import json, sys, re, os, subprocess
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, load_font, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = norm_root(sys.argv[1]); VER = sys.argv[2]; FR = 30
FF = ffmpeg_bin('ffmpeg')
W = json.load(open(pjoin(R, 'review', 'v1', f'words_{VER}.json'), encoding='utf-8'))
LINES = json.load(open(pjoin(R, 'drafts', '读音', 'tts_lines.json'), encoding='utf-8'))
E = json.load(open(pjoin(R, 'review', 'v1', f'edl_{VER}.json'), encoding='utf-8'))
PLAN = json.load(open(pjoin(R, 'production', 'plan_v1.json'), encoding='utf-8'))
HAN = re.compile(r'[一-鿿0-9A-Za-z]'); MAXC = 16
SUB_PX = int(os.environ.get('SUB_PX', '54'))   # 字幕字号：2026-10-28 用户定 54 px（原 46，和质量底线的 54 冲突）；临时对比可设环境变量 SUB_PX
FSUB = load_font('sub', SUB_PX)
SUB_Y = 1019 - FSUB.getbbox('国字')[3]   # 字底固定在 y≈1019（46 px 时就是原来的 959 起笔），换字号不越界
def FK(sz): return load_font('kw', sz)
SD = pjoin(R, f'sub_{VER}'); PD = pjoin(R, f'pkg_{VER}'); os.makedirs(SD, exist_ok=True); os.makedirs(PD, exist_ok=True)
# ---------- 字幕
def seg(t):
    try:
        import jieba; jieba.setLogLevel(60); return list(jieba.cut(t))
    except ImportError:
        import subprocess
        r = subprocess.run([VP('pron_python'), '-X', 'utf8', '-c',
            'import sys,json,jieba;jieba.setLogLevel(60);print(json.dumps(list(jieba.cut(sys.argv[1]))))', t], capture_output=True, text=True, encoding='utf-8')
        return json.loads(r.stdout.strip().splitlines()[-1])
ADV = tuple('还就也都又才但而却所以可只再便并且然后因为如果')
TAILOK = tuple('里中上下后前时候了的过呢吧啊')
TAILBAD = tuple('那这一几每某各个把被将从对向给和与及在于的')
def split_at(p):
    toks = seg(p); hn = lambda s: len([c for c in s if HAN.match(c)]); n = hn(p); best = None; pos = 0; hc = 0
    for i, tk in enumerate(toks[:-1]):
        pos += len(tk); hc += hn(tk)
        if hc > MAXC or n - hc > MAXC or hc < 4 or n - hc < 4: continue
        nx = toks[i + 1]; sc = -0.3 * abs(hc - n / 2)
        if nx.startswith(ADV): sc += 2
        if tk.endswith(TAILOK): sc += 1.5
        if tk in TAILBAD or tk.endswith(('那', '这', '一')) or (len(tk) > 1 and tk[-1] in '件个条只位种次份张本句把' and tk[0] in '一两几每这那某'): sc -= 3
        if best is None or sc > best[0]: best = (sc, pos)
    return best[1] if best else len(p) // 2
def pieces(text):
    parts = [p for p in re.findall(r'[^，。？！：；、]*[，。？！：；、]?', text) if p.strip()]; out = []
    hn = lambda s: len([c for c in s if HAN.match(c)])
    for p in parts:
        if out and (hn(p) <= 5 or hn(out[-1]) <= 5) and hn(out[-1] + p) <= 14 and not out[-1].endswith(('。', '？', '！', '；')) and not p.startswith('“'): out[-1] += p
        elif out and hn(out[-1]) <= 3 and hn(out[-1] + p) <= MAXC and not out[-1].endswith(('。', '？', '！', '；')) and not p.startswith('“'): out[-1] += p   # 2026-10-29：“结果呢”“你看”这类 ≤3 字的句头单独一条只停 0.4–0.5 s，并到下一句（一行 ≤16 字）
        else: out.append(p)
    res = []
    for p in out:
        if hn(p) > MAXC:   # 一行 ≤16 字；按词断，不拆词（007 v1.1 第 2 遍核对：对半拆出过“那一/条”）
            k = split_at(p); res += [p[:k], p[k:]]
        else: res.append(p)
    return res
def clean(p): return re.sub(r'[，。、；：](”?)$', r'\1', p.strip())
subs = []
for ln in LINES:
    k = ln['id']; chars = W[k]; ps = pieces(ln['script']); pos = 0; rows = []
    for j in range(1, len(ps)):
        while ps[j].startswith('”'): ps[j - 1] += '”'; ps[j] = ps[j][1:]
    for p in ps:
        n = len([c for c in p if HAN.match(c)])
        if n == 0: continue
        i0, i1 = pos, min(pos + n, len(chars)) - 1; pos += n
        rows.append([clean(p), chars[i0][0], chars[i1][1]])
    for j, r in enumerate(rows):
        a = r[1] - 0.05; b = min(rows[j + 1][1] - 0.05, r[2] + 0.6) if j + 1 < len(rows) else r[2] + 0.25
        subs.append(dict(k=k, text=r[0], t0=round(a, 3), t1=round(b, 3)))
GAP_JOIN = float(os.environ.get('SUB_GAP_JOIN', '0.25'))   # 2026-11-03：缝 <0.25 s（约 7 帧）算连续说话，前句接到后句开始（xmlgrade 取整后同一帧，不空不叠）；≥0.25 s 是旁白真停顿，留空
_nj = 0
for x, y in zip(subs, subs[1:]):
    if y['t0'] - x['t1'] < GAP_JOIN:
        if abs(x['t1'] - y['t0']) > 1e-6: _nj += 1
        x['t1'] = y['t0']
print('subs joined', _nj, 'gaps kept', sum(1 for x, y in zip(subs, subs[1:]) if y['t0'] - x['t1'] > 1e-6), flush=True)
DRY = bool(os.environ.get('KW_DRY'))
if DRY: DD = pjoin(R, 'tmp', f'kwsub_dry_{VER}'); os.makedirs(DD, exist_ok=True)
def HX(*x):   # 文件名带内容指纹：改了字或时长就重出（006 v1.2：改关键词字后，旧文件按名字被沿用）
    import hashlib; return hashlib.md5(repr([round(v, 2) if isinstance(v, float) else v for v in x]).encode('utf-8')).hexdigest()[:6]
def shadowed(size, draw_fn, blur=6, sh_alpha=190, off=(3, 4), shcol=(0, 0, 0)):
    txt = Image.new('RGBA', size, (0, 0, 0, 0)); draw_fn(ImageDraw.Draw(txt))
    a = txt.split()[3]; sh = Image.new('RGBA', size, shcol + (0,)); sh.putalpha(a.point(lambda v: v * sh_alpha // 255))
    sh = sh.filter(ImageFilter.GaussianBlur(blur)); base = Image.new('RGBA', size, (0, 0, 0, 0)); base.alpha_composite(sh, off); base.alpha_composite(txt); return base
for i, s in enumerate(subs):
    s['file'] = 'sub_' + ''.join(chr(97 + (i // 26 ** e) % 26) for e in (2, 1, 0)) + '.png'
    sub_out = os.path.join(SD, s['file'])
    if DRY or (os.path.exists(sub_out) and not os.environ.get('SUB_FORCE')): continue
    def d(dr, t=s['text']):
        w = dr.textlength(t, font=FSUB); dr.text(((1920 - w) / 2, SUB_Y), t, font=FSUB, fill=(255, 255, 255, 255), stroke_width=1, stroke_fill=(30, 30, 30, 120))
    shadowed((1920, 1080), d, blur=4, sh_alpha=200, off=(2, 3)).save(sub_out)
json.dump(subs, open(os.path.join(DD, 'subs.json') if DRY else pjoin(R, 'review', 'v1', f'subs_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print(len(subs), 'subs; longest', max(len(s['text']) for s in subs), 'shortest', min(round(s['t1'] - s['t0'], 2) for s in subs), flush=True)
if os.environ.get('SUB_ONLY'): sys.exit(0)   # 只重出字幕（断句修正用），关键词/人名条不动
# ---------- 关键词
def still_mov(img, out, dur, fade=0.25):
    tmp = out + '.png'; img.save(tmp); n = int(round(dur * FR))
    subprocess.run([FF, '-v', 'error', '-y', '-loop', '1', '-framerate', '30', '-i', tmp, '-frames:v', str(n), '-vf', f'format=rgba,fade=t=in:st=0:d={fade}:alpha=1,fade=t=out:st={max(0, dur - fade):.3f}:d={fade}:alpha=1',
                    '-c:v', 'prores_ks', '-profile:v', '4444', '-pix_fmt', 'yuva444p10le', out], check=True); os.remove(tmp)
INK = (38, 28, 20); CREAM = (255, 241, 214)
GEO = {'W': (926, 248, 200), 'M': (915, 222, 240)}   # 头中心 x、眼线 y、头半宽（含留白）
def head_box(s, ey):
    # 主持人戴黑头罩：取镜头 0.4 s 处一帧，在眼线上下找很暗的像素列，得到头的左右边，两侧各留 60 px
    f = pjoin(R, 'source', 'conform', s.get('file', ''))
    if not s.get('file') or not os.path.exists(f): return None
    raw = subprocess.run([FF, '-v', 'error', '-ss', '0.4', '-i', f, '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'gray', '-'], capture_output=True).stdout
    if len(raw) != 1920 * 1080: return None
    g = np.frombuffer(raw, np.uint8).reshape(1080, 1920)[max(0, ey - 150):ey + 60, 400:1500]
    cnt = (g < 45).sum(0); cols = np.nonzero(cnt > 25)[0]
    if len(cols) < 40: return None
    runs = np.split(cols, np.nonzero(np.diff(cols) > 8)[0] + 1)   # 取暗像素最多的连续一段（排除台灯、书架等别的暗物）
    run = max(runs, key=lambda c: cnt[c].sum()); l, r = 400 + run[0], 400 + run[-1]
    if r - l > 700: return None
    return (l + r) / 2, (r - l) / 2 + 110   # 留白 60→110：用户 10-22“和脸保持合适距离，不要贴太近”，006 v1 自审两处仍贴近
LAYOUT = os.environ.get('KW_LAYOUT', 'C')   # C：抠像分层（用户 10-27 选 C，风格 v11 现行，默认）；A：字在最上层（KW_LAYOUT=A，老做法）
KC_INK = (58, 46, 38)
def kw_c(s, L, Rt, a, b, out):
    """C 做法：主持人遮罩（matte.py，SAM2.1）量头的中线和字所在高度上人物两侧的边，左右各按自己的边藏进同样多（约 0.15 个字）；
    字号从 130 往下，直到两边都在画面安全区内（左右各 60 px）。每帧：字的不透明度 ×（1 − 人物遮罩），人和手在字前。"""
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from matte import alpha_of
    src = pjoin(R, 'source', 'conform', s['file']); cache = pjoin(R, 'tmp', 'matte', os.path.splitext(s['file'])[0] + '.mkv')
    al = alpha_of(src, cache, u8=True); n = len(al)
    m = al[n // 2] > 127; rows = np.where(m.any(1))[0]; top = int(rows[0])
    cs = [];
    for r in range(top + 32, top + 119):
        xs = np.where(m[r])[0]
        if len(xs): cs.append((xs[0] + xs[-1]) / 2)
    y = int(top + 0.075 * 1080); ls_, rs_ = [], []
    for r in range(y + 15, min(1080, y + 115)):
        xs = np.where(m[r])[0]
        if len(xs): ls_.append(xs[0]); rs_.append(xs[-1])
    hx0, hx1 = float(min(ls_)), float(max(rs_))
    KO = PLAN.get('kw_out', {}).get(s['p'])   # plan 的 kw_out：{段: 像素}，这一处不往头后藏，按整段人物边缘再往外让这么多（006 v1.2 用户：1:37“离头远一点，遮挡太严重”）
    def render(hx0, hx1):
        sz = 130
        while sz > 64:
            f = FK(sz); tk = 0.15 * sz if KO is None else -float(KO)
            if hx0 + tk - f.getlength(L) >= 60 and hx1 - tk + f.getlength(Rt) <= 1860: break
            sz -= 4
        f = FK(sz); tk = 0.15 * sz if KO is None else -float(KO)
        img = Image.new('RGBA', (1920, 1080), (0, 0, 0, 0)); dr = ImageDraw.Draw(img)
        dr.text((hx0 + tk - f.getlength(L), y), L, font=f, fill=KC_INK + (255,)); dr.text((hx1 - tk, y), Rt, font=f, fill=KC_INK + (255,))
        g = np.array(img.filter(ImageFilter.GaussianBlur(6))); g[..., :3] = 245; g[..., 3] = (g[..., 3] * 0.55).astype(np.uint8)
        kwim = np.array(Image.alpha_composite(Image.fromarray(g), img)); ka = kwim[..., 3].astype(np.float32) / 255
        f0 = int(round((a - s['t0']) * FR)); nf = int(round((b - a) * FR)); fd = int(round(0.25 * FR))
        p = subprocess.Popen([FF, '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'rgba', '-s', '1920x1080', '-r', str(FR), '-i', '-',
                              '-c:v', 'prores_ks', '-profile:v', '4444', '-pix_fmt', 'yuva444p10le', out], stdin=subprocess.PIPE)
        hid = []
        for i in range(nf):
            fa = min(1.0, (i + 1) / fd, (nf - i) / fd); pa = al[min(n - 1, f0 + i)].astype(np.float32) / 255
            aa = ka * (1 - pa) * fa; fr = kwim.copy(); fr[..., 3] = (aa * 255).round().astype(np.uint8); p.stdin.write(fr.tobytes())
            if i % 10 == 0: hid.append(float(1 - (aa.sum() / max(1e-6, ka.sum() * fa))))
        p.stdin.close(); p.wait()
        info = dict(size=sz, y=y, edges=[round(hx0), round(hx1)], hidden_max=round(max(hid), 3), hidden_mean=round(float(np.mean(hid)), 3))
        return info
    info = render(hx0, hx1)
    if info['hidden_max'] > 0.10 or KO is not None:   # 人在这一镜里动得多，中间帧量的边不够：按字出现期间每一帧的人物边缘取最外侧重排一次（006 v1.2 第 2 遍：“防”被头挡成“方”）
        f0 = int(round((a - s['t0']) * FR)); nf = int(round((b - a) * FR)); u0, u1 = hx0, hx1
        for i in range(f0, min(n, f0 + nf), 3):
            mm = al[i] > 127
            for r in range(y + 15, min(1080, y + 115)):
                xs = np.where(mm[r])[0]
                if len(xs): u0 = min(u0, float(xs[0])); u1 = max(u1, float(xs[-1]))
        print('kwc', s['p'], 'hidden', info['hidden_max'], '-> union edges', round(u0), round(u1), flush=True); info = render(u0, u1); info['edges_from'] = 'union'
    json.dump(info, open(out + '.json', 'w', encoding='utf-8')); print('kwc', s['p'], info, flush=True); return info
# 关键词的字只认 plan（10-27 提效 C5：以前剪辑表里有一份副本，只改 plan 不生效，白跑过一遍片）。
# 剪辑表里带关键词的镜头和 plan 里带关键词的主持人块按时间顺序一一对应；数目对不上就停下，不悄悄覆盖。
_LS = {l['id']: l['script'] for l in LINES}; _ids = list(_LS)
def _hk(h):   # plan 主持人块按出现位置排序：段号，再按锚定短语在本段原稿里的位置（plan 的顺序不一定是时间顺序：007 P15 两块就是倒着写的）
    p, ph = h['a'][0], h['a'][1]; return (_ids.index(p) if p in _ids else 999, _LS.get(p, '').find(ph) if ph else 0)
_pk = [h['kw'] for h in sorted([h for h in PLAN.get('host', []) if h.get('kw')], key=_hk)]; _sk = sorted([s for s in E['segs'] if s['kind'] == 'host' and s.get('kw')], key=lambda s: s['t0'])
_ek = [list(s['kw']) for s in _sk]
_mm = [(list(k), e) for k, e in zip(_pk, _ek) if list(k) != e]
if _mm and (sorted(map(tuple, _ek)) == sorted(map(tuple, map(list, _pk))) or any(k in _ek for k, e in _mm)):   # 只是换了位置、或改成了别处已有的字 → 多半是对应错了，不覆盖
    sys.exit('[kwsub] plan 和剪辑表的关键词对不上顺序（同一组字换了位置），停下：先重跑 edl.py 或查 plan 的 host 顺序')
if len(_pk) != len(_sk): sys.exit(f'[kwsub] plan 里带关键词的主持人块 {len(_pk)} 个，剪辑表里 {len(_sk)} 个，对不上：先重跑 edl.py')
for _s, _k in zip(_sk, _pk):
    if list(_s['kw']) != list(_k): print('kw 以 plan 为准', _s['p'], _s['kw'], '->', _k, flush=True); _s['kw'] = list(_k)
    _n = len(''.join(_k)); _need = max(2.0, _n / 5 + 0.6); _d = _s['t1'] - _s['t0'] - 0.2
    if _d < _need - 0.05: print(f"[kwsub] 提示：{_s['p']}「{' / '.join(_k)}」{_n} 字要 {_need:.1f} s，这镜只能放 {_d:.1f} s（缩字或重跑 edl 加长）", flush=True)
    if LAYOUT == 'C' and abs(len(_k[0]) - len(_k[1])) > 1: print(f"[kwsub] 提示：{_s['p']}「{' / '.join(_k)}」左右字数差 >1", flush=True)
# 近景主持人镜头不放关键词（字会压脸）。2026-11-03：原来静默跳过，008 漏了关键词没人发现 → 只有 plan 的 kw_skip 写了「有意不放」才跳，否则先停下（一次列全）
_KS = PLAN.get('kw_skip', {})   # {段号: "有意不放：理由"}
_near = [s for s in E['segs'] if s['kind'] == 'host' and s.get('kw') and s['framing'] not in GEO]
_bad = [s for s in _near if '有意不放' not in str(_KS.get(s['p'], ''))]
if _bad: sys.exit('[kwsub] 关键词落在近景主持人镜头（放不下）：' + '；'.join(f"{s['p']} {s['t0']:.2f}s「{' / '.join(s['kw'])}」" for s in _bad)
                  + '。二选一：重排 plan 让关键词落在全/中景；或在 plan 的 kw_skip 写 {段号: "有意不放：理由"}')
kw = []
for s in E['segs']:
    if s['kind'] != 'host' or not s.get('kw'): continue
    if s['framing'] not in GEO: print('kw skipped (近景，plan 有意不放)', s['p'], _KS[s['p']], flush=True); continue
    L, Rt = s['kw']; cx, ey, hw = GEO[s['framing']]; sz = 92
    hd = head_box(s, ey)
    if hd: cx, hw = hd   # 按这一镜实际的头罩位置放字（2026-10-26 自审：固定位置在部分动作片段上字压到头）
    while sz > 56 and (cx - hw - FK(sz).getlength(L) < 60 or cx + hw + FK(sz).getlength(Rt) > 1860): sz -= 4
    a = s['t0'] + 0.15; b = s['t1'] - 0.05
    if DRY: kw.append(dict(file='', t0=round(a, 3), t1=round(b, 3), kind='kwc' if LAYOUT == 'C' else 'kwa', text=f'{L} / {Rt}')); continue
    if LAYOUT == 'C':   # 抠像分层：字放大、内侧藏到人后面，人和手在字前（3.0 qi-compositing“主持人关键词抠像分层”；007 v1.1 起）
        fn = f"kwc_{s['p']}_{int(a * 10)}_{HX(L, Rt, a, b, *([PLAN['kw_out'][s['p']]] if s['p'] in PLAN.get('kw_out', {}) else []))}.mov"; info = {}
        out_kw = os.path.join(PD, fn)
        try:
            if not os.path.exists(out_kw): info = kw_c(s, L, Rt, a, b, out_kw)
            else: info = json.load(open(out_kw + '.json', encoding='utf-8'))
            kw.append(dict(file=fn, t0=round(a, 3), t1=round(b, 3), kind='kwc', text=f'{L} / {Rt}', **info)); continue
        except Exception as ex: print('kwc failed, fallback to A', s['p'], repr(ex)[:200], flush=True)   # 抠像失败退回 A 做法（字在最上层），记进报告
    f = FK(sz)
    def d(dr): dr.text((cx - hw - f.getlength(L), ey), L, font=f, fill=INK + (255,), anchor='lm'); dr.text((cx + hw, ey), Rt, font=f, fill=INK + (255,), anchor='lm')
    im = shadowed((1920, 1080), d, blur=10, sh_alpha=200, off=(0, 0), shcol=(255, 248, 235))   # 字压到墙上的画时靠浅色光晕托住（006 v1 自审）
    fn = f"kwa_{s['p']}_{int(a * 10)}_{HX(L, Rt, a, b)}.mov"
    out_kw = os.path.join(PD, fn)
    if not os.path.exists(out_kw): still_mov(im, out_kw, b - a)
    kw.append(dict(file=fn, t0=round(a, 3), t1=round(b, 3), kind='kwa', text=f'{L} / {Rt}', size=sz))
for p, phrase in PLAN.get('bkw', []):
    cs = ''.join(c for _, _, c in W[p]); i = cs.index(phrase); a = W[p][i][0] - 0.1; b = W[p][i + len(phrase) - 1][1] + 1.2
    seg = next((s for s in E['segs'] if s['t0'] <= (a + b) / 2 < s['t1']), None)
    if not seg or seg['kind'] != 'broll': print('bkw not on broll', p, phrase, seg and seg['kind']); continue
    a = max(a, seg['t0'] + 0.1); need = max(2.0, len(phrase) / 5 + 0.6); cross = ''
    # 2026-11-03（008 v1.3 S7 质检，kwsubfix8 A5 收进工具）：字不跨切点——先收在本镜切点前 0.05 s；不够读把出字往前提（仍在本镜里）
    b = min(max(b, a + need), seg['t1'] - 0.05)
    if b - a < need: a = max(seg['t0'] + 0.1, b - need)
    if b - a < need - 0.05:   # 本镜整镜都不够读：才跨到相邻的补充画面（先往后、再往前），并提示（改 plan 换个落点更好）
        end = seg['t1']; nx = next((s2 for s2 in E['segs'] if abs(s2['t0'] - end) < 0.02 and s2['kind'] == 'broll'), None)
        if nx: b = min(a + need, nx['t1'] - 0.05); cross = f'跨到后一镜 {nx["t0"]:.2f}'
        if b - a < need:
            st = seg['t0']; pv = next((s2 for s2 in E['segs'] if abs(s2['t1'] - st) < 0.02 and s2['kind'] == 'broll'), None)
            if pv: a = max(pv['t0'] + 0.1, b - need); cross += f' 跨到前一镜 {pv["t0"]:.2f}'
        print(f'[kwsub] 提示：补充画面关键词「{phrase}」本镜 {seg["t0"]:.2f}–{seg["t1"]:.2f} 只有 {seg["t1"] - seg["t0"] - 0.15:.2f} s，要 {need:.2f} s：{cross or "前后都不是补充画面，按短的放"}（跨切点，最好改 plan 换落点）', flush=True)
    if DRY: kw.append(dict(file='', t0=round(a, 3), t1=round(b, 3), kind='kwb', text=phrase, cross=cross)); continue
    im = Image.new('RGBA', (1920, 1080), (0, 0, 0, 0)); band = np.zeros((1080, 1920, 4), np.uint8); band[:300, :, 3] = np.linspace(120, 0, 300).astype(np.uint8)[:, None]; im.alpha_composite(Image.fromarray(band))
    f = FK(84); w = f.getlength(phrase); im.alpha_composite(shadowed((1920, 1080), lambda dr: dr.text(((1920 - w) / 2, 92), phrase, font=f, fill=CREAM + (255,))))
    fn = f'kwb_{p}_{HX(phrase, a, b)}.mov'
    out_kw = os.path.join(PD, fn)
    if not os.path.exists(out_kw): still_mov(im, out_kw, b - a)
    kw.append(dict(file=fn, t0=round(a, 3), t1=round(b, 3), kind='kwb', text=phrase, **({'cross': cross} if cross else {})))
# ---------- 人名条（3.0 shu-names-maps；plan 的 names：[[段, 名字, 身份]]）：名字第一次说出时出，下方三分之一靠左、字幕之上；落在全屏图形上的不出
_names_list = PLAN.get('names', [])
FN, FI = (FK(60), load_font('ui', 32)) if _names_list else (None, None)
for p, name, ident in _names_list:
    cs = ''.join(c for _, _, c in W[p]); i = cs.find(name)
    if i < 0: print('name not found', p, name); continue
    a = W[p][i][0] - 0.05; need = max(2.0, len(name + ident) / 6 + 0.5); b = a + need + 0.3
    seg = next((s for s in E['segs'] if s['t0'] <= a + 0.3 < s['t1']), None)
    if not seg or seg['kind'] == 'gfx': print('name on gfx, skipped', p, name); continue
    nxt = next((s for s in E['segs'] if s['t0'] > a and s['kind'] == 'gfx'), None)
    if nxt and b > nxt['t0'] - 0.1: b = nxt['t0'] - 0.1
    if b - a < need - 0.3: print('name too short before gfx, skipped', p, name, round(b - a, 2)); continue
    if DRY: kw.append(dict(file='', t0=round(a, 3), t1=round(b, 3), kind='kwn', text=name)); continue
    im = Image.new('RGBA', (1920, 1080), (0, 0, 0, 0)); x0, y0 = 150, 820
    def d(dr):
        dr.rectangle([x0, y0 + 6, x0 + 6, y0 + (118 if ident else 70)], fill=(196, 58, 40, 255))
        dr.text((x0 + 26, y0), name, font=FN, fill=CREAM + (255,))
        if ident: dr.text((x0 + 28, y0 + 76), ident, font=FI, fill=(235, 225, 205, 255))
    im.alpha_composite(shadowed((1920, 1080), d, blur=6, sh_alpha=210, off=(2, 3)))
    fn = f'kwn_{p}_{int(a * 10)}_{HX(name, ident, a, b)}.mov'
    out_kw = os.path.join(PD, fn)
    if not os.path.exists(out_kw): still_mov(im, out_kw, b - a)
    kw.append(dict(file=fn, t0=round(a, 3), t1=round(b, 3), kind='kwn', text=name + (' ' + ident if ident else '')))
kw.sort(key=lambda k: k['t0'])
json.dump(kw, open(os.path.join(DD, 'kw.json') if DRY else os.path.join(PD, 'kw.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print(len(kw), 'keywords')
