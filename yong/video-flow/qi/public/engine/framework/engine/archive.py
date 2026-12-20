import os
from pathlib import Path
import shutil
import tempfile
from .common import *

def entries(source):
    found=[]; seen=set()
    for base,dirs,files in os.walk(source,followlinks=False):
        for name in dirs+files: no_links(Path(base)/name)
        dirs[:]=[d for d in dirs if d!='__pycache__']
        for name in sorted(files):
            p=Path(base)/name
            if name=='.lock': raise WorkflowError('Active lock marker: '+str(p))
            lower=name.casefold()
            if lower=='.env' or lower.startswith('.env.') or lower in ('credentials','credentials.json','secrets.json','id_rsa','id_ed25519','id_dsa','private.key') or lower.endswith(('.pem','.p12','.pfx','.key')):
                raise WorkflowError('Credential/private-key filename cannot be archived: '+str(p))
            if name.endswith('.pyc'): continue
            if not p.is_file(): raise WorkflowError('Nonregular archive input: '+str(p))
            rel=p.relative_to(source).as_posix(); safe_relative(rel)
            if rel.casefold() in seen: raise WorkflowError('Casefold path collision')
            seen.add(rel.casefold()); found.append({'path':rel,'hash':hash_file(p),'size':p.stat().st_size})
    return sorted(found,key=lambda e:e['path'])

def validate_manifest(m):
    schema(m)
    if m.get('kind') not in ('framework','pack','project') or not isinstance(m.get('files'),list): raise WorkflowError('Invalid archive manifest')
    safe_id(m.get('tag')); seen=set()
    for e in m['files']:
        if not isinstance(e,dict): raise WorkflowError('Invalid file entry')
        safe_relative(e.get('path'))
        key=e['path'].casefold()
        if key in seen or any(key.startswith(x+'/') or x.startswith(key+'/') for x in seen): raise WorkflowError('Colliding archive paths')
        seen.add(key)
        if not re.fullmatch('[0-9a-f]{64}',str(e.get('hash',''))) or type(e.get('size')) is not int or e['size']<0: raise WorkflowError('Invalid object metadata')
    if digest({'kind':m['kind'],'files':m['files']})!=m.get('fingerprint'): raise WorkflowError('Archive manifest fingerprint mismatch')
    unsigned={k:v for k,v in m.items() if k!='manifest_digest'}
    if digest(unsigned)!=m.get('manifest_digest'): raise WorkflowError('Archive manifest digest mismatch')

def verify(store,tag):
    store=specific(store); safe_id(tag); path=store/'tags'/f'{tag}.json'; no_links(path)
    m=read_json(path); validate_manifest(m)
    if m['tag']!=tag: raise WorkflowError('Tag mismatch')
    for e in m['files']:
        p=store/'objects'/e['hash']; no_links(p)
        if not p.is_file() or p.stat().st_size!=e['size'] or hash_file(p)!=e['hash']: raise WorkflowError('Corrupt/missing object: '+e['hash'])
    return {'status':'verified','manifest':m,'fingerprint':m['fingerprint']}

def snapshot(source,store,tag,kind):
    source=specific(source); store=specific(store); safe_id(tag)
    if kind not in ('framework','pack','project') or not source.is_dir(): raise WorkflowError('Invalid snapshot source/kind')
    if overlap(source,store): raise WorkflowError('Source and store must not overlap')
    files=entries(source); fp=digest({'kind':kind,'files':files})
    store.mkdir(parents=True,exist_ok=True)
    with lock(store):
        tagpath=store/'tags'/f'{tag}.json'; no_links(tagpath)
        if tagpath.exists():
            previous=verify(store,tag)
            if previous['fingerprint']!=fp: raise WorkflowError('Immutable tag already refers to different content')
            return {'status':'reused','tag':tag,'fingerprint':fp,'objects_added':0,'objects_reused':len(files)}
        added=0; reused=0
        for e in files:
            obj=store/'objects'/e['hash']; no_links(obj); obj.parent.mkdir(parents=True,exist_ok=True)
            if obj.exists():
                if not obj.is_file() or obj.stat().st_size!=e['size'] or hash_file(obj)!=e['hash']: raise WorkflowError('Corrupted existing object '+e['hash'])
                reused+=1; continue
            fd,tmp=tempfile.mkstemp(prefix='.tmp-',dir=obj.parent); os.close(fd)
            try:
                shutil.copyfile(source/safe_relative(e['path']),tmp)
                if hash_file(tmp)!=e['hash'] or Path(tmp).stat().st_size!=e['size']: raise WorkflowError('Source changed during snapshot')
                os.rename(tmp,obj); added+=1
            finally:
                if os.path.exists(tmp): os.unlink(tmp)
        if entries(source)!=files: raise WorkflowError('Source changed during snapshot')
        m={'schema_version':1,'tag':tag,'kind':kind,'created_at':now(),'files':files,'fingerprint':fp}
        m['manifest_digest']=digest(m); atomic_json(tagpath,m)
        return {'status':'created','tag':tag,'fingerprint':fp,'objects_added':added,'objects_reused':reused}

def restore(store,tag,target):
    target=specific(target); store=specific(store)
    if target.exists() or overlap(target,store): raise WorkflowError('Restore target exists or overlaps store')
    result=verify(store,tag); m=result['manifest']; target.parent.mkdir(parents=True,exist_ok=True)
    stage=Path(tempfile.mkdtemp(prefix='.'+target.name+'-',dir=target.parent))
    try:
        for e in m['files']:
            dst=stage/safe_relative(e['path']); dst.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(store/'objects'/e['hash'],dst)
            if hash_file(dst)!=e['hash']: raise WorkflowError('Object changed during restore')
        if target.exists(): raise WorkflowError('Restore target appeared during restore')
        os.rename(stage,target)
    finally:
        if stage.exists(): shutil.rmtree(stage)
    return {'status':'restored','target':str(target),'manifest':m}


def bundle(manifest,root,target,output=None,manifest_only=False,roots=None):
    """Export only the selected revision asset's declared, verified dependency closure."""
    root=specific(root); target=specific(target); manifest=no_links(manifest).resolve()
    repo=Path(__file__).resolve().parents[5]
    if target.is_relative_to(repo) or target.exists(): raise WorkflowError('Bundle needs a new external target')
    document=read_json(manifest); original_manifest_hash=hash_file(manifest)
    if document.get('schema')!='revision-assets/1' or not isinstance(document.get('assets'),list):
        raise WorkflowError('Bundle requires revision-assets/1')
    allowed={'project':root}
    if roots is not None:
        configured=read_json(roots)
        if not isinstance(configured,dict): raise WorkflowError('Root mapping must be an explicit object')
        for key,value in configured.items():
            safe_id(key)
            if key=='project': raise WorkflowError('Cannot replace the primary project root')
            allowed[key]=specific(value)
    if any(overlap(target,value) for value in allowed.values()): raise WorkflowError('Bundle target overlaps an input root')
    items={}
    for item in document['assets']:
        if not isinstance(item,dict) or not isinstance(item.get('id'),str) or not item['id'] or item['id'] in items:
            raise WorkflowError('Unique asset IDs required')
        items[item['id']]=item
    selected=output or document.get('output'); ordered=[]; visiting=set(); done=set()
    def visit(key):
        if key in visiting: raise WorkflowError('Bundle dependency cycle')
        if key in done: return
        if key not in items: raise WorkflowError('Missing declared dependency: '+str(key))
        item=items[key]
        if not re.fullmatch('[0-9a-f]{64}',str(item.get('sha256',''))) or not isinstance(item.get('inputs'),dict):
            raise WorkflowError('Invalid asset fingerprint/dependencies: '+key)
        visiting.add(key)
        for parent,expected in item['inputs'].items():
            visit(parent)
            if items[parent]['sha256']!=expected: raise WorkflowError('Stale dependency binding: '+key+' -> '+parent)
        visiting.remove(key); done.add(key); ordered.append(key)
    visit(selected)
    sources={}; exported=[]; total=0
    forbidden={'.env','credentials','credentials.json','secrets.json','id_rsa','id_ed25519','id_dsa','private.key'}
    for key in ordered:
        item=items[key]; rid=item.get('root_id','project')
        if rid not in allowed: raise WorkflowError('Unconfigured asset root: '+str(rid))
        relative=safe_relative(item.get('path')); path=no_links(allowed[rid]/relative).resolve()
        if not path.is_relative_to(allowed[rid]) or not path.is_file(): raise WorkflowError('Missing/nonregular dependency: '+key)
        lower=path.name.casefold()
        if lower in forbidden or lower.startswith('.env.') or lower.endswith(('.pem','.p12','.pfx','.key')):
            raise WorkflowError('Credential/private-key filename cannot be bundled: '+key)
        if hash_file(path)!=item['sha256']: raise WorkflowError('Changed dependency: '+key)
        destination='assets/'+digest(key)[:24]+'/'+path.name
        safe_relative(destination); size=path.stat().st_size; total+=size; sources[key]=path
        # Paths in the portable manifest are relative; private absolute source roots stay external.
        exported.append({'id':key,'path':destination,'sha256':item['sha256'],'inputs':dict(item['inputs']),'size':size})
    result={'schema':'dependency-bundle/1','output':selected,'manifest_only':bool(manifest_only),
            'media_copied':not manifest_only,'asset_ids':ordered,'total_bytes':total,'source_manifest_sha256':original_manifest_hash,
            'human_acceptance':'not_inferred'}
    portable={'schema':'revision-assets/1','output':selected,'assets':exported}
    target.parent.mkdir(parents=True,exist_ok=True)
    stage=Path(tempfile.mkdtemp(prefix='.'+target.name+'-',dir=target.parent))
    try:
        if not manifest_only:
            for item in exported:
                dest=stage/safe_relative(item['path']);dest.parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(sources[item['id']],dest)
                if hash_file(dest)!=item['sha256'] or dest.stat().st_size!=item['size']: raise WorkflowError('Dependency changed while copying')
        # Detect concurrent changes in both the manifest and every selected source, even in list-only mode.
        if hash_file(manifest)!=original_manifest_hash or any(hash_file(sources[item['id']])!=item['sha256'] for item in exported):
            raise WorkflowError('Inputs changed during bundle construction')
        atomic_json(stage/'revision-assets.json',portable);atomic_json(stage/'bundle.json',result)
        if target.exists(): raise WorkflowError('Bundle target appeared during export')
        os.rename(stage,target)
    finally:
        if stage.exists(): shutil.rmtree(stage)
    return {**result,'target':str(target)}
