"""Word location and reference-frame evidence. Does not edit or download media."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess


def sha(path):
    with Path(path).open('rb') as stream: return hashlib.file_digest(stream,'sha256').hexdigest()


def word_spans(units):
    if not isinstance(units,list): raise ValueError('units must be an array')
    text='';spans=[];previous_end=0
    for unit in units:
        if not isinstance(unit,dict): raise ValueError('unit must be an object')
        word=unit.get('display',unit.get('text',''))
        if not isinstance(word,str): raise ValueError('unit display must be text')
        if not word: continue
        start=unit.get('start',unit.get('start_seconds'));end=unit.get('end',unit.get('end_seconds'))
        if not all(type(n) in (int,float) and math.isfinite(n) for n in (start,end)) or start<0 or end<start: raise ValueError('invalid word timing')
        if start<previous_end: raise ValueError('word timing order/overlap is invalid')
        previous_end=end
        basis=unit.get('basis','unknown')
        if basis not in ('measured','interpolated','removed','unknown'): raise ValueError('invalid timing basis')
        spans.append((len(text),len(text)+len(word),start,end,basis,unit.get('id'),word));text+=word
    return text,spans


def locate(units, query):
    if not isinstance(query,str) or not query: raise ValueError('nonempty query required')
    text,spans=word_spans(units)
    hits=[];cursor=0
    while True:
        position=text.find(query,cursor)
        if position<0: break
        cover=[s for s in spans if s[0]<position+len(query) and s[1]>position]
        bases={s[4] for s in cover}
        basis=next((value for value in ('unknown','removed','interpolated') if value in bases),'measured')
        start,end=cover[0][2],cover[-1][3]
        if end<start or (hits and (start<hits[-1]['start'] or end<hits[-1]['end'])): raise ValueError('hit timing order is invalid')
        # A substring inside a display/pronunciation block keeps that whole measured unit's clock.
        hits.append({'text':query,'start':start,'end':end,'basis':basis,
                     'matched_display':''.join(s[6] for s in cover),'unit_ids':[s[5] for s in cover if s[5] is not None],
                     'exact_unit_match':position==cover[0][0] and position+len(query)==cover[-1][1]})
        cursor=position+1
    return hits


def run(args):
    return subprocess.run(args,check=True,capture_output=True,text=True,encoding='utf-8',errors='replace',timeout=120,**({'creationflags':0x08000000} if __import__('os').name=='nt' else {}))


def collect(video, alignment, output, query=None, threshold=.35, font=None):
    from PIL import Image,ImageDraw,ImageFont
    video=Path(video).resolve();output=Path(output)
    if not 0<threshold<1: raise ValueError('threshold must be in (0,1)')
    digest=sha(video)
    # Explicit reference clock binding: audio timings must be tied to this video.
    if alignment.get('source_media_sha256')!=digest: raise ValueError('alignment must bind source_media_sha256 to this reference video')
    info=json.loads(run(['ffprobe','-v','error','-show_format','-show_streams','-of','json',str(video)]).stdout)
    duration=float(info['format']['duration']);units=alignment.get('units',alignment.get('words',[]))
    if not math.isfinite(duration) or duration<=0: raise ValueError('invalid video duration')
    hits=locate(units,query) if query else []
    if not query: word_spans(units)
    if any(hit['start']<0 or hit['end']>duration for hit in hits): raise ValueError('alignment timing outside video')
    if query and not hits: raise ValueError('query not present; no guessed timestamp')
    times=[]
    for hit in hits:
        times.extend([(hit['start'],hit['text']+' · start'),((hit['start']+hit['end'])/2,hit['text']+' · middle'),(max(hit['start'],hit['end']-1/30),hit['text']+' · end')])
    if not times: times=[(duration*i/8,'overview') for i in range(8)]
    if len(times)>120: raise ValueError('too many matches; narrow the query')
    if any(t<0 or t>=duration for t,_ in times): raise ValueError('alignment timing outside video')
    output.mkdir()  # No overwrites, even after a failed earlier run.
    font_object=ImageFont.truetype(str(font),18) if font else ImageFont.load_default(size=18)
    panels=[];manifest=[]
    for i,(time,label) in enumerate(times):
        name=f'frame-{i:03d}.png';target=output/name
        run(['ffmpeg','-v','error','-ss',str(time),'-i',str(video),'-frames:v','1','-vf','scale=480:270:force_original_aspect_ratio=decrease,pad=480:270:(ow-iw)/2:(oh-ih)/2','-n',str(target)])
        with Image.open(target) as image:
            panel=Image.new('RGB',(480,310),'white');panel.paste(image.convert('RGB'),(0,0))
        ImageDraw.Draw(panel).text((8,278),f'{time:.3f}s  {label}',fill='black',font=font_object)
        panels.append(panel);manifest.append({'path':name,'sha256':sha(target),'seconds':time,'label':label})
    rows=math.ceil(len(panels)/3);grid=Image.new('RGB',(1440,rows*310),'#dddddd')
    for i,panel in enumerate(panels):grid.paste(panel,((i%3)*480,(i//3)*310))
    grid.save(output/'word-frame-grid.jpg',quality=93)
    scan=run(['ffmpeg','-hide_banner','-i',str(video),'-vf',f"scale=320:-2,select='gt(scene,{threshold})',showinfo",'-an','-f','null','-'])
    candidates=[float(x) for x in re.findall(r'pts_time:\s*([0-9.]+)',scan.stderr)]
    report={'schema':'reference-evidence/1','source_sha256':digest,'alignment_sha256':hashlib.sha256(json.dumps(alignment,sort_keys=True,ensure_ascii=False).encode()).hexdigest(),'query':query,'hits':hits,'frames':manifest,'grid':{'path':'word-frame-grid.jpg','sha256':sha(output/'word-frame-grid.jpg')},'cut_candidates':candidates,'scene_threshold':threshold,'cuts_confirmed':False,'pronunciation_verified':False}
    (output/'evidence.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('video',type=Path);p.add_argument('--alignment',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--query');p.add_argument('--threshold',type=float,default=.35);p.add_argument('--font',type=Path)
    a=p.parse_args();print(json.dumps(collect(a.video,json.loads(a.alignment.read_text(encoding='utf-8-sig')),a.output,a.query,a.threshold,a.font),ensure_ascii=False))

if __name__=='__main__':main()
