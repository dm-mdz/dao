# 镜头库 videos 表 → videos.json（md5 → 本地路径、系列、分辨率、帧率、台标）
import sqlite3, json, sys
import os as _o, sys as _s; _s.path.insert(0, _o.path.dirname(_o.path.dirname(_o.path.abspath(__file__)))); from paths import P as VP, local as VL  # 本机路径只从 qi/private/config/<电脑名>.json 读
db = sqlite3.connect(VL(VP('broll_db')) + '/broll.sqlite'); db.row_factory = sqlite3.Row
cols = [r[1] for r in db.execute('pragma table_info(videos)')]
print(cols)
out = {}
for r in db.execute('select * from videos'):
    d = dict(r); out[d['md5']] = dict(local=d.get('path') or d.get('local') or d.get('file'), series=d.get('series'), title=d.get('title'), w=d.get('w'), h=d.get('h'), fps=d.get('fps'), logo=d.get('logo'), dur=d.get('dur') or d.get('duration'))
json.dump(out, open(sys.argv[1], 'w', encoding='utf-8'), ensure_ascii=False)
print(len(out))
