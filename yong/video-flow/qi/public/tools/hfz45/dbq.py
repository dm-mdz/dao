import sqlite3, sys, json
import os as _o, sys as _s; _s.path.insert(0, _o.path.dirname(_o.path.dirname(_o.path.abspath(__file__)))); from paths import P as VP, local as VL  # 本机路径只从 qi/private/config/<电脑名>.json 读
db = sqlite3.connect(VL(VP('broll_db')) + '/broll.sqlite'); db.row_factory = sqlite3.Row
print([r[1] for r in db.execute('pragma table_info(videos)')])
r = db.execute("select * from videos where md5 like ?", (sys.argv[1] + '%',)).fetchone(); print(json.dumps(dict(r), ensure_ascii=False)[:1500] if r else None)
