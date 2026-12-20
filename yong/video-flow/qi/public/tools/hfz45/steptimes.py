# 从链脚本日志里取每步用时（行尾形如 “<步骤> 10/27/2026 14:07:28” 或 “start 10/27/2026 …”）
import re, sys, datetime, subprocess
pat = re.compile(r'^﻿?\s*(.*?)\s*(\d{2}/\d{2}/\d{4} \d{1,2}:\d{2}:\d{2})\s*$')
for f in sys.argv[1:]:
    raw = open(f, 'rb').read()
    txt = raw.decode('utf-16') if raw[:2] in (b'\xff\xfe', b'\xfe\xff') else raw.decode('utf-8', 'replace')
    prev = None; print('##', f.split('/')[-1])
    for ln in txt.splitlines():
        m = pat.match(ln)
        if not m: continue
        t = datetime.datetime.strptime(m.group(2), '%m/%d/%Y %H:%M:%S'); lab = m.group(1)[-40:]
        if prev: print(f'  {lab:<40} {t:%H:%M:%S}  {(t - prev).total_seconds() / 60:6.1f} min')
        else: print(f'  {lab:<40} {t:%H:%M:%S}')
        prev = t
