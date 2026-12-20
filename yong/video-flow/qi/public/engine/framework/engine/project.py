import copy
import math
import os
from pathlib import Path
import shutil
import tempfile
from .common import *
from . import media

def integer(v,name,minimum=0):
    if type(v) is not int or v<minimum: raise WorkflowError('Invalid integer '+name)

def number(v,name,lo,hi):
    if type(v) not in (int,float) or not math.isfinite(v) or not lo<=v<=hi: raise WorkflowError('Invalid number '+name)

def validate(m,root=None):
    schema(m)
    if m.get('fps')!=30: raise WorkflowError('V1 requires fps=30')
    for k in ('width','height'):
        integer(m.get(k),k,2)
        if m[k]>3840 or m[k]%2: raise WorkflowError('Dimensions must be even and <=3840')
    if not isinstance(m.get('name'),str) or not m['name'].strip(): raise WorkflowError('Project name required')
    scenes=m.get('scenes'); mixes=m.get('mixes',[])
    if not isinstance(scenes,list) or not 1<=len(scenes)<=200: raise WorkflowError('Require 1..200 scenes')
    if not isinstance(mixes,list) or len(mixes)>8: raise WorkflowError('Maximum 8 mixes')
    if not isinstance(m.get('narration'),dict): raise WorkflowError('Narration required')
    if 'gain' in m['narration']: number(m['narration']['gain'],'narration gain',0,2)
    ids=set(); probes={}; checked_video=set()
    for s in scenes:
        if not isinstance(s,dict): raise WorkflowError('Invalid scene')
        sid=safe_id(s.get('id'))
        if sid.casefold() in ids: raise WorkflowError('Duplicate scene ID')
        ids.add(sid.casefold()); integer(s.get('duration_frames'),'duration_frames',1); number(s.get('brightness',0.0),'brightness',-0.2,0.2)
        s.setdefault('brightness',0.0)
    total=sum(s['duration_frames'] for s in scenes)
    for item,isvideo in [(s,True) for s in scenes]+[(m['narration'],False)]+[(a,False) for a in mixes]:
        if not isinstance(item,dict): raise WorkflowError('Invalid source object')
        integer(item.get('start_frame'),'start_frame')
        if item in mixes: number(item.get('gain'),'gain',0,2)
        source=item.get('source')
        if not isinstance(source,str): raise WorkflowError('Source path required')
        if root is None:
            p=Path(source)
            if not p.is_absolute(): raise WorkflowError('Create sources must be absolute')
        else: p=root/safe_relative(source)
        no_links(p)
        if not p.is_file(): raise WorkflowError('Missing/nonregular source '+str(p))
        if p not in probes: probes[p]=media.probe(p)
        info=probes[p]; s=media.stream(info,'video' if isvideo else 'audio')
        if not s: raise WorkflowError('Required media stream absent '+str(p))
        if isvideo and p not in checked_video:
            media.require_cfr30(p,info); checked_video.add(p)
        need=(item['start_frame']+(item['duration_frames'] if isvideo else total))/30
        if media.duration(info,s)+0.002<need: raise WorkflowError('Source interval exceeds available duration: '+str(p))
    return m

def create(manifest,project):
    target=specific(project)
    if target.exists(): raise WorkflowError('Project target already exists')
    m=validate(read_json(manifest))
    sources=[*m['scenes'],m['narration'],*m.get('mixes',[])]
    for item in sources:
        if overlap(target,Path(item['source']).resolve().parent): raise WorkflowError('Project target overlaps source directory')
    target.parent.mkdir(parents=True,exist_ok=True); stage=Path(tempfile.mkdtemp(prefix='.'+target.name+'-',dir=target.parent))
    try:
        (stage/'inputs').mkdir()
        for item in sources:
            item['source']=import_asset(stage,Path(item['source']))
        atomic_json(stage/'manifest.json',m); atomic_json(stage/'state.json',{'schema_version':1,'scenes':{},'history':[],'status':'created'})
        event(stage,'created',name=m['name'])
        if target.exists(): raise WorkflowError('Project target appeared')
        os.rename(stage,target)
    finally:
        if stage.exists(): shutil.rmtree(stage)
    return {'status':'created','project':str(target)}

def import_asset(root,source):
    no_links(source); inputs=root/'inputs'; no_links(inputs); h=hash_file(source)
    for existing in inputs.glob(h+'.*'):
        no_links(existing)
        if not existing.is_file() or hash_file(existing)!=h: raise WorkflowError('Corrupt existing imported asset')
        return existing.relative_to(root).as_posix()
    suffix=source.suffix.lower()
    if not re.fullmatch(r'\.[a-z0-9]{1,12}',suffix): suffix='.bin'
    dest=inputs/(h+suffix); fd,tmp=tempfile.mkstemp(prefix='.import-',dir=inputs); os.close(fd)
    try:
        shutil.copyfile(source,tmp)
        if hash_file(tmp)!=h or hash_file(source)!=h: raise WorkflowError('Source changed while importing')
        os.rename(tmp,dest)
    finally:
        if os.path.exists(tmp): os.unlink(tmp)
    return dest.relative_to(root).as_posix()

def replace_scene(project,scene,source,start_frame,reason):
    root=specific(project); integer(start_frame,'start_frame')
    if not reason.strip(): raise WorkflowError('Replacement reason required')
    source=Path(source)
    if not source.is_absolute(): raise WorkflowError('Replacement source must be absolute')
    no_links(source)
    if not source.is_file(): raise WorkflowError('Replacement source must be a regular file')
    with lock(root):
        root,m,state=load(root)
        target=next((s for s in m['scenes'] if s['id']==scene),None)
        if target is None: raise WorkflowError('Scene not found')
        info=media.probe(source); video=media.stream(info,'video')
        media.require_cfr30(source,info)
        if not video or media.duration(info,video)+0.002<(start_frame+target['duration_frames'])/30: raise WorkflowError('Replacement interval exceeds source duration')
        rel=import_asset(root,source)
        change={'at':now(),'scene':scene,'old_source':target['source'],'source':rel,'old_start_frame':target['start_frame'],'start_frame':start_frame,'reason':reason}
        target['source']=rel; target['start_frame']=start_frame
        state.setdefault('history',[]).append(change); state['status']='revision_pending'
        atomic_json(root/'manifest.json',m); atomic_json(root/'state.json',state); event(root,'scene_replaced',**change)
    return {'status':'replaced','change':change}

def load(root):
    root=specific(root)
    for p in [root/'manifest.json',root/'state.json',root/'outputs',root/'outputs/scenes']: no_links(p)
    m=read_json(root/'manifest.json'); state=read_json(root/'state.json'); schema(m); schema(state)
    return root,m,state

def status(project):
    root,m,state=load(project)
    stale=[]; keys=[]; fp=media.fingerprint()
    for s in m['scenes']:
        source=root/safe_relative(s['source']); no_links(source)
        key=digest({'source':hash_file(source),'scene':s,'width':m['width'],'height':m['height'],'fps':m['fps'],'engine':fp}); keys.append(key)
        previous=state.get('scenes',{}).get(s['id'],{}); dst=root/'outputs/scenes'/f"{safe_id(s['id'])}.mp4"; no_links(dst)
        if previous.get('key')!=key or not dst.is_file() or hash_file(dst)!=previous.get('output_hash'): stale.append(s['id'])
    audio=[]
    for a in [m['narration'],*m.get('mixes',[])]:
        source=root/safe_relative(a['source']); no_links(source); audio.append({**a,'source_hash':hash_file(source)})
    finalkey=digest({'scenes':keys,'audio':audio,'engine':fp}); final=root/'outputs/final.mp4'; report=root/'outputs/technical-report.json'
    no_links(final); no_links(report); previous=state.get('final',{})
    valid=not stale and previous.get('key')==finalkey and final.is_file() and hash_file(final)==previous.get('output_hash') and report.is_file() and hash_file(report)==previous.get('report_hash')
    return {'project':str(root),'manifest':m,'state':state,'locked':(root/'.lock').exists(),'cache_valid':valid,'stale_scenes':stale,'status':state['status'] if valid else 'stale'}

def revise(project,scene,brightness,reason):
    root=specific(project); number(brightness,'brightness',-0.2,0.2)
    if not reason.strip(): raise WorkflowError('Revision reason required')
    with lock(root):
        root,m,state=load(root); schema(m)
        s=next((s for s in m['scenes'] if s['id']==scene),None)
        if s is None: raise WorkflowError('Scene not found')
        change={'at':now(),'scene':scene,'old_brightness':s.get('brightness',0),'brightness':brightness,'reason':reason}
        s['brightness']=brightness; state.setdefault('history',[]).append(change); state['status']='revision_pending'
        atomic_json(root/'manifest.json',m); atomic_json(root/'state.json',state); event(root,'revised',**change)
    return {'status':'revised','change':change}

def run(project):
    root=specific(project)
    with lock(root):
        root,m,state=load(root); started=now(); state['last_run_started_at']=started
        try:
            validate(m,root); fp=media.fingerprint(); rendered=[]; reused=[]; keys=[]
            out=root/'outputs'; (out/'scenes').mkdir(parents=True,exist_ok=True)
            for s in m['scenes']:
                sid=s['id']; dst=out/'scenes'/f'{sid}.mp4'; no_links(dst)
                key=digest({'source':hash_file(root/s['source']),'scene':s,'width':m['width'],'height':m['height'],'fps':m['fps'],'engine':fp}); keys.append(key)
                previous=state.setdefault('scenes',{}).get(sid,{})
                if previous.get('key')==key and previous.get('status')=='complete' and dst.is_file() and hash_file(dst)==previous.get('output_hash'):
                    reused.append(sid); continue
                tmp=out/'scenes'/f'{sid}.pending.mp4'; no_links(tmp)
                state['scenes'][sid]={'status':'rendering','key':key,'started_at':now()}; atomic_json(root/'state.json',state)
                try:
                    media.render_scene(root/s['source'],tmp,s,m,out/f'{sid}-ffmpeg.log')
                    video=media.stream(media.probe(tmp),'video')
                    if not video or int(video.get('nb_read_frames',0))!=s['duration_frames']: raise WorkflowError('Rendered scene frame count mismatch')
                    os.replace(tmp,dst)
                finally:
                    if tmp.is_file(): tmp.unlink(missing_ok=True)
                state['scenes'][sid]={'status':'complete','key':key,'source_hash':hash_file(root/s['source']),'engine_fingerprint':fp,'output_hash':hash_file(dst),'started_at':state['scenes'][sid]['started_at'],'completed_at':now()}
                atomic_json(root/'state.json',state); event(root,'scene_rendered',scene=sid,key=key); rendered.append(sid)
            audio=[{**a,'source_hash':hash_file(root/a['source'])} for a in [m['narration'],*m.get('mixes',[])]]
            finalkey=digest({'scenes':keys,'audio':audio,'engine':fp}); final=out/'final.mp4'; no_links(final); reportpath=out/'technical-report.json'; no_links(reportpath)
            prev=state.get('final',{}); finalreused=False
            if prev.get('key')==finalkey and final.is_file() and hash_file(final)==prev.get('output_hash') and reportpath.is_file() and hash_file(reportpath)==prev.get('report_hash'):
                report=read_json(reportpath); finalreused=True
            else:
                tmp=out/'final.pending.mp4'; no_links(tmp)
                try:
                    mixpeak=media.render_final(root,m,tmp,out/'final-ffmpeg.log'); report=media.technical(tmp,m,mixpeak)
                    os.replace(tmp,final); atomic_json(reportpath,report)
                finally:
                    if tmp.is_file(): tmp.unlink(missing_ok=True)
                state['final']={'key':finalkey,'output_hash':hash_file(final),'report_hash':hash_file(reportpath),'completed_at':now(),'status':report['status']}
            state['status']='complete' if report['status']=='pass' else 'manual_review'; state['last_run_completed_at']=now(); atomic_json(root/'state.json',state)
            event(root,'run_completed',status=state['status'],rendered_scenes=rendered,reused_scenes=reused)
            return {'status':state['status'],'rendered_scenes':rendered,'reused_scenes':reused,'total_frames':sum(s['duration_frames'] for s in m['scenes']),'final_path':str(final),'final_hash':hash_file(final),'final_reused':finalreused,'technical_status':report['status']}
        except BaseException as exc:
            state['status']='failed'; state['last_error']=str(exc)
            for s in state.get('scenes',{}).values():
                if s.get('status')=='rendering': s['status']='failed'
            atomic_json(root/'state.json',state); event(root,'run_failed',error=str(exc)); raise
