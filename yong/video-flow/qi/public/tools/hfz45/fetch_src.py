# 剪辑表里 B-roll 的源片不在本机缓存时，从百度网盘只取用到的那一段（netdisk.py clip，前后各留 1.5 s），并把剪辑表里该镜改指向这段
# 精确取段：用 netdisk.py 的 file_by_path/dlink 拿直链，ffmpeg 解码精确 seek 并重编码（x264 crf 12），片头即 a 秒（netdisk clip 是 -c copy，会从前一个关键帧开始，偏移不准）
# 用法（msys python）：python fetch_src.py <工程根> <ver>   → 改写 review/v1/edl_<ver>.json（原表存 edl_<ver>_fetch前.json）；日志 tmp/fetch_<ver>.log
import json, sys, os, subprocess, sqlite3, shutil
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, to_local  # 本机路径只从 qi/private/config/<电脑名>.json 读
R = norm_root(sys.argv[1]); VER = sys.argv[2]; EP = pjoin(R, 'review', 'v1', f'edl_{VER}.json')
E = json.load(open(EP, encoding='utf-8')); db = sqlite3.connect(os.path.join(to_local(VP('broll_db')), 'broll.sqlite'))
sys.path.insert(0, VP('netdisk_module')); import netdisk as N   # 只调它的函数，凭证由它自己读，本脚本不碰
OUT = os.path.join(VP('broll_cache'), 'clips'); os.makedirs(OUT, exist_ok=True)
if not os.path.exists(EP.replace('.json', '_fetch前.json')): shutil.copy(EP, EP.replace('.json', '_fetch前.json'))
log = open(pjoin(R, 'tmp', f'fetch_{VER}.log'), 'a', encoding='utf-8')
def hms(t): return f'{int(t // 3600):02d}:{int(t % 3600 // 60):02d}:{t % 60:06.3f}'
n_ok = n_fail = 0
for s in E['segs']:
    if s['kind'] != 'broll': continue
    if s.get('src_orig') and not os.path.exists(to_local(s['src'])):   # 以前取过段、但那段文件已坏/不在：先还原到原片坐标再重取
        for k in ('st0', 'st1', 'inn'): s[k] = round(s[k] + s['clip_off'], 3)
        s['src'] = s.pop('src_orig'); s.pop('clip_off', None)
    if os.path.exists(to_local(s['src'])): continue
    nd = db.execute('select netdisk from videos where md5=?', (s['md5'],)).fetchone()
    if not nd or not nd[0]: log.write(f"NO NETDISK {s['md5']}\n"); n_fail += 1; continue
    a = max(0.0, s['st0'] - 1.5); b = s['st1'] + 1.5
    out = os.path.join(OUT, f"{s['md5'][:10]}_{int(a * 10)}_{int(b * 10)}.mp4")
    if not os.path.exists(out):
        try:
            f = N.file_by_path(nd[0]); url = N.dlink(f)
            r = subprocess.run([N.FFMPEG, '-hide_banner', '-loglevel', 'error', '-y', '-user_agent', 'pan.baidu.com', '-ss', hms(a), '-i', url, '-t', f'{b - a:.3f}', '-an',
                                '-c:v', 'libx264', '-crf', '12', '-preset', 'fast', '-pix_fmt', 'yuv420p', out + '.part.mp4'], capture_output=True, text=True, errors='replace')
            ok = r.returncode == 0 and os.path.getsize(out + '.part.mp4') > 50000   # 2026-10-26：曾出现返回 0 但只有 321 字节的空文件
            if ok: os.replace(out + '.part.mp4', out)
            elif os.path.exists(out + '.part.mp4'): os.replace(out + '.part.mp4', out + '.bad')
        except Exception as e: r = None; log.write(f"ERR {s['md5']} {type(e).__name__}\n")
        if not os.path.exists(out): log.write(f"FAIL {s['md5']} {a:.1f}-{b:.1f} rc={r.returncode if r else '-'}\n"); log.flush(); n_fail += 1; continue
    s['src_orig'] = s['src']; s['src'] = out; s['clip_off'] = a
    for k in ('st0', 'st1', 'inn'): s[k] = round(s[k] - a, 3)
    n_ok += 1; log.write(f"ok {os.path.basename(out)}\n"); log.flush()
    json.dump(E, open(EP, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
json.dump(E, open(EP, 'w', encoding='utf-8'), ensure_ascii=False, indent=0)
print('fetched', n_ok, 'failed', n_fail)
