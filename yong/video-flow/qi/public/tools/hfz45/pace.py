# 按句节奏（2026-10-29 起，替代 narr.py 的“按段落标签整段变速 + 段内停顿统一压平”）：
# 把已装配好的旁白按原稿标点切成小句，每句按节奏表定的目标语速单独变速（atempo，保音高），句后停顿按节奏表重排，再拼回一条。
# 依据：用户 10-29 13:33“有的地方特别赶有的地方特别慢……该快的地方快，该慢的地方慢”；fa-direction-design“语速服从语气”、shu-rhythm“不先全局变速”。
# 用法：python pace.py <工程根> <源版本> <新版本> <节奏表.json>
#   源版本要有 review/v1/narration_<源>.wav 和逐字时间 words_<源>.json（asr 步骤产出）。
#   节奏表（pace_plan.py 生成，可手改）：{"units": [{"k": 段, "i": 序号, "text": 小句, "rate": 目标纯语速(字/秒), "pause": 句后停顿秒}], "lead": 0.4, "tail": 1.5}
# 输出：review/v1/narration_<新>.wav、narr_timing_<新>.json（ST 段起止，供后面步骤用）、pace_<新>.json（每句实际变速倍率、停顿）。
import json, sys, re, subprocess, numpy as np
R = sys.argv[1].rstrip('\\/') + '/'; SRC, DST = sys.argv[2], sys.argv[3]; PLAN = json.load(open(sys.argv[4], encoding='utf-8'))
V = R + 'review/v1/'; SR = 48000
W = json.load(open(V + f'words_{SRC}.json', encoding='utf-8'))
def load(p):
    b = subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-f', 'f32le', '-ac', '2', '-ar', str(SR), '-'], capture_output=True, check=True).stdout
    return np.frombuffer(b, np.float32).reshape(-1, 2).copy()
def atempo(x, r):
    if abs(r - 1) < 0.003: return x
    b = subprocess.run(['ffmpeg', '-v', 'error', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-', '-af', f'atempo={r:.5f}', '-f', 'f32le', '-'], input=x.astype(np.float32).tobytes(), capture_output=True, check=True).stdout
    return np.frombuffer(b, np.float32).reshape(-1, 2).copy()
def fade(x, ms=8):
    n = min(len(x) // 2, int(SR * ms / 1000))
    if n > 0:
        r = np.linspace(0, 1, n, dtype=np.float32)[:, None]; x[:n] *= r; x[-n:] *= r[::-1]
    return x
A = load(V + f'narration_{SRC}.wav')
U = PLAN['units']
# 每个小句在源旁白里的起止：按段内字序对齐逐字时间
pos = {}; seg = []
for u in U:
    k = u['k']; w = [x for x in W[k] if x[2].strip()]; p0 = pos.get(k, 0); n = u['n']
    ws = w[p0:p0 + n]; pos[k] = p0 + n
    if not ws: raise SystemExit(f'对不上：{k} {u["text"]}')
    seg.append([ws[0][0], ws[-1][1]])
# 切点：两句之间空隙的中点（不碰字）；每句音频 = [上一切点, 下一切点]，再去掉首尾静音
cuts = [max(0.0, seg[0][0] - 0.06)]
for j in range(len(seg) - 1):
    a, b = seg[j][1], seg[j + 1][0]; cuts.append((a + b) / 2 if b > a else b)
cuts.append(min(len(A) / SR, seg[-1][1] + 0.25))
def trim(x, keep_head=0.03, keep_tail=0.09, th=10 ** (-48 / 20)):
    m = np.abs(x).max(1); idx = np.where(m > th)[0]
    if not len(idx): return x
    a = max(0, idx[0] - int(keep_head * SR)); b = min(len(x), idx[-1] + int(keep_tail * SR)); return x[a:b]
# 语速按“句”定（同一句的小句同一个倍率，保留配音自己的句内抑扬）：源语速 = 句内字数 ÷ 各小句发声时长之和
SENT = {}
for j, u in enumerate(U):
    sid = u.get('sent', j); x = SENT.setdefault(sid, [0, 0.0]); x[0] += u['n']; x[1] += seg[j][1] - seg[j][0]
def onset_offset(y, rel=-35):
    m = 20 * np.log10(np.abs(y).max(1) + 1e-9); pk = m.max(); idx = np.where(m > pk + rel)[0]
    return (idx[0] / SR, (len(y) - idx[-1]) / SR) if len(idx) else (0.0, 0.0)
Ys = []; log = []
for j, u in enumerate(U):
    x = A[int(cuts[j] * SR):int(cuts[j + 1] * SR)]
    n, talk = SENT[u.get('sent', j)]; cur = n / talk if talk > 0 else u['rate']
    r = float(u['tempo']) if 'tempo' in u else float(np.clip(u.get('rate_cmd', u['rate']) / cur, 0.82, 1.22))   # 2026-10-29 改：节奏表直接给倍率（在配音原有的抑扬上小幅加减），不再把每句硬拉到一个目标字数   # rate_cmd：校准后的指令语速（pace_calib.py 按上一遍实测修正），没有就用目标语速
    y = fade(trim(atempo(trim(x), r), keep_head=0.02, keep_tail=0.06, th=10 ** (-42 / 20)))
    h, t_ = onset_offset(y); Ys.append((y, h, t_)); log.append(dict(k=u['k'], text=u['text'], src_rate=round(cur, 2), target=u['rate'], tempo=round(r, 3), pause=u['pause']))
# 拼接：句后停顿 = 两段人声之间真正的空白（扣掉各自首尾残留的弱音），至少 0.03 s
out = [np.zeros((int(PLAN.get('lead', 0.4) * SR), 2), np.float32)]; t = PLAN.get('lead', 0.4); ST = {}
for j, u in enumerate(U):
    y, h, tl = Ys[j]; k = u['k']
    ST.setdefault(k, {'t0': round(t + h, 3)})
    out.append(y); t += len(y) / SR; ST[k]['t1'] = round(t - tl, 3); log[j]['dur'] = round(len(y) / SR, 2)
    if j + 1 < len(U): p = max(0.03, u['pause'] - tl - Ys[j + 1][1])
    else: p = PLAN.get('tail', 1.5)
    out.append(np.zeros((int(p * SR), 2), np.float32)); t += p
Y = np.concatenate(out)
pk = np.abs(Y).max(); Y = Y / pk * 10 ** (-1.5 / 20) if pk > 10 ** (-1.5 / 20) else Y
import tempfile, os; tmp = os.path.join(tempfile.gettempdir(), f'_pace_{DST}_{os.getpid()}.f32')   # 临时文件放系统临时目录（工程目录里删不掉）
open(tmp, 'wb').write(Y.astype(np.float32).tobytes())
subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', tmp, '-af', 'loudnorm=I=-16:TP=-1.5:LRA=11', '-ar', str(SR), '-c:a', 'pcm_s24le', V + f'narration_{DST}.wav'], check=True)
os.remove(tmp)
END = round(len(Y) / SR, 3)
T0 = json.load(open(V + f'narr_timing_{SRC}.json', encoding='utf-8'))
json.dump(dict(END=END, LEAD=PLAN.get('lead', 0.4), ST=ST, files=T0.get('files'), config=dict(T0.get('config', {}), pace=sys.argv[4], src=SRC)), open(V + f'narr_timing_{DST}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
json.dump(log, open(V + f'pace_{DST}.json', 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print('narration', DST, END, 's =', f'{int(END // 60)}:{END % 60:04.1f}', 'units', len(U), 'tempo range', min(l['tempo'] for l in log), max(l['tempo'] for l in log))
