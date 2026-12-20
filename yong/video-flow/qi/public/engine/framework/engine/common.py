import contextlib
import datetime
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import tempfile

class WorkflowError(ValueError):
    pass

def now():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()

def canonical(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(',', ':'), allow_nan=False).encode('utf-8')

def digest(value):
    return hashlib.sha256(canonical(value)).hexdigest()

def hash_file(path):
    h=hashlib.sha256()
    with open(path,'rb') as f:
        for block in iter(lambda:f.read(1024*1024),b''): h.update(block)
    return h.hexdigest()

def read_json(path):
    with open(path,encoding='utf-8-sig') as f:
        return json.load(f,parse_constant=lambda s: (_ for _ in ()).throw(WorkflowError('Nonfinite JSON number')))

def atomic_json(path,value):
    atomic_bytes(path,canonical(value)+b'\n')

def atomic_bytes(path,data):
    path=Path(path); path.parent.mkdir(parents=True,exist_ok=True)
    fd,tmp=tempfile.mkstemp(prefix='.tmp-',dir=path.parent)
    try:
        with os.fdopen(fd,'wb') as f: f.write(data); f.flush(); os.fsync(f.fileno())
        os.replace(tmp,path)
    finally:
        if os.path.exists(tmp): os.unlink(tmp)

def safe_id(value):
    if not isinstance(value,str) or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]{0,95}',value) or '..' in value:
        raise WorkflowError('Unsafe identifier')
    safe_relative(value)
    return value

def safe_relative(value):
    if not isinstance(value,str) or not value or '\\' in value or ':' in value or value.startswith('/'):
        raise WorkflowError('Unsafe relative path')
    parts=value.split('/')
    reserved={'CON','PRN','AUX','NUL',*[f'COM{i}' for i in range(1,10)],*[f'LPT{i}' for i in range(1,10)]}
    for part in parts:
        if part in ('','.','..') or part[-1:] in ('.',' ') or any(ord(c)<32 or c in '<>"|?*' for c in part) or part.split('.')[0].upper() in reserved:
            raise WorkflowError('Unsafe path component: '+part)
    return Path(*parts)

def no_links(path):
    path=Path(path).absolute()
    for item in [path,*path.parents]:
        if item.exists() or item.is_symlink():
            s=item.lstat()
            if stat.S_ISLNK(s.st_mode) or getattr(s,'st_file_attributes',0)&0x400:
                raise WorkflowError('Symlinks/reparse points forbidden: '+str(item))
    return path

def specific(path):
    p=no_links(path).resolve()
    if p==Path(p.anchor) or len(p.parts)<3 or p==Path.home().resolve():
        raise WorkflowError('Target must be a specific non-root directory')
    return p

def overlap(a,b):
    return a==b or a in b.parents or b in a.parents

def schema(data):
    if not isinstance(data,dict) or type(data.get('schema_version')) is not int or data['schema_version']!=1:
        raise WorkflowError('Unsupported or missing schema_version (expected 1)')

@contextlib.contextmanager
def lock(root):
    path=Path(root)/'.lock'; no_links(path)
    try:
        f=open(path,'x',encoding='utf-8')
    except FileExistsError:
        raise WorkflowError('Project/store locked: '+str(path)+'; inspect PID and stop owner before manually removing a confirmed stale lock')
    try:
        with f: json.dump({'pid':os.getpid(),'created_at':now()},f)
        yield
    finally:
        path.unlink(missing_ok=True)

def event(root,kind,**data):
    path=Path(root)/'events.jsonl'; no_links(path)
    with open(path,'a',encoding='utf-8') as f:
        f.write(canonical({'at':now(),'event':kind,**data}).decode('utf-8')+'\n'); f.flush(); os.fsync(f.fileno())
