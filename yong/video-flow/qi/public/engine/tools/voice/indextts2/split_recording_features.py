"""Assign preprocessed features by the predeclared content-group split."""
import json
from pathlib import Path
root = Path(__file__).resolve().parent/'data/recordings_v1'
records = [json.loads(line) for line in (root/'manifest.jsonl').read_text(encoding='utf-8').splitlines()]
by_id = {r['id']:r for r in records}
processed = root/'processed'
features = [json.loads(line) for line in (processed/'train_manifest.jsonl').read_text(encoding='utf-8').splitlines()]
assert len(features)==len(records), (len(features),len(records))
for split in ('train','val'):
    rows = [r for r in features if by_id[r['id']]['split']==split]
    (processed/f'{split}_grouped.jsonl').write_text(''.join(json.dumps(r,ensure_ascii=False)+'\n' for r in rows),encoding='utf-8')
    print(split, len(rows))
