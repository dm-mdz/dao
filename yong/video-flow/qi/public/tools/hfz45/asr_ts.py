# 转写 + 每字时间，写 UTF-8 文件：python asr_ts.py <out.txt> <wav>...
import sys, re
from funasr import AutoModel
m = AutoModel(model='paraformer-zh', disable_update=True, log_level='ERROR'); HAN = re.compile(r'[一-鿿]')
with open(sys.argv[1], 'w', encoding='utf-8') as f:
    for p in sys.argv[2:]:
        for g in m.generate(input=p):
            t = HAN.findall(g.get('text', '')); ts = g.get('timestamp') or []
            f.write(p.split('\\')[-1] + '\n' + ' '.join(f'{c}{a/1000:.2f}' for c, (a, b) in zip(t, ts)) + '\n')
