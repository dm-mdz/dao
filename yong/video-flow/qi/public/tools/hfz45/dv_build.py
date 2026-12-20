# 达芬奇主线（006/007 共用；005 dv_build5 的做法）：导入时间线 XML → V1 实拍/主持人逐镜 CDL + 共用风格 LUT（look_v2）→ 放三条预混分轨 → 读回 → 渲染 ProRes 422 HQ（含混音）
# 用法（msys python）：python dv_build.py <工程根> <ver> <达芬奇工程名> <时间线名> <输出名> <分轨目录名>
import sys, os, time, json, glob
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from _xplat import VP, pjoin, norm_root, style_lut_rel  # 本机路径只从 qi/private/config/<电脑名>.json 读
sys.path.append(VP('resolve_modules'))
os.environ['RESOLVE_SCRIPT_LIB'] = VP('resolve_dll')
import DaVinciResolveScript as dvr
P = norm_root(sys.argv[1]); VER = sys.argv[2]; NAME = sys.argv[3]; TLN = sys.argv[4]; OUTN = sys.argv[5]; STEMS = pjoin(P, 'review', 'v1', sys.argv[6])
TMP = pjoin(P, 'tmp'); os.makedirs(TMP, exist_ok=True); XMLF = pjoin(P, 'review', 'v1', f'full_{VER}.xml'); LUTN = style_lut_rel('look_v2.cube')
rep = {}
def log(k, v): rep[k] = v; print(k, json.dumps(v, ensure_ascii=False, default=str)[:400], flush=True)
resolve = None
for _ in range(80):
    resolve = dvr.scriptapp('Resolve')
    if resolve: break
    time.sleep(3)
pm = resolve.GetProjectManager(); proj = pm.LoadProject(NAME)
if not proj:
    proj = pm.CreateProject(NAME)
    for k, v in (('timelineFrameRate', '30'), ('timelineResolutionWidth', '1920'), ('timelineResolutionHeight', '1080')): proj.SetSetting(k, v)
mp = proj.GetMediaPool()
def timeline(name):
    for i in range(1, proj.GetTimelineCount() + 1):
        t = proj.GetTimelineByIndex(i)
        if t.GetName() == name: return t
old = timeline(TLN)
if old: mp.DeleteTimelines([old])
tl = mp.ImportTimelineFromFile(XMLF, {'timelineName': TLN, 'importSourceClips': True}); log('import', bool(tl))
tl = timeline(TLN); proj.SetCurrentTimeline(tl)
log('tracks', {k: [len(tl.GetItemListInTrack(k, i) or []) for i in range(1, tl.GetTrackCount(k) + 1)] for k in ('video', 'audio')})
B = json.load(open(pjoin(P, 'review', 'v1', f'b3_{VER}.json'), encoding='utf-8')); by = {b['start']: b for b in B}; ok = 0; miss = []
_sf = pjoin(P, 'review', 'v1', f'sec_{VER}.json'); SEC = json.load(open(_sf, encoding='utf-8')) if os.path.exists(_sf) else {}   # 3.0 逐镜二级（sec_shots.py）：有问题的镜头换成各自的 LUT
nsec = 0; seclost = []
proj.RefreshLUTList(); resolve.OpenPage('color'); time.sleep(2)
for it in tl.GetItemListInTrack('video', 1) or []:
    b = by.get(it.GetStart() - tl.GetStartFrame()) or by.get(it.GetStart())
    if not b:
        if not it.GetName().startswith(tuple(f'P{i:02d}_' for i in range(1, 99))) or '_G' in it.GetName(): pass
        continue
    s = ' '.join(f'{v:.4f}' for v in b['slope']); o = f"{b['offset']:.4f}"; pw = f"{b['power']:.4f}"
    c = it.SetCDL({'NodeIndex': '1', 'Slope': s, 'Offset': f'{o} {o} {o}', 'Power': f'{pw} {pw} {pw}', 'Saturation': f"{b.get('sat', 1.0):.4f}"})
    lt = SEC.get(str(b['start']), {}).get('lut', LUTN); nsec += lt != LUTN
    g = it.GetNodeGraph(); l = g.SetLUT(1, lt) if g else False
    if g and not l and lt != LUTN:   # 二级 LUT 没套上（lut_dir 里找不到等）：退回风格 LUT，记下来
        print(f'WARN 二级 LUT 没套上，退回 look_v2：{it.GetName()} {lt}'); seclost.append(it.GetName()); l = g.SetLUT(1, LUTN)
    if c and l: ok += 1
    else: miss.append((it.GetStart(), it.GetName(), c, l))
log('graded', {'ok': ok, 'shots': len(B), 'secondary': nsec, 'secondary_lost': seclost, 'miss': miss[:20]})
open(os.path.join(TMP, f'sec_lost_{VER}.txt'), 'w', encoding='utf-8').write('\n'.join(seclost))   # run_episode 读：非空就记进 run_issues
SN = ['narration', 'music', 'fx', 'bg', 'des'] if os.path.exists(os.path.join(STEMS, 'fx.wav')) else ['narration', 'music', 'sfx']   # 3.0：5 条分轨各一条立体声轨
items = mp.ImportMedia([os.path.join(STEMS, k + '.wav') for k in SN])
n0 = tl.GetTrackCount('audio')
for k in range(len(SN)): tl.AddTrack('audio', 'stereo')
r = mp.AppendToTimeline([{'mediaPoolItem': it, 'trackIndex': n0 + 1 + k, 'recordFrame': tl.GetStartFrame(), 'mediaType': 2} for k, it in enumerate(items)]); log('stems', [bool(r), n0])
rb = {f'V{i}': [(it.GetName(), it.GetStart(), it.GetEnd()) for it in tl.GetItemListInTrack('video', i) or []] for i in range(1, tl.GetTrackCount('video') + 1)}
rb.update({f'A{i}': [(it.GetName(), it.GetStart(), it.GetEnd()) for it in tl.GetItemListInTrack('audio', i) or []] for i in range(1, tl.GetTrackCount('audio') + 1)})
json.dump(rb, open(pjoin(P, 'review', 'v1', f'readback_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=0); log('readback', {k: len(v) for k, v in rb.items()})
resolve.OpenPage('deliver'); time.sleep(2); proj.DeleteAllRenderJobs(); proj.SetCurrentRenderFormatAndCodec('mov', 'ProRes422HQ')
proj.SetRenderSettings({'SelectAllFrames': True, 'TargetDir': TMP, 'CustomName': OUTN, 'ExportVideo': True, 'ExportAudio': True, 'AudioCodec': 'lpcm', 'AudioBitDepth': 24, 'AudioSampleRate': 48000})
j = proj.AddRenderJob(); t0 = time.time(); proj.StartRendering([j], False); time.sleep(3)
while proj.IsRenderingInProgress(): time.sleep(3)
log('render', [proj.GetRenderJobStatus(j), round(time.time() - t0, 1), glob.glob(os.path.join(TMP, OUTN + '*'))])
pm.SaveProject(); json.dump(rep, open(pjoin(P, 'review', 'v1', f'dv_{VER}.json'), 'w', encoding='utf-8'), ensure_ascii=False, default=str, indent=1); print('DONE')
