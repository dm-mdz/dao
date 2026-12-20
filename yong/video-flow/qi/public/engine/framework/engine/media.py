import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
from fractions import Fraction
from .common import WorkflowError, atomic_bytes, hash_file, digest

def executable(name):
    value=shutil.which(name)
    if not value: raise WorkflowError(name+' is required on PATH')
    return value

def command(args,log=None):
    p=subprocess.run(args,stdout=subprocess.PIPE,stderr=subprocess.PIPE,
                     creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
    if log: atomic_bytes(log,p.stderr)
    if p.returncode: raise WorkflowError('Media command failed'+('; log: '+str(log) if log else ': '+p.stderr.decode('utf-8',errors='replace')[-1500:]))
    return p

def probe(path):
    p=command([executable('ffprobe'),'-v','error','-count_frames','-show_streams','-show_format','-of','json',str(path)])
    return json.loads(p.stdout)

def stream(info,kind):
    return next((s for s in info['streams'] if s.get('codec_type')==kind),None)

def duration(info,s):
    try: return float(s.get('duration',info['format']['duration']))
    except (ValueError,KeyError,TypeError): raise WorkflowError('Media duration unavailable')

def require_cfr30(path,info):
    video=stream(info,'video')
    try:
        if not video or Fraction(video['avg_frame_rate'])!=30 or Fraction(video['r_frame_rate'])!=30:
            raise ValueError('rate')
        tick=float(Fraction(video['time_base']))
    except (ValueError,KeyError,ZeroDivisionError):
        raise WorkflowError('Unsupported source frame rate: V1 requires constant 30 fps; convert explicitly upstream')
    result=command([executable('ffprobe'),'-v','error','-select_streams','v:0','-show_frames','-show_entries','frame=best_effort_timestamp_time','-of','json',str(path)])
    frames=json.loads(result.stdout)['frames']
    try:
        timestamps=[float(f['best_effort_timestamp_time']) for f in frames]
        tolerance=max(0.000002,min(tick*1.1,0.001))
        if not timestamps or any(not math.isfinite(t) for t in timestamps) or any(abs((b-a)-1/30)>tolerance for a,b in zip(timestamps,timestamps[1:])):
            raise ValueError('cadence')
    except (ValueError,KeyError):
        raise WorkflowError('Unsupported variable or missing frame timestamps: V1 requires constant 30 fps')

def fingerprint():
    versions={n:command([executable(n),'-version']).stdout.decode('utf-8',errors='replace').splitlines()[0] for n in ['ffmpeg','ffprobe']}
    code={p.name:hash_file(p) for p in sorted(Path(__file__).parent.glob('*.py'))}
    entry=Path(__file__).parent.parent/'workflow.py'
    if entry.exists(): code['workflow.py']=hash_file(entry)
    return digest({'code':code,'tools':versions})

def render_scene(source,dst,scene,m,log):
    start=scene['start_frame']; end=start+scene['duration_frames']
    vf=f"trim=start_frame={start}:end_frame={end},setpts=PTS-STARTPTS,scale={m['width']}:{m['height']}:force_original_aspect_ratio=decrease:force_divisible_by=2:reset_sar=1,pad={m['width']}:{m['height']}:(ow-iw)/2:(oh-ih)/2,setsar=1,eq=brightness={scene['brightness']},format=yuv420p"
    command([executable('ffmpeg'),'-nostdin','-y','-v','warning','-i',str(source),'-map','0:v:0','-vf',vf,'-an','-frames:v',str(scene['duration_frames']),'-r','30','-c:v','libx264','-preset','fast','-crf','18','-pix_fmt','yuv420p','-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709','-movflags','+faststart',str(dst)],log)

def render_final(root,m,dst,log):
    args=[executable('ffmpeg'),'-nostdin','-y','-v','warning']
    for s in m['scenes']: args+=['-i',str(root/'outputs/scenes'/f"{s['id']}.mp4")]
    audios=[m['narration'],*m.get('mixes',[])]
    for a in audios: args+=['-i',str(root/a['source'])]
    count=len(m['scenes']); seconds=sum(s['duration_frames'] for s in m['scenes'])/30
    filters=[''.join(f'[{i}:v:0]' for i in range(count))+f'concat=n={count}:v=1:a=0[v]']
    for i,a in enumerate(audios):
        filters.append(f"[{count+i}:a:0]atrim=start={a['start_frame']/30}:duration={seconds},asetpts=PTS-STARTPTS,aresample=48000,aformat=channel_layouts=stereo,volume={a.get('gain',1.0)}[a{i}]")
    filters.append(''.join(f'[a{i}]' for i in range(len(audios)))+f'amix=inputs={len(audios)}:duration=longest:normalize=0,atrim=duration={seconds}[audio]')
    args+=['-filter_complex',';'.join(filters),'-map','[v]','-map','[audio]','-c:v','libx264','-preset','fast','-crf','18','-pix_fmt','yuv420p','-r','30','-color_primaries','bt709','-color_trc','bt709','-colorspace','bt709','-c:a','aac','-ar','48000','-ac','2','-t',str(seconds),'-movflags','+faststart',str(dst)]
    command(args,log)
    # Measure unclamped floating-point mix before AAC encoding, so overload cannot hide in clipping.
    mixfilters=filters[1:]
    mixfilters=[re.sub(r'\[(\d+):a:0\]',lambda match:f'[{int(match[1])-count}:a:0]',f) for f in mixfilters]
    mixargs=[executable('ffmpeg'),'-nostdin','-v','info']
    for a in audios: mixargs+=['-i',str(root/a['source'])]
    mixfilters[-1]=mixfilters[-1].replace('[audio]','[mixed]')
    mixfilters.append('[mixed]astats=metadata=0:reset=0[audio]')
    p=command(mixargs+['-filter_complex',';'.join(mixfilters),'-map','[audio]','-f','null','-'],root/'outputs/mix-peak.log')
    peaks=re.findall(r'Peak level dB:\s*(-?\d+(?:\.\d+)?|-inf|inf)',p.stderr.decode(errors='replace'))
    if not peaks: raise WorkflowError('Unable to measure source mix sample peak')
    return max(float(p) for p in peaks)

def technical(path,m,mix_peak):
    info=probe(path); v=stream(info,'video'); a=stream(info,'audio')
    if not v or not a: raise WorkflowError('Final lacks video/audio')
    p=command([executable('ffmpeg'),'-nostdin','-v','info','-i',str(path),'-map','0:a:0','-af','volumedetect','-f','null','-'],path.parent/'final-peak.log')
    match=re.search(r'max_volume:\s*(-?\d+(?:\.\d+)?|-inf) dB',p.stderr.decode(errors='replace'))
    if not match: raise WorkflowError('Unable to measure final sample peak')
    peak=float(match[1]); frames=int(v.get('nb_read_frames',v.get('nb_frames',0))); fps=float(Fraction(v['avg_frame_rate']))
    seconds=sum(s['duration_frames'] for s in m['scenes'])/30
    flags=[]
    if frames!=round(seconds*30): flags.append('frame_count_mismatch')
    if int(v['width'])!=m['width'] or int(v['height'])!=m['height']: flags.append('dimensions_mismatch')
    if abs(fps-30)>0.001: flags.append('fps_mismatch')
    if abs(duration(info,v)-seconds)>1/30+0.001: flags.append('video_duration_mismatch')
    if abs(duration(info,a)-seconds)>0.05: flags.append('audio_duration_mismatch')
    if peak>=-0.1 or mix_peak>=-0.1: flags.append('audio_peak_near_clipping_manual_review')
    finite=lambda n: n if math.isfinite(n) else None
    return {'schema_version':1,'status':'manual_review' if flags else 'pass','video':{'width':int(v['width']),'height':int(v['height']),'fps':fps,'frames':frames,'duration':duration(info,v)},'audio':{'max_volume_dbfs':finite(peak),'source_mix_peak_dbfs':finite(mix_peak),'sample_rate':int(a['sample_rate']),'channels':int(a['channels']),'measurement':'decoded sample peak; not true peak or LUFS'},'flags':flags,'subjective_visual_acceptance':'pending','subjective_audio_acceptance':'pending'}
