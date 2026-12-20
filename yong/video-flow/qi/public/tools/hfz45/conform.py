# 素材落地（006/007 共用，005 conform5 + rife_broll5 + rife_host5 的做法）：按剪辑表把每个 B-roll / 主持人镜头裁成 1920×1080，
# RIFE 补帧到 30p（硬切处不混帧），ProRes HQ → source/conform；文件名写回剪辑表。已存在跳过。PC 上 gpu-tools 环境运行。
# 裁切（去台标、原片字幕、黑边）：中国通史100集 0.82 画面@左上（右侧竖排台标、底部字幕都在外）；纪录片中国 1654×930@133,150（去左上/右上台标）；
# 中国古代史180集（720×576 带黑边，字幕在黑边里、台标右下）569×320@10,92；新片场只缩放。主持人：全/中/近 = 1.0/1.3/1.6 倍，烘进素材。
# 额外裁切 xcrop.json：{文件名: [保留比例, 水平锚, 垂直锚]}（成片整帧 OCR 查出原片字时用）。
# 只补改动过的镜头：同源同入点、已有更长的结果就直接截前 n 帧（reuse）。
# 用法：python conform.py <工程根> <ver>
import json, sys, subprocess, os, glob, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, to_local, norm_root, ffmpeg_bin  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = norm_root(sys.argv[1]); VER = sys.argv[2]; FR = 30
FF = ffmpeg_bin('ffmpeg')
EP = pjoin(R, 'review', 'v1', f'edl_{VER}.json'); E = json.load(open(EP, encoding='utf-8'))
C = pjoin(R, 'source', 'conform'); os.makedirs(C, exist_ok=True); TMP = pjoin(R, 'tmp', 'rife'); os.makedirs(TMP, exist_ok=True)
ARL = os.path.normpath(os.path.join(R, '..', '..', '共用素材', 'A-roll动作库'))
RIFE = VP('rife_script')
_xcp = pjoin(R, 'production', 'xcrop.json')
XC = json.load(open(_xcp, encoding='utf-8')) if os.path.exists(_xcp) else {}
def zfix(p): return to_local(p) if p else p
def crop(s):
    se, w, h = s['series'], s['w'], s['h']
    if se == '中国通史100集': return f'crop={int(w * 0.82) // 2 * 2}:{int(w * 0.82 * 9 / 16) // 2 * 2}:0:0'
    if se == '纪录片中国': return 'crop=1654:930:133:150'
    if se == '中国古代史180集': return 'crop=569:320:10:92' if (w, h) == (720, 576) else f'crop={w}:{int(w * 9 / 16) // 2 * 2}'
    if w * 9 != h * 16: return f'crop={h * 16 // 9 // 2 * 2}:{h}'
    return None
log = open(pjoin(R, 'tmp', f'conform_{VER}.log'), 'a', encoding='utf-8')
def run(src, out, ss, to, fps, vf, n):
    tmp = os.path.join(TMP, os.path.basename(out)); t0 = time.time()
    r = subprocess.run([sys.executable, RIFE, src, tmp, '--fps', f'{fps:.6f}', '--ss', f'{ss:.3f}', '--to', f'{to:.3f}', '--vf', vf, '--size', '1920x1080', '--codec', 'prores'], capture_output=True, text=True, errors='replace')
    if r.returncode or not os.path.exists(tmp):
        log.write(f'RIFE FAIL {out} {r.stderr[-400:]}\n'); log.flush()   # 退回 ffmpeg 补帧
        subprocess.run([FF, '-v', 'error', '-y', '-ss', f'{ss:.3f}', '-i', src, '-an', '-vf', vf + f',setpts=PTS*{30 / fps:.6f},minterpolate=fps=30:mi_mode=mci:mc_mode=aobmc:vsbmc=1', '-frames:v', str(n), '-c:v', 'prores_ks', '-profile:v', '3', '-pix_fmt', 'yuv422p10le', out], check=True)
    else:
        subprocess.run([FF, '-v', 'error', '-y', '-i', tmp, '-vf', 'setpts=N/(30*TB),tpad=stop_mode=clone:stop_duration=0.5', '-r', '30', '-frames:v', str(n),
                        '-c:v', 'prores_ks', '-profile:v', '3', '-pix_fmt', 'yuv422p10le', out], check=True)
        os.remove(tmp)
    log.write(f'{os.path.basename(out)} {n} {round(time.time() - t0, 1)}\n'); log.flush()
def reuse(name, n, pre, suf):   # 只补改动过的镜头（10-27 提效 C6）：同一源、同一入点、同裁切/景别/速度，已有更长的补帧结果 → 直接截前 n 帧（ProRes 帧内编码，-c copy 不重编码）
    best = None
    for p in glob.glob(os.path.join(C, pre + '_*' + suf + '.mov')):
        rest = os.path.basename(p)[len(pre) + 1:-len(suf + '.mov')]
        if rest.isdigit() and int(rest) >= n and (best is None or int(rest) < best[0]): best = (int(rest), p)
    if not best: return False
    out_p = os.path.join(C, name)
    r = subprocess.run([FF, '-v', 'error', '-y', '-i', best[1], '-map', '0:v:0', '-frames:v', str(n), '-c', 'copy', out_p], capture_output=True)
    ok = r.returncode == 0 and os.path.exists(out_p)
    log.write(f'{name} {n} reuse {os.path.basename(best[1])} {"ok" if ok else "FAIL"}\n'); log.flush(); return ok
for s in E['segs']:
    n = s['f1'] - s['f0']
    if s['kind'] == 'broll':
        sp = s['speed']; vf = [c for c in [crop(s)] if c]
        name = f"B_{s['p']}_{s['md5'][:6]}_{s['idx']}_{s['inn']:.1f}_{n}".replace('.', 'p')
        k = XC.get(name) or next((v for kk, v in XC.items() if name.split('_')[:4] == kk.split('_')[:4]), None)   # 按 段_源_镜号 匹配：重新计时后文件名里的帧数会变（006 v1.1 发现裁切键失配）
        if k: vf.append(f'crop=iw*{k[0]}:ih*{k[0]}:iw*{(1 - k[0]) * k[1]:.4f}:ih*{(1 - k[0]) * k[2]:.4f}'); name += f'_x{int(k[0] * 1000)}'
        vf.append('scale=1920:1080:flags=lanczos'); name += '.mov'; s['file'] = name
        out_p = os.path.join(C, name)
        if os.path.exists(out_p): continue
        _b = f"B_{s['p']}_{s['md5'][:6]}_{s['idx']}_{s['inn']:.1f}".replace('.', 'p')
        if reuse(name, n, _b, name[len(_b) + len(str(n)) + 1:-4]): continue
        run(zfix(s['src']), out_p, s['inn'], s['inn'] + s['src_len'] + 0.6, 30 / sp, ','.join(vf), n)
    elif s['kind'] == 'host':
        sp = s.get('speed', 1); inn = max(s['inn'], 0.05); fr = s.get('framing', 'W'); k, ax, ay = {'W': (1.0, 0.5, 0.5), 'M': (1.3, 0.5, 0.3), 'C': (1.6, 0.62, 0.2)}[fr]
        name = f"H_{s['p']}_{s['ar']}_{inn:.2f}_{n}_{fr}".replace('.', 'p') + (f"_s{int(round(sp * 100))}" if abs(sp - 1) > 0.001 else '') + '.mov'; s['file'] = name
        out_p = os.path.join(C, name)
        if os.path.exists(out_p): continue
        _h = f"H_{s['p']}_{s['ar']}_{inn:.2f}".replace('.', 'p')
        if reuse(name, n, _h, name[len(_h) + len(str(n)) + 1:-4]): continue
        src = glob.glob(os.path.join(ARL, s['ar'] + '_*.mp4'))[0]
        vf = (f'crop=iw/{k}:ih/{k}:(iw-iw/{k})*{ax}:(ih-ih/{k})*{ay},' if k > 1 else '') + 'scale=1920:1080:flags=lanczos'
        if sp > 1.001:   # 2026-10-29：主持人提速（host_speed）：直接按时间压缩取帧，不走 RIFE；时间戳强制从 0 起（不然本机 ffmpeg 出的文件首帧时间是 1/30 s，达芬奇里每个主持人镜头开头多一帧黑，009 v1.2 qa 查出 26 处）
            subprocess.run([FF, '-v', 'error', '-y', '-ss', f'{inn:.3f}', '-i', src, '-an', '-vf', vf + f',setpts=(PTS-STARTPTS)/{sp:.6f},fps=30,setpts=N/30/TB', '-frames:v', str(n), '-c:v', 'prores_ks', '-profile:v', '3', '-pix_fmt', 'yuv422p10le', out_p], check=True)
            log.write(f'{name} {n} speedup {sp:.3f}\n'); log.flush()
        else: run(src, out_p, inn, inn + n / FR * sp + 0.6, 30 / sp, vf, n)
    elif s['kind'] == 'gfx':
        s['file'] = f"G_{s['gfx']}_v1.mov"
json.dump(E, open(EP, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
log.write('DONE\n'); log.close(); print('DONE')
