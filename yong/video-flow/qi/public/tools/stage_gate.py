"""阶段关口检查（质量门禁 v2，2026-10-29 用户同意试行）：按势的阶段审本期产出，不是查表格在不在。

  python stage_gate.py <工程目录> <阶段 S5|S6|S7|S8> <内部版本 如 v12> [--board <评审台.json>] [--tag 008] [--warn-only]

每一项写三栏：期望（用户原话或本期决定）｜实测（本程序自己算，不收 AI 填的数）｜结论。
- 程序项：能算的都算；不通过就退出码 1，出片脚本停下。
- 判断项：程序只查“结论在不在、是不是对着当前文件”，内容由人或独立 AI 判断。
- 期望值来自本期 production/本期决定.json；没写的决定，开工前一次列出来，不偷用默认。
- 例外只认本期决定里逐条写明的（如 host_speed_例外：段落 + 素材 + 帧段 + 来源），对不上的照拦；不设全局开关。
- 不通过时：查原因（fa-review-revision 第二节第 5 条）→ 在出问题的地方改 → 新版本整个关口重查。
- --warn-only 只能由用户决定开，开了会写进报告和本期总表。
报告写到 production/核对/关口_<阶段>_<版本>.md。
"""
import json, sys, re, hashlib, wave, datetime, shutil
from pathlib import Path

PASS, FAIL, INFO, JUDGE = "通过", "不通过", "记录", "待判断"


def _ffmpeg_bin():
    """跨平台定位 ffmpeg：优先 PATH，找不到时再试 paths.py 的 ffmpeg_dir（兼容 macOS 非登录 shell）。"""
    found = shutil.which("ffmpeg")
    if found:
        return found
    try:
        tools_dir = Path(__file__).resolve().parent
        if str(tools_dir) not in sys.path:
            sys.path.insert(0, str(tools_dir))
        import paths
        d = Path(paths.P("ffmpeg_dir"))
        cand = d / ("ffmpeg.exe" if sys.platform == "win32" else "ffmpeg")
        if cand.exists():
            return str(cand)
    except Exception:
        pass
    return "ffmpeg"


def sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()[:12]


def edl_sha(p):
    """剪辑表的内容指纹：fetch 会把 src 换成本地取段并平移 inn/st0/st1（原值存 src_orig、clip_off），conform 会写入 file；
    这两步是机械改写，不改剪辑决定，所以先还原再算，免得复查结论被后面的步骤“作废”（2026-10-29 008 S7 续跑时发现）。"""
    E = json.loads(Path(p).read_text(encoding="utf-8")); segs = []
    for x in E["segs"]:
        x = dict(x); x.pop("file", None)
        if "src_orig" in x:
            off = x.pop("clip_off", 0) or 0; x["src"] = x.pop("src_orig")
            for k in ("inn", "st0", "st1"):
                if k in x: x[k] = x[k] + off
        segs.append({k: (round(v, 3) if isinstance(v, float) else v) for k, v in x.items()})
    return hashlib.sha256(json.dumps({**E, "segs": segs}, ensure_ascii=False, sort_keys=True).encode()).hexdigest()[:12]


def wav_seconds(p):
    """读 RIFF 头算时长（支持 WAVE_FORMAT_EXTENSIBLE，标准库 wave 不认）"""
    import struct
    with open(p, "rb") as f:
        riff, _, wav = struct.unpack("<4sI4s", f.read(12))
        rate = align = None
        while True:
            h = f.read(8)
            if len(h) < 8:
                break
            cid, size = struct.unpack("<4sI", h)
            if cid == b"fmt ":
                fmt = f.read(size); rate = struct.unpack("<I", fmt[4:8])[0]; align = struct.unpack("<H", fmt[12:14])[0]
            elif cid == b"data":
                return size / align / rate
            else:
                f.seek(size + (size & 1), 1)
    raise ValueError(f"{p} 读不出时长")


def jload(p):
    return json.loads(Path(p).read_text(encoding="utf-8-sig"))


class Gate:
    def __init__(s, proj, stage, ver, board=None, tag=None, warn_only=False):
        s.R, s.stage, s.ver, s.board, s.tag, s.warn = Path(proj).resolve(), stage, ver, board, tag, warn_only
        s.V = s.R / "review" / "v1"
        s.rows = []
        s.missing_decisions = []
        dp = s.R / "production" / "本期决定.json"
        s.D = jload(dp) if dp.exists() else {}
        if not dp.exists():
            s.missing_decisions.append("production/本期决定.json 不存在")

    def row(s, item, expect, actual, verdict, note=""):
        s.rows.append((item, expect, actual, verdict, note))

    def need(s, *keys):
        d = s.D
        for k in keys:
            if not isinstance(d, dict) or k not in d:
                s.missing_decisions.append("本期决定缺：" + ".".join(keys))
                return None
            d = d[k]
        return d

    def host_speed_exceptions(s):
        """本期决定 host_speed_例外：[{p, ar, f0, f1（成片帧，含首尾）, speed, 来源}]。没有这一项就是没有例外；
        写了但缺字段、帧段不对、没写来源的，记进“缺本期决定”（整关不通过），不放过任何片段。"""
        raw = s.D.get("host_speed_例外", [])
        if not isinstance(raw, list):
            s.missing_decisions.append("本期决定 host_speed_例外 要写成列表"); return []
        out = []
        for i, e in enumerate(raw, 1):
            ok = isinstance(e, dict) and isinstance(e.get("p"), str) and e["p"].strip() \
                and isinstance(e.get("ar"), str) and e["ar"].strip() \
                and isinstance(e.get("f0"), int) and not isinstance(e.get("f0"), bool) \
                and isinstance(e.get("f1"), int) and not isinstance(e.get("f1"), bool) and e["f0"] <= e["f1"] \
                and isinstance(e.get("speed"), (int, float)) and not isinstance(e.get("speed"), bool) and e["speed"] > 0 \
                and str(e.get("来源", "")).strip()
            if not ok:
                s.missing_decisions.append(f"本期决定 host_speed_例外 第 {i} 条不全：要有 p、ar、f0≤f1（整数帧）、speed、来源"); continue
            out.append({**e, "speed": float(e["speed"])})
        return out

    # ---------- S5：旁白、读音、图形事件 ----------
    def s5(s):
        n = s.need("narr")
        cfgp = s.V / f"narr_cfg_{s.ver}.json"
        if not cfgp.exists():
            s.row("旁白配置", f"narr_cfg_{s.ver}.json", "没有", FAIL); return
        cfg = jload(cfgp); ids = cfg.get("ids", [])
        tempo = cfg.get("tempo", {}); keep = set(cfg.get("keep_gap", []))
        miss = [k for k in ids if k not in tempo]
        s.row("每段都写明倍率（不靠工具默认）", f"{len(ids)} 段都写", f"缺 {len(miss)} 段" + (f"：{miss}" if miss else ""), FAIL if miss else PASS)
        if n:
            want = n.get("tempo", {})
            bad = [(k, tempo.get(k), want.get(k, want.get("*"))) for k in ids if k in tempo and want.get(k, want.get("*")) is not None and abs(float(tempo[k]) - float(want.get(k, want.get("*")))) > 1e-6]
            s.row("倍率等于本期决定", json.dumps(want, ensure_ascii=False), "全部一致" if not bad else f"不一致：{bad}", FAIL if bad else PASS, n.get("来源", ""))
            if n.get("keep_all_gaps"):
                lack = [k for k in ids if k not in keep]
                s.row("段内停顿不压缩", "keep_gap 含全部段", "全部含" if not lack else f"缺：{lack}", FAIL if lack else PASS)
            hk = n.get("hook")
            if hk:
                hp = s.V / hk["cfg"]
                if not hp.exists():
                    s.row("开头钩子倍率", hk["cfg"], "没有这个配置", FAIL)
                else:
                    ht = jload(hp).get("tempo", {})
                    bad = {k: ht.get(k) for k, v in hk["paras"].items() if abs(float(ht.get(k, 0)) - float(v)) > 1e-6}
                    s.row("开头钩子倍率", f"{hk['paras']}（到“{hk.get('到', '')}”）", "一致" if not bad else f"不一致：{bad}", FAIL if bad else PASS)
        wav, tim = s.V / f"narration_{s.ver}.wav", s.V / f"narr_timing_{s.ver}.json"
        if wav.exists() and tim.exists():
            dur = wav_seconds(wav)
            end = jload(tim)["END"]
            s.row("时间表和旁白文件对得上", "END = 旁白时长（差 ≤ 0.05 s）", f"END {end:.3f} s，文件 {dur:.3f} s", PASS if abs(end - dur) <= 0.05 else FAIL, f"旁白 {wav.name} {sha(wav)}")
        else:
            s.row("旁白文件", f"narration_{s.ver}.wav + narr_timing_{s.ver}.json", "缺", FAIL)
        wp = s.V / f"words_{s.ver}.json"
        if wp.exists():
            W = jload(wp); empty = [k for k in ids if not W.get(k)]
            s.row("逐字时间（读音检查）跑完", "每段都有", "全有" if not empty else f"缺：{empty}", FAIL if empty else PASS)
        else:
            s.row("逐字时间（读音检查）", f"words_{s.ver}.json", "没有", FAIL)
        ev = s.R / "fx" / "G_v1" / "ae" / "events.json"
        if ev.exists():
            E = jload(ev); bad = [k for k, v in E.items() if not (isinstance(v, dict) and v.get("span") and v["span"][1] > v["span"][0])]
            s.row("图形事件都有停留区间", f"{len(E)} 个", "全有" if not bad else f"不对：{bad}", FAIL if bad else PASS)
        s.row("读音疑点交用户", "疑点列给用户（交出条数有上限，不是拦截条件）", "—", JUDGE, "看 production/S5_读音疑点.md 和用户回复")

    # ---------- S6：剪辑表（粗剪） ----------
    def s6(s):
        ep = s.V / f"edl_{s.ver}.json"
        if not ep.exists():
            s.row("剪辑表", f"edl_{s.ver}.json", "没有", FAIL); return
        d = jload(ep); segs = d["segs"]
        mp = s.V / f"edl_missing_{s.ver}.json"
        stale_missing = mp.exists() and mp.stat().st_mtime > ep.stat().st_mtime
        s.row("缺镜头", "0 处", "有缺镜清单（比剪辑表新）" if stale_missing else "0 处", FAIL if stale_missing else PASS, f"剪辑表内容指纹 {edl_sha(ep)}（文件 {sha(ep)}）")
        tim = s.V / f"narr_timing_{s.ver}.json"
        if tim.exists():
            end = jload(tim)["END"]
            s.row("剪辑表长度 = 旁白长度", f"{end:.3f} s", f"{d['END']:.3f} s", PASS if abs(end - d["END"]) < 0.01 else FAIL)
        br = [x for x in segs if x["kind"] == "broll"]
        cnt = {}
        for x in br:
            cnt.setdefault((x["md5"], x["idx"]), []).append(x)
        rep = [v for v in cnt.values() if len(v) > 1]
        noreason = [f"{x['p']}@{x['t0']:.1f}s" for v in rep for x in v[1:] if not x.get("back")]
        s.row("重复镜头都写了回切理由", "没有无理由的重复（用户 10-29：避免凑数，有意回切写理由）", f"重复 {len(rep)} 组，无理由 {len(noreason)} 处" + (f"：{noreason}" if noreason else ""), FAIL if noreason else PASS)
        backs = [f"{x['p']}@{x['t0']:.1f}s：{x['note']}" for x in br if x.get("back")]
        if backs:
            s.row("回切清单", "每条有理由", "；".join(backs), JUDGE, "看画面前后是否接得上")
        hs = s.need("host_speed")
        if hs is not None:
            plan = jload(s.R / "production" / "plan_v1.json")
            blocks = [h["a"][0] for h in plan["host"]]
            lack = sorted({b for b in blocks if b not in hs})
            s.row("每个主持人块都写明变速", f"{len(set(blocks))} 块", "全写" if not lack else f"缺：{lack}", FAIL if lack else PASS)
            want = {k: float(v) for k, v in hs.items()}
            exc = s.host_speed_exceptions()
            used, hit = set(), []
            off = []
            for x in segs:
                if x["kind"] != "host":
                    continue
                # 例外（本期决定 host_speed_例外，2026-11-12 008 v1.4 P01/AR052）：段落、素材都对上，且这个片段的帧整段落在例外帧段内（含首尾），才按例外的速度判；对不上的照常按块判
                e = next((i for i, e in enumerate(exc) if e["p"] == x["p"] and e["ar"] == x.get("ar") and e["f0"] <= x["f0"] and x["f1"] - 1 <= e["f1"]), None)
                if e is not None:
                    used.add(e); w = exc[e]["speed"]
                    hit.append(f"{x['p']}@{x['t0']:.1f}s {x.get('ar')} f{x['f0']}–{x['f1'] - 1} {x['speed']}（例外要 {w}）")
                else:
                    # 主持人片段属于哪一块：按块起点段号最近的那一块
                    w = want.get(x["p"])
                    if w is None:
                        cand = [b for b in want if b <= x["p"]]
                        w = want[max(cand)] if cand else None
                if w is not None and abs(x["speed"] - w) / w > 0.01:
                    off.append((abs(x["speed"] - w) / w, f"{x['p']}@{x['t0']:.1f}s {x['speed']}（{'例外' if e is not None else ''}要 {w}）"))
            unused = [f"{e['p']} {e['ar']} f{e['f0']}–{e['f1']}" for i, e in enumerate(exc) if i not in used]
            big = [o[1] for o in off if o[0] > 0.05]
            small = [o[1] for o in off if o[0] <= 0.05]
            expect = json.dumps(hs, ensure_ascii=False) + ("；例外：" + "；".join(f"{e['p']} {e['ar']} f{e['f0']}–{e['f1']} {e['speed']}" for e in exc) if exc else "")
            actual = ("全部一致" if not off else "；".join(o[1] for o in off)) + (f"；例外没对上任何片段：{unused}" if unused else "")
            note = []
            if small: note.append("差 5% 以内的是素材差几帧时剪辑表稍微放慢补的，列出来看；超过 5% 不通过")
            if hit: note.append("按例外判的片段：" + "；".join(hit) + "（来源见本期决定 host_speed_例外）")
            if unused: note.append("例外没对上：剪辑表改过还是例外过期，看一眼再改本期决定")
            s.row("主持人变速等于本期决定", expect, actual, FAIL if big else (JUDGE if small or unused else PASS), "；".join(note))
            ari_p = s.R.parent.parent / "共用素材" / "A-roll动作库" / "动作索引.json"
            if ari_p.exists():
                ARI = {it["id"]: it for it in jload(ari_p)["items"]}
                short = []
                for x in segs:
                    if x["kind"] == "host" and x.get("ar") in ARI:
                        use = x["inn"] + (x["f1"] - x["f0"]) / 30 * x["speed"]
                        if use > ARI[x["ar"]]["duration"] - 0.1 + 1 / 30:
                            short.append(f"{x['p']}@{x['t0']:.1f}s {x['ar']} 要 {use:.2f}s，素材 {ARI[x['ar']]['duration']:.2f}s")
                s.row("主持人动作素材够长（不出黑场、停帧）", "每段都够", "全够" if not short else "；".join(short), FAIL if short else PASS)
            else:
                s.row("主持人动作素材够长", "能查到动作索引", f"找不到 {ari_p}", FAIL)
        lack = []
        for x in br:
            have = x["st1"] - x["st0"] - 0.3
            short = x.get("src_len", 0) - have
            if short > 1 / 30: lack.append((short, f"{x['p']}@{x['t0']:.1f}s {x['ref']} 差 {short:.2f}s"))
        s.row("B-roll 源镜头够长（不停帧）", "每条都够", "全够" if not lack else "；".join(l[1] for l in lack),
              FAIL if any(l[0] > 0.2 for l in lack) else (JUDGE if lack else PASS), "差 0.2 秒以内是最后几帧停住，列出来看；超过 0.2 秒不通过" if lack else "")
        slow = [f"{x['p']} {x['ref']} ×{x['speed']}" for x in br if x["speed"] < 0.9]
        s.row("B-roll 放慢到 0.9 以下", "列出来判断", "无" if not slow else "；".join(slow), INFO if not slow else JUDGE)
        gfx = [f"{x['gfx']} {(x['f1'] - x['f0']) / 30:.1f}s" for x in segs if x["kind"] == "gfx"]
        s.row("图形停留时长", "列出来，看字读不读得完", "；".join(gfx), INFO)
        # 11-01 报警（只提醒，交独立复查逐条判断，不是不通过线）：008 v1.2 原文卡停 14–19 秒完全不动、【暂代】镜头进了交付件、约六成补充画面按候选顺序补位
        longg = [f"{x['gfx']} {(x['f1'] - x['f0']) / 30:.1f}s" for x in segs if x["kind"] == "gfx" and (x["f1"] - x["f0"]) / 30 > 12]
        if longg:
            s.row("停留长的图形（>12 秒）", "画面里有在动的东西、字读得完；S7 看成片确认", "；".join(longg), JUDGE)
        temp = [f"{x['p']}@{x['t0']:.1f}s {x['note']}" for x in br if "暂代" in str(x.get("note", ""))]
        if temp:
            s.row("暂代镜头进了剪辑表", "换成正式镜头，或写明为什么可以留", "；".join(temp), JUDGE)
        fill = [x for x in br if str(x.get("note", "")).startswith("补")]
        if fill:
            s.row("按候选顺序补位的补充画面", "逐条看是否贴合这句话（钉在短语上的不算）", f"{len(fill)} / {len(br)} 条：" + "；".join(f"{x['p']}@{x['t0']:.1f}s" for x in fill[:15]) + ("…" if len(fill) > 15 else ""), JUDGE)
        s.judge_file("粗剪要点表", s.R / "production" / f"S6_粗剪要点表_v1.md", must_contain=s.ver)
        s.judge_file("独立 AI 按执行清单核（S6）", s.R / "production" / "核对" / f"独立复查_S6_{s.ver}.md", must_contain=[edl_sha(ep), sha(ep)])

    # ---------- S7：成片（读 post 的 qa 报告） ----------
    def s7(s):
        q = s.R / "tmp" / f"qa_{s.ver}"
        ch = s.need("channel")
        if not q.exists():
            s.row("qa 报告", f"tmp/qa_{s.ver}", "没有（post 没跑或失败）", FAIL); return
        for k in ("motion", "cadence", "continuity", "levels"):
            s.row(f"qa {k} 报告", "有", "有" if (q / f"{k}.json").exists() else "没有", PASS if (q / f"{k}.json").exists() else FAIL)
        dv = s.need("deliver")
        if dv and ch:
            f = s.R / "deliver" / dv
            if not f.exists():
                s.row("交付文件", dv, "没有", FAIL)
            else:
                import subprocess
                ff = _ffmpeg_bin()
                r = subprocess.run([ff, "-nostats", "-i", str(f), "-map", "0:a:0", "-af", "ebur128=peak=true", "-f", "null", "-"], capture_output=True, text=True, encoding="utf-8", errors="replace")
                tail = r.stderr[r.stderr.rfind("Summary"):]
                mi = re.search(r"I:\s*(-?\d+(?:\.\d+)?) LUFS", tail); mp = re.search(r"Peak:\s*(-?\d+(?:\.\d+)?) dBFS", tail)
                t, tol, pk = ch.get("lufs"), ch.get("lufs_tol", 1.0), ch.get("true_peak_max")
                if mi:
                    v = float(mi.group(1))
                    s.row("整片响度 = 频道设定", f"{t} ± {tol} LUFS（{ch.get('来源', '')}）", f"{v} LUFS", PASS if abs(v - t) <= tol else FAIL, f"{dv} {sha(f)}")
                else:
                    s.row("整片响度", "能测出", "ffmpeg 没测出", FAIL)
                if mp:
                    v = float(mp.group(1))
                    s.row("真峰值不超频道上限", f"≤ {pk} dBTP", f"{v} dBTP", PASS if v <= pk else FAIL)
                # 黑帧：成片里整帧发黑的地方。连续 1–2 帧的孤立黑帧不会是设计（素材首尾时间戳错一帧、接缝缺帧），不通过；
                # 更长的黑场列出来判断（可能是有意的骤停）。片头、片尾各 0.5 秒内的淡入淡出不算。（2026-10-29 009 v1.2：主持人镜头首帧黑 26 处，qa motion 没报）
                r2 = subprocess.run([ff, "-nostats", "-i", str(f), "-an", "-vf", "scale=160:90,blackframe=amount=95:threshold=24", "-f", "null", "-"], capture_output=True, text=True, encoding="utf-8", errors="replace")
                fr = [int(m.group(1)) for m in re.finditer(r"frame:(\d+) pblack:\d+", r2.stderr)]
                mt = re.search(r"Duration: (\d+):(\d+):([\d.]+)", r2.stderr); tot = (int(mt.group(1)) * 3600 + int(mt.group(2)) * 60 + float(mt.group(3))) * 30 if mt else 1e9
                runs = []
                for x in fr:
                    if runs and x == runs[-1][1] + 1: runs[-1][1] = x
                    else: runs.append([x, x])
                runs = [r_ for r_ in runs if r_[0] > 15 and r_[1] < tot - 15]
                lone = [r_ for r_ in runs if r_[1] - r_[0] + 1 <= 2]; longr = [r_ for r_ in runs if r_[1] - r_[0] + 1 > 2]
                desc = lambda rr: "；".join(f"{a_ / 30:.2f}s（{b_ - a_ + 1} 帧）" for a_, b_ in rr[:12]) + ("…" if len(rr) > 12 else "")
                s.row("孤立黑帧（1–2 帧）", "0 处", f"{len(lone)} 处" + (f"：{desc(lone)}" if lone else ""), FAIL if lone else PASS, "查对应镜头的素材首尾帧和时间戳" if lone else "")
                if longr: s.row("较长黑场", "列出来判断是不是有意的", desc(longr), JUDGE)
        verdict = s.R / "production" / "核对" / f"S7_qa候选结论_{s.ver}.json"
        mo = q / "motion.json"
        if mo.exists():
            s.judge_file("静止 / 突跳候选逐条有结论（已修 / 有意设计 / 误报）", verdict, must_contain=sha(mo))
        # continuity（切点亮度跳、过短镜头、掉空）和 levels（音效、配乐起伏、空档）的报警：比例和计数只是提醒去看，
        # 不按数字判不通过；要的是逐条结论写进同一个候选结论文件、对着当前报告指纹（shu-quality-floor 第 2 节 6、7）。
        # 2026-11-01：008 v1.2 continuity 41 条候选、levels 4 条报警没人判断就过了 S7。
        for k, label in (("continuity", "切点跳变 / 过短镜头 / 掉空候选逐条有结论"), ("levels", "音效 / 配乐 / 空档报警逐条有结论")):
            pk = q / f"{k}.json"
            if not pk.exists():
                continue
            try:
                dk = jload(pk)
            except Exception:
                s.row(f"qa {k} 报告可读", "能读", "读不了", FAIL); continue
            fd, cand = [str(x) for x in (dk.get("findings") or [])], dk.get("candidates") or []
            if not fd and not cand:
                s.row(label, "有报警才要结论", "没有报警", PASS); continue
            s.row(f"qa {k} 报警（只提醒，不是不通过线）", "逐条看过再下结论", "；".join(fd)[:300] + (f"（候选 {len(cand)} 条）" if cand else ""), JUDGE)
            s.judge_file(label, verdict, must_contain=sha(pk))
            # 逐条：结论文件 items 里 src == k 的条数要盖住候选（continuity）或报警（levels）条数；
            # 同一理由盖住很多条的列出来给复查看（可能是一句话打发一批）
            need_n = len(cand) if cand else len(fd)
            try:
                its = [x for x in (jload(verdict).get("items") or []) if x.get("src") == k] if verdict.exists() else []
            except Exception:
                its = []
            s.row(f"{k} 逐条结论条数", f"≥ {need_n}（items 里 src = {k}）", f"{len(its)}", PASS if len(its) >= need_n else FAIL,
                  "" if len(its) >= need_n else "每条候选一行：位置、结论（已修 / 有意设计 / 误报）、理由、看听依据")
            from collections import Counter
            many = [(r_, n_) for r_, n_ in Counter(str(x.get("理由", "")) for x in its).items() if n_ >= 8]
            if many:
                s.row(f"{k} 同一理由盖住多条", "复查抽看", "；".join(f"{n_} 条：{r_[:40]}" for r_, n_ in many), JUDGE)
        s.judge_file("字幕与定稿逐字一致（subcheck）", s.R / "review" / "v1" / f"subcheck_{s.ver}.json", must_contain=None)
        # 画面关键词（plan 的 bkw）要是原稿里连续的一段原话：改了字、丢了字会改意思（009 v1.2“没听说过”被丢、意思反了）；
        # 不在句读处结束的可能是半句（“规矩定了为什么还是”），列出来判断
        try:
            lines = {x["id"]: x["script"] for x in jload(s.R / "drafts" / "读音" / "tts_lines.json")}
            bkw = jload(s.R / "production" / "plan_v1.json").get("bkw", [])
        except Exception:
            lines, bkw = {}, []
        if bkw and lines:
            strip = lambda z: re.sub(r"[，。？！、；：“”‘’《》（）\s,.?!;:]", "", z)
            bad, half = [], []
            for pp, ph in bkw:
                sc = lines.get(pp, "")
                if strip(ph) not in strip(sc):
                    bad.append(f"{pp}「{ph}」")
                else:   # 在去掉标点的原稿里找，再映射回原稿看后面紧跟的是不是句读（关键词可能跨过逗号）
                    keep = [k_ for k_, c_ in enumerate(sc) if strip(c_)]
                    i = strip(sc).find(strip(ph)); j = i + len(strip(ph))
                    if j < len(keep) and keep[j] == keep[j - 1] + 1:
                        half.append(f"{pp}「{ph}」→ 后面紧接「{sc[keep[j]:keep[j] + 4]}」")
            s.row("画面关键词是原稿里的原话", "逐字连续出现在本段原稿里", "全部是" if not bad else "不是原话：" + "；".join(bad), FAIL if bad else PASS, "改成原稿原话，或回编导改设计" if bad else "")
            if half:
                s.row("画面关键词可能是半句", "单独看意思完整、不改原意", "；".join(half), JUDGE)
        # 独立复查前移到 S7（fa-table-map v4 第五节，11-01）：没参与制作的 AI 看成片，范围由卡定
        s.judge_file("独立 AI 复查成片（S7）", s.R / "production" / "核对" / f"独立复查_S7_{s.ver}.md", must_contain=None)

    # ---------- S8：送审 ----------
    def s8(s):
        s.judge_file("CutBuddy 里的片和源文件逐段核对音画", s.R / "production" / "核对" / f"S8_CutBuddy核对_{s.ver}.md", must_contain=None)
        s.judge_file("独立 AI 整表复查（另抽时间段）", s.R / "production" / "核对" / f"独立复查_S8_{s.ver}.md", must_contain=None)

    def judge_file(s, item, p, must_contain=None):
        if not p.exists():
            s.row(item, str(p.relative_to(s.R)), "没有", FAIL); return
        t = p.read_text(encoding="utf-8-sig", errors="replace")
        mc = must_contain if isinstance(must_contain, list) else ([must_contain] if must_contain else [])
        if mc and not any(m in t for m in mc):
            s.row(item, f"结论对着当前文件（{' 或 '.join(mc)}）", "结论里没有当前报告的指纹（旧版本的结论，或没写这份报告的结论）", FAIL); return
        bad = bool(re.search(r"结论[:：]\s*\**\s*不通过", t))
        if p.suffix == ".json":
            # JSON 里是 "结论": "不通过"，上面的正则匹配不到（11-01 独立复查发现，motion 结论文件一直有这个漏洞）
            try:
                bad = bad or str(json.loads(t).get("结论", "")).strip() == "不通过"
            except Exception:
                s.row(item, "能读的 JSON", f"{p.name} 读不了", FAIL); return
        if bad:
            s.row(item, "结论是通过、且对着当前文件", f"{p.name}：结论是不通过", FAIL, "按里面的问题改完，重新复查"); return
        s.row(item, "有结论且对着当前文件", p.name, PASS)

    def board_items(s):
        if not s.board:
            return
        B = jload(s.board)
        for it in B["items"]:
            if it["section"] != "exec" or it.get("stage") != s.stage:
                continue
            if s.tag and s.tag not in it["item"]:
                continue
            ok = it["status"] in ("待验收", "已验收")
            ev = it.get("evidence", "")
            three = all(k in ev for k in ("期望", "实测")) and ("结论" in ev or "一致" in ev)
            s.row(f"评审台 {it['id']}", it["item"][:40] + "…", f"{it['status']}；证据{'三栏齐' if three else '不全'}", PASS if ok and three else FAIL)

    def run(s):
        getattr(s, s.stage.lower())()
        s.board_items()
        fails = [r for r in s.rows if r[3] == FAIL]
        md = [f"# 关口 {s.stage}（{s.ver}）· {datetime.datetime.now():%Y-%m-%d %H:%M}", ""]
        md.append(f"**结论：{'不通过' if fails or s.missing_decisions else '通过'}。共 {len(s.rows)} 项：通过 {sum(r[3] == PASS for r in s.rows)}，不通过 {len(fails)}，待判断 {sum(r[3] == JUDGE for r in s.rows)}，记录 {sum(r[3] == INFO for r in s.rows)}。**")
        if s.warn:
            md.append("\n> **本次为 --warn-only（只提示不拦），由用户决定开启。**")
        if s.missing_decisions:
            md += ["", "**缺本期决定（先补齐再跑，不偷用默认）：**"] + [f"- {x}" for x in s.missing_decisions]
        md += ["", "| # | 检查项 | 期望 | 实测 | 结论 | 说明 |", "|---|---|---|---|---|---|"]
        for i, (a, b, c, d, e) in enumerate(s.rows, 1):
            md.append(f"| {i} | {a} | {b} | {c} | {d} | {e} |")
        md += ["", "不通过的处理：查原因（fa-review-revision 第二节第 5 条）→ 在出问题的地方改 → 新版本整个关口重查；要用户取舍的写进评审台并标明影响哪些下游。"]
        out = s.R / "production" / "核对" / f"关口_{s.stage}_{s.ver}.md"
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text("\n".join(md) + "\n", encoding="utf-8")
        print("\n".join(md))
        bad = bool(fails or s.missing_decisions)
        return 0 if (not bad or s.warn) else 1


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) < 3 or a[1] not in ("S5", "S6", "S7", "S8"):
        sys.exit(__doc__)
    def o(k):
        return a[a.index(k) + 1] if k in a else None
    g = Gate(a[0], a[1], a[2], board=o("--board"), tag=o("--tag"), warn_only="--warn-only" in a)
    sys.exit(g.run())
