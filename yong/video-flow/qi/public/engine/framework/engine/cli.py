import argparse
import json
import sys
from pathlib import Path
from .common import WorkflowError
from . import archive, media, project

class Parser(argparse.ArgumentParser):
    def error(self,message): raise WorkflowError(message)

def main(argv=None):
    try:
        parser=Parser(description='Standalone local video workflow (schema 1)')
        sub=parser.add_subparsers(dest='command',required=True)
        sub.add_parser('doctor')
        p=sub.add_parser('create'); p.add_argument('--manifest',required=True); p.add_argument('--project',required=True)
        for name in ('run','status'):
            p=sub.add_parser(name); p.add_argument('--project',required=True)
        p=sub.add_parser('revise'); p.add_argument('--project',required=True); p.add_argument('--scene',required=True); p.add_argument('--brightness',type=float,required=True); p.add_argument('--reason',required=True)
        p=sub.add_parser('replace-scene'); p.add_argument('--project',required=True); p.add_argument('--scene',required=True); p.add_argument('--source',required=True); p.add_argument('--start-frame',type=int,required=True); p.add_argument('--reason',required=True)
        p=sub.add_parser('snapshot'); p.add_argument('--source',required=True); p.add_argument('--store',required=True); p.add_argument('--tag',required=True); p.add_argument('--kind',choices=['framework','pack','project'],required=True)
        p=sub.add_parser('bundle'); p.add_argument('--manifest',required=True); p.add_argument('--root',required=True); p.add_argument('--target',required=True)
        p.add_argument('--output',help='Selected adopted output asset ID; defaults to manifest output')
        p.add_argument('--manifest-only',action='store_true'); p.add_argument('--roots',help='Optional external JSON mapping of explicit root IDs to directories')
        for name in ('verify','restore'):
            p=sub.add_parser(name); p.add_argument('--store',required=True); p.add_argument('--tag',required=True)
            if name=='restore': p.add_argument('--target',required=True)
        args=vars(parser.parse_args(argv)); name=args.pop('command')
        repo=Path(__file__).resolve().parents[5]
        for field in ('project','store','target'):
            if args.get(field) and Path(args[field]).resolve().is_relative_to(repo):
                raise WorkflowError('Private project outputs and archives must be outside the management repository')
        if name=='doctor': result={'status':'ready','python':sys.version.split()[0],'ffmpeg':media.executable('ffmpeg'),'ffprobe':media.executable('ffprobe'),'engine_fingerprint':media.fingerprint()}
        elif name in ('create','run','revise','status','replace-scene'): result=getattr(project,name.replace('-','_'))(**args)
        else: result=getattr(archive,name)(**args)
        print(json.dumps(result,ensure_ascii=True,allow_nan=False)); return 0
    except (Exception,KeyboardInterrupt) as exc:
        print(json.dumps({'status':'error','error':str(exc) or 'Interrupted','error_type':type(exc).__name__},ensure_ascii=True)); return 1
