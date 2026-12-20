# 005 v1 三分轨统一增益（第二期 aud4_v17 第 4 步同法）：整体到本期决定 channel.lufs（没有就报错停下，2026-11-10 起）；只给旁白加 −4 dBFS 限幅；叠加超 −2.8 dBFS 的地方局部压配乐和音效（aud_log 标 no_duck 的设计音与 hero_sfx 的戏眼动作除外）；
# 真峰值高于 −1.5 dBTP 再整体回收。分轨相加 = 成片。用法：python3 stems_final.py <工程根> [输入目录] [输出目录]
# 3.0（007 v1.1 起）：认 5 条分轨（narration 人声 / music 音乐 / fx 动作音效 / bg 环境 / des 设计音，shu-sound-design 第 2 节）；没有 fx/bg/des 时按旧的 3 条（narration/music/sfx）。
# 5 条时另写 qa_sfx_sum.wav（fx+bg+des 之和）只给 qa 的 mix_levels 用，不进时间线。
# 版本记录（详细原因见各处行内注释；卡 qi-audio-mix）：
#   1.0  005 v1：目标写死 −14.3 LUFS，旁白 −4 dBFS 限幅，叠加超 −3.3 dBFS 局部压配乐和音效，真峰值高于 −1.5 dBTP 整体回收
#   3.0  007 v1.1：认 5 条分轨（narration/music/fx/bg/des），另写 qa_sfx_sum.wav
#   3.1  2026-11-03（008 v1.3 S7）：①目标响度改读 <工程>/production/本期决定.json 的 channel.lufs（用户 11-02 定 −13），读不到用 −14.3；
#        ②局部压上限 −3.3 → −2.8 dBFS（目标升到 −13 后 −3.3 让局部压涨到 112 段/66 s）；③aud_log 里 no_duck 的设计音（开场栏目声标）豁免局部压，
#        窗口内改让其余分轨、旁白最多让 12 dB，窗口上限再低 1 dB；④局部压平滑去掉首尾卷积边缘。依据 008 production/核对/S7_qa_声音_v13.json
#   3.2  2026-11-28（008 v1.6 器层整改）：扩展支持 aud_log.json sfx 条目携带 hero_sfx: true（与 no_duck 同级保护，不进入全局局部压限削平，
#        并默认在 hero_sfx 窗及前 0.15 s 预备窗内将 bg 环境床瞬时闪避 −5 dB，条目可配 bg_duck_db，平滑进出 0.15 s / 0.35 s）；
#        仍严格守住真峰值 ≤ −1.5 dBTP，100% 向后兼容旧 aud_log.json（无 hero_sfx 字段时与 v3.1 行为零差异）。
import json as _js
import os
import re
import shutil
import subprocess
import sys
import tempfile
import numpy as np

SR = 48000
DEFAULT_HERO_DUR_S = 0.85
DEFAULT_BG_DUCK_DB = -5.0
HERO_PRE_DUCK_S = 0.15
HERO_FADE_IN_S = 0.15
HERO_FADE_OUT_S = 0.35


def _resolve_entry_window(entry, n, sr=SR):
    """解析 aud_log sfx 条目起止采样点，兼容无 t1 的点状音效条目。"""
    t0 = float(entry.get('t', 0.0))
    if entry.get('t1') is not None:
        t1 = float(entry['t1'])
    elif entry.get('end') is not None:
        t1 = float(entry['end'])
    elif entry.get('dur') is not None:
        t1 = t0 + float(entry['dur'])
    elif entry.get('duration') is not None:
        t1 = t0 + float(entry['duration'])
    else:
        t1 = t0 + DEFAULT_HERO_DUR_S
    if t1 <= t0:
        t1 = t0 + DEFAULT_HERO_DUR_S
    s0 = max(0, min(n, int(round(t0 * sr))))
    s1 = max(s0, min(n, int(round(t1 * sr))))
    return t0, t1, s0, s1


def _resolve_track_key(entry, keys, five_tracks):
    """确定豁免条目归属的分轨名（向后兼容 5 轨与旧 3 轨模式）。"""
    cat = entry.get('cat')
    if five_tracks:
        if cat in keys:
            return cat
        return 'fx' if entry.get('hero_sfx') and not entry.get('no_duck') else 'des'
    # 旧 3 轨模式：fx/des/bg 统一落在 sfx 轨
    if cat in keys:
        return cat
    return 'sfx'


def build_exempt_and_bg_duck(sfx_entries, n, keys, five_tracks, sr=SR,
                             default_bg_duck_db=DEFAULT_BG_DUCK_DB,
                             pre_s=HERO_PRE_DUCK_S, fade_in_s=HERO_FADE_IN_S,
                             fade_out_s=HERO_FADE_OUT_S):
    """解析 aud_log.json['sfx']，生成：
    - exw_any: 全局豁免时间窗 (bool[n])
    - exw_by_track: 各轨道独立豁免时间窗 dict[track_key -> bool[n]]
    - bg_duck_env: bg 环境床瞬时闪避包络 (float32[n], 默认 1.0；仅 hero_sfx 触发)
    - hero_count: 命中的 hero_sfx 条目数
    """
    exw_any = np.zeros(n, dtype=bool)
    exw_by_track = {k: np.zeros(n, dtype=bool) for k in keys}
    bg_duck_env = np.ones(n, dtype=np.float32)
    hero_count = 0

    for entry in (sfx_entries or []):
        is_no_duck = bool(entry.get('no_duck'))
        is_hero = bool(entry.get('hero_sfx'))
        if not (is_no_duck or is_hero):
            continue
        t0, t1, s0, s1 = _resolve_entry_window(entry, n, sr)
        if s1 <= s0:
            continue
        tr = _resolve_track_key(entry, keys, five_tracks)
        exw_any[s0:s1] = True
        if tr in exw_by_track:
            exw_by_track[tr][s0:s1] = True

        if is_hero:
            hero_count += 1
            if 'bg' in keys:
                raw_db = entry.get('bg_duck_db', default_bg_duck_db)
                duck_db = -abs(float(raw_db)) if raw_db is not None else default_bg_duck_db
                if duck_db < 0.0:
                    gain = float(10.0 ** (duck_db / 20.0))
                    # 在 [t0 - pre_s, t1] 保持闪避（t0 - pre_s - fade_in_s -> t0 - pre_s 淡入，t1 -> t1 + fade_out_s 淡出；
                    # 若 fade_in_s == pre_s，正好从 t0 - 0.15s 平滑拉低并在 t0 处完全到位）
                    win_pre = max(0.0, float(entry.get('bg_pre_s', pre_s)))
                    f_in = max(0.0, float(entry.get('bg_fade_in_s', fade_in_s)))
                    f_out = max(0.0, float(entry.get('bg_fade_out_s', fade_out_s)))
                    # 闪避起降锚点：t_start = t0 - win_pre 开始拉低，经 f_in 到达目标 gain；
                    # 保持至 t1，随后经 f_out 平滑回升到 1.0。
                    i_start = max(0, min(n, int(round((t0 - win_pre) * sr))))
                    i_full = max(i_start, min(n, int(round((t0 - win_pre + f_in) * sr))))
                    i_hold_end = max(i_full, min(n, int(round(t1 * sr))))
                    i_end = max(i_hold_end, min(n, int(round((t1 + f_out) * sr))))

                    env = np.ones(i_end - i_start, dtype=np.float32)
                    in_len = i_full - i_start
                    hold_len = i_hold_end - i_full
                    out_len = i_end - i_hold_end
                    if in_len > 0:
                        # 平滑余弦淡入（0 阶跃无咔哒声）
                        x = np.linspace(0.0, np.pi, in_len, endpoint=False, dtype=np.float32)
                        env[:in_len] = 1.0 - (1.0 - gain) * 0.5 * (1.0 - np.cos(x))
                    if hold_len > 0:
                        env[in_len:in_len + hold_len] = gain
                    if out_len > 0:
                        x = np.linspace(0.0, np.pi, out_len, endpoint=True, dtype=np.float32)
                        env[in_len + hold_len:] = gain + (1.0 - gain) * 0.5 * (1.0 - np.cos(x))
                    bg_duck_env[i_start:i_end] = np.minimum(bg_duck_env[i_start:i_end], env)

    return exw_any, exw_by_track, bg_duck_env, hero_count


def run_stems_final(proj_root, in_sub='stems', out_sub='stems_final'):
    R = str(proj_root).rstrip('\\/') + '/'
    I_ = R + 'review/v1/' + in_sub + '/'
    OUT = R + 'review/v1/' + out_sub + '/'
    os.makedirs(OUT, exist_ok=True)
    tmp_dir = tempfile.mkdtemp(prefix='sf5_')
    A = os.path.join(tmp_dir, 'tmp_')
    try:
        def rd(p):
            return np.frombuffer(
                subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-f', 'f32le', '-ac', '2', '-ar', str(SR), '-'],
                               capture_output=True, check=True).stdout,
                np.float32
            ).reshape(-1, 2).T.copy()

        FIVE = os.path.exists(I_ + 'fx.wav')
        KEYS = ['music', 'fx', 'bg', 'des'] if FIVE else ['music', 'sfx']
        OTH = KEYS
        st = {'narr': rd(I_ + 'narration.wav')}
        st.update({k: rd(I_ + k + '.wav') for k in KEYS})
        sumo = lambda: sum(st[k] for k in OTH)
        n = min(v.shape[1] for v in st.values())
        st = {k: v[:, :n] for k, v in st.items()}

        def meas(x):
            x.T.astype(np.float32).copy().tofile(A + 'm.f32')
            o = subprocess.run(
                ['ffmpeg', '-v', 'info', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', A + 'm.f32',
                 '-af', 'ebur128=peak=true', '-f', 'null', '-'],
                capture_output=True, text=True, errors='replace'
            ).stderr
            o = o[o.rfind('Summary:'):]
            return float(re.search(r'I:\s+(-?[\d.]+) LUFS', o).group(1)), float(re.search(r'Peak:\s+(-?[\d.]+) dBFS', o).group(1))

        # 2026-11-10（项目审核 D16）：读不到本期决定的 channel.lufs 就停下报错，不再用 −14.3 兜底。
        try:
            with open(R + 'production/本期决定.json', encoding='utf-8-sig') as _fp:
                T = float(_js.load(_fp)['channel']['lufs'])
        except Exception as _e:
            sys.exit('stems_final：读不到目标响度。请在 <工程>/production/本期决定.json 里写 channel.lufs（栏目取值见风格版本卡），再重跑。原因：%r' % (_e,))

        # 解析 no_duck 与 hero_sfx（v3.2 向后兼容）
        sfx_entries = []
        try:
            with open(I_ + 'aud_log.json', encoding='utf-8-sig') as _fp:
                sfx_entries = _js.load(_fp).get('sfx', [])
        except Exception as _x:
            print('aud_log 读不到，不设豁免', _x, flush=True)

        EXW, EXW_BY_TRACK, BG_DUCK, hero_cnt = build_exempt_and_bg_duck(sfx_entries, n, OTH, FIVE, SR)

        # 若存在 hero_sfx 且有 bg 环境床，先行施加平滑瞬时闪避（无 hero_sfx 时 BG_DUCK 全 1.0，零改动）
        if hero_cnt > 0 and 'bg' in st:
            st['bg'] *= BG_DUCK
            print('hero_sfx', hero_cnt, 'bg_duck_min_db', round(20 * np.log10(float(BG_DUCK.min()) + 1e-9), 2), flush=True)

        I, TP = meas(st['narr'] + sumo())
        g_db = T - I
        print('pre', I, TP, 'target', T, flush=True)

        NX = np.ones(n, np.float32)

        def nlim(gdb):
            (st['narr'] * 10 ** (gdb / 20)).T.astype(np.float32).copy().tofile(A + 'ng.f32')
            subprocess.run(
                ['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', A + 'ng.f32',
                 '-af', 'alimiter=limit=0.631:attack=1:release=60:level=disabled', '-f', 'f32le', A + 'nl.f32'],
                check=True
            )
            return np.fromfile(A + 'nl.f32', np.float32).reshape(-1, 2).T[:, :n]

        nl = nlim(g_db)
        gg = 10 ** (g_db / 20)

        # 预计算每条轨道的 5 ms 平滑豁免权值（向后兼容：仅 no_duck 时只有 des 非零，与 v3.1 一致）
        track_exempt_m = {}
        for k in OTH:
            if EXW_BY_TRACK[k].any():
                track_exempt_m[k] = np.convolve(
                    np.pad(EXW_BY_TRACK[k].astype(np.float32), (120, 119)),
                    np.ones(240) / 240, 'valid'
                ).astype(np.float32)

        for it in range(4):
            a = np.abs(nl * NX + sumo() * gg).max(0)
            lim = 10 ** (-2.8 / 20)
            over = np.nonzero(a > np.where(EXW, lim * 0.891, lim))[0]
            if not len(over):
                break
            att = np.ones(n, np.float32)
            w = int(0.12 * SR)
            ax = np.ones(n, np.float32)
            an = np.ones(n, np.float32)
            wf = int(0.01 * SR)
            for j in over[::48]:
                if EXW[j]:
                    # 豁免窗口：当前时刻被标 no_duck 或 hero_sfx 的轨道不动，其余（含旁白）按需让位
                    ex_tracks = [k for k in OTH if EXW_BY_TRACK[k][j]]
                    dp = float(np.abs(sum(st[k][:, j] for k in ex_tracks) * gg).max()) if ex_tracks else 0.0
                    rest = a[j] - dp
                    f = max(0.05, (lim * 0.891 - dp) / max(rest, 1e-6)) if rest > 0 else 1.0
                    ax[max(0, j - wf):j + wf] = np.minimum(ax[max(0, j - wf):j + wf], f)
                    an[max(0, j - wf):j + wf] = np.minimum(an[max(0, j - wf):j + wf], max(0.25, f))
                    continue
                nb = np.abs(nl[:, j] * NX[j]).max()
                oth = a[j] - nb
                f = max(0.05, (lim - nb) / max(oth, 1e-6)) if oth > 0 else 1.0
                att[max(0, j - 2 * w):j + 2 * w] = np.minimum(att[max(0, j - 2 * w):j + 2 * w], f)

            att = np.convolve(np.pad(att, (w // 2, w - 1 - w // 2), constant_values=1.0), np.ones(w) / w, 'valid').astype(np.float32)
            ax = np.convolve(np.pad(ax, (48, 47), constant_values=1.0), np.ones(96) / 96, 'valid').astype(np.float32)
            an = np.convolve(np.pad(an, (48, 47), constant_values=1.0), np.ones(96) / 96, 'valid').astype(np.float32)
            for k in OTH:
                if k in track_exempt_m:
                    mk = track_exempt_m[k]
                    # 豁免窗内该轨保持 1.0 不受 att/ax 压限，窗外照常走 att * ax
                    st[k] *= (att * ax) * (1.0 - mk) + mk
                else:
                    st[k] *= att * ax
            NX = np.maximum(NX * an, 0.25)
            print('local duck', it, len(over), round(20 * np.log10(att.min() + 1e-9), 1), flush=True)

        I2, TP2 = meas(nl * NX + sumo() * gg)
        print('try', round(g_db, 2), I2, TP2, flush=True)
        if I2 < T - 0.3 and TP2 < -1.7:
            g_db += min(T - I2, -1.7 - TP2)
            nl = nlim(g_db)
            gg = 10 ** (g_db / 20)
            I2, TP2 = meas(nl * NX + sumo() * gg)
            print('try2', round(g_db, 2), I2, TP2, flush=True)
        if TP2 > -1.5:
            g_db -= (TP2 + 1.5) + 0.1
            nl = nlim(g_db)
        g = 10 ** (g_db / 20)
        st['narr'] = nl * NX / g
        print('exempt', round(EXW.sum() / SR, 2), 's  hero', hero_cnt, 'narr duck min', round(20 * np.log10(NX.min() + 1e-9), 1), flush=True)

        def wr(x, nm):
            subprocess.run(
                ['ffmpeg', '-v', 'error', '-y', '-f', 'f32le', '-ar', str(SR), '-ac', '2', '-i', '-',
                 '-c:a', 'pcm_s24le', OUT + nm + '.wav'],
                input=(x * g).T.astype(np.float32).tobytes(), check=True
            )

        for k in ['narr'] + OTH:
            wr(st[k], 'narration' if k == 'narr' else k)
        if FIVE:
            wr(sum(st[k] for k in ('fx', 'bg', 'des')), 'qa_sfx_sum')
        final_meas = meas((st['narr'] + sumo()) * g)
        print('final', final_meas, flush=True)
        return final_meas
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit('用法：python3 stems_final.py <工程根> [输入目录] [输出目录]')
    run_stems_final(
        sys.argv[1],
        sys.argv[2] if len(sys.argv) > 2 else 'stems',
        sys.argv[3] if len(sys.argv) > 3 else 'stems_final',
    )
