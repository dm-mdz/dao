# 按段画面需求检索镜头库，每个检索词取前 N 个，拼成带编号的候选图（AI 看图精选）。PC 上运行（gpu-tools venv）。
# python cands.py <工程根> <输出目录> [段...]   环境变量 NCAND（默认 8）
import json, sys, os, io, urllib.request, urllib.parse
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, load_font  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = sys.argv[1].rstrip('\\/') + '/'; OUT = sys.argv[2].rstrip('\\/') + '/'; ONLY = set(sys.argv[3:]); API = os.environ.get('BROLL_API', 'http://127.0.0.1:43209')
os.makedirs(OUT, exist_ok=True); N = int(os.environ.get('NCAND', '8'))
NEED = json.load(open(R + 'production/画面需求_v1.json', encoding='utf-8'))
FONT = load_font('ui', 15, fallback_ok=True)
def get(p):
    for k in range(4):
        try: return urllib.request.urlopen(API + p, timeout=60).read()
        except Exception:
            if k == 3: raise
ANC = ['中国古代史180集', '中国通史100集', '纪录片中国']
MODERN = ['新片场', 'Pexels']   # 现代实拍的镜头库系列；pickext.py 用同一份判断古今
def search(q, modern, extra=None):
    if modern:   # 现代实拍：网盘新片场 + 本地入库的图库（各期 source\新片场、source\Pexels，2026-10-28 加 Pexels）
        it = []
        for se in MODERN:
            prm = {'q': q, 'limit': N, 'mindur': '1.5', 'series': se}
            it += json.loads(get('/api/search?' + urllib.parse.urlencode(prm)))['items']
        it.sort(key=lambda x: -x['score']); return it[:N]
    it = []
    for se in ANC:
        prm = {'q': q, 'limit': N, 'mindur': '1.5', 'series': se, 'type': '情景再现,实拍,文物特写,书画,航拍,动画'}
        if extra: prm.update(extra)
        it += json.loads(get('/api/search?' + urllib.parse.urlencode(prm)))['items']
    it.sort(key=lambda x: -x['score']); return it[:N]
res = json.load(open(OUT + 'cands.json', encoding='utf-8')) if os.path.exists(OUT + 'cands.json') else {}
for p, needs in NEED.items():
    if p.startswith('_') or (ONLY and p not in ONLY): continue
    rows = []
    for b in needs:
        if b['kind'] not in ('broll', 'modern'): continue
        for q in b['q']:
            it = search(q, b['kind'] == 'modern'); rows.append((q, it)); res[f'{p}|{q}'] = it
    if not rows: continue
    W, H = 256, 144; S = Image.new('RGB', (N * W, len(rows) * (H + 40)), (24, 24, 24)); d = ImageDraw.Draw(S)
    for ri, (q, it) in enumerate(rows):
        y = ri * (H + 40); d.text((4, y + 2), f'{p} R{ri} {q}', fill=(255, 220, 120), font=FONT)
        for ci, x in enumerate(it):
            th = x['thumbs']
            try: im = Image.open(io.BytesIO(get('/thumb/' + urllib.parse.quote(x['md5'] + '/' + th[len(th) // 2])))).convert('RGB').resize((W, H))
            except Exception: im = Image.new('RGB', (W, H), (60, 0, 0))
            S.paste(im, (ci * W, y + 22)); d.text((ci * W + 3, y + 22 + H - 20), f"{ci} {x['dur']}s {x['type']}{' 字' if x['sub'] else ''} {(x['title'] or '')[:8]}", fill=(255, 255, 255), font=FONT, stroke_width=1, stroke_fill=(0, 0, 0))
    S.save(OUT + f'{p}.jpg', quality=80); print(p, len(rows), flush=True)
json.dump(res, open(OUT + 'cands.json', 'w', encoding='utf-8'), ensure_ascii=False)
