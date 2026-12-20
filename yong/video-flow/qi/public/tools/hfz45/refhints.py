"""参考提示（2026-10-28；用户 10-28 16:12：“只是参考，超出不和谐地方要给出理由”）
不是闸，不停链，不判对错：只把超出风格参考值的地方列出来，交给人在「报警逐条结论」里逐条写理由（合理就保留）。
参考值来自频道风格版本（当前频道风格版本）和 shu-aroll-usage，换频道时用环境变量改，不改代码：
  HINT_HOST_GAP=60,90    主持人两次出场间隔参考（秒）
  HINT_HOST_LEN=3,8      主持人单次出场时长参考（秒）
  HINT_KW=30             全片关键词个数参考（约数）
用法：python refhints.py <工程根> <ver>
  读 review/v1/edl_<ver>.json、pkg_<ver>/kw.json（没有就用剪辑表里主持人镜的 kw）
  → review/v1/refhints_<ver>.json、review/v1/refhints_<ver>.md（run_episode 把 md 附在 run_issues 后面）
"""
import json, os, sys
R = sys.argv[1].rstrip('\\/'); VER = sys.argv[2]
def rng(k, d): return [float(x) for x in os.environ.get(k, d).split(',')]
GAP = rng('HINT_HOST_GAP', '60,90'); LEN = rng('HINT_HOST_LEN', '3,8'); KW = float(os.environ.get('HINT_KW', '30'))
E = json.load(open(os.path.join(R, 'review', 'v1', f'edl_{VER}.json'), encoding='utf-8')); END = float(E['END'])   # 剪辑表 END 是秒
segs = sorted(E['segs'], key=lambda s: s['t0'])
app = []   # 主持人出场：相邻主持人镜（中间空 <0.5 s）并成一次
for s in segs:
    if s['kind'] != 'host': continue
    if app and s['t0'] - app[-1][1] < 0.5: app[-1][1] = s['t1']; app[-1][2].append(s['p'])
    else: app.append([s['t0'], s['t1'], [s['p']]])
def mmss(t): return f'{int(t // 60)}:{t % 60:04.1f}'
H = []
pts = [0.0] + [a[0] for a in app]; ends = [0.0] + [a[1] for a in app]
for i in range(1, len(pts)):
    g = pts[i] - ends[i - 1]
    if g > GAP[1]: H.append(dict(项='主持人间隔', 位置=f'{mmss(ends[i-1])} → {mmss(pts[i])}', 实际=f'{g:.0f} s', 参考=f'{GAP[0]:.0f}–{GAP[1]:.0f} s', 段='、'.join(sorted(set(app[i-1][2])))))
if app and END - app[-1][1] > GAP[1]: H.append(dict(项='主持人间隔', 位置=f'{mmss(app[-1][1])} → 片尾 {mmss(END)}', 实际=f'{END - app[-1][1]:.0f} s', 参考=f'{GAP[0]:.0f}–{GAP[1]:.0f} s', 段=''))
for a in app:
    d = a[1] - a[0]
    if d < LEN[0] or d > LEN[1]: H.append(dict(项='主持人单次时长', 位置=mmss(a[0]), 实际=f'{d:.1f} s', 参考=f'{LEN[0]:.0f}–{LEN[1]:.0f} s', 段='、'.join(sorted(set(a[2])))))
kf = os.path.join(R, f'pkg_{VER}', 'kw.json')
nkw = len(json.load(open(kf, encoding='utf-8'))) if os.path.exists(kf) else sum(1 for s in segs if s['kind'] == 'host' and s.get('kw'))
if abs(nkw - KW) > KW * 0.3: H.append(dict(项='关键词个数', 位置='全片', 实际=str(nkw), 参考=f'约 {KW:.0f}', 段=''))
out = dict(ver=VER, 片长=round(END, 1), 主持人出场=len(app), 关键词=nkw, 参考=dict(主持人间隔=GAP, 主持人单次=LEN, 关键词=KW), 提示=H)
json.dump(out, open(os.path.join(R, 'review', 'v1', f'refhints_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
md = ['', f'## 参考提示（不是问题，不按数字判；看着不和谐就改，合理就写理由保留）', '',
      f'片长 {mmss(END)}，主持人出场 {len(app)} 次，关键词 {nkw} 个。', '', '| # | 项 | 位置 | 实际 | 参考 | 涉及段 | 理由 / 处理 |', '|---|---|---|---|---|---|---|']
md += [f"| {i} | {h['项']} | {h['位置']} | {h['实际']} | {h['参考']} | {h['段']} |  |" for i, h in enumerate(H, 1)] or ['| — | 没有超出参考的 |  |  |  |  |  |']
open(os.path.join(R, 'review', 'v1', f'refhints_{VER}.md'), 'w', encoding='utf-8').write('\n'.join(md) + '\n')
print(f'HINTS {len(H)}：主持人 {len(app)} 次，关键词 {nkw} 个')
