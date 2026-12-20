"""镜头库的 AI 接口（MCP，stdio）：把 broll-core 的 HTTP 接口包成工具，供 Claude / Codex 选镜时调用。

python -m core.mcp_server [--base http://127.0.0.1:43209]
约定（用户 2026-10-24 定的显存规则）：进入选镜等重度使用阶段先 broll_hold，阶段结束 broll_release；
忘了放会在闲置超时后兜底释放。"""
import argparse
import json
import ssl
import sys
import urllib.parse
import urllib.request

BASE = 'http://127.0.0.1:43209'
CTX = ssl._create_unverified_context()      # 局域网自签证书：只连本机服务

TOOLS = [
    {'name': 'broll_search', 'description': '用中文描述画面检索镜头库，返回带匹配度、时长、出处、标签的镜头列表。选镜阶段请带上 holder（broll_hold 返回的 id）。',
     'inputSchema': {'type': 'object', 'properties': {
         'q': {'type': 'string', 'description': '中文画面描述，如“夜里举着火把行军”'},
         'like': {'type': 'string', 'description': '找相似镜头：md5:idx（与 q 二选一）'},
         'types': {'type': 'array', 'items': {'type': 'string'}}, 'series': {'type': 'string'},
         'nosub': {'type': 'boolean'}, 'nologo': {'type': 'boolean'}, 'good': {'type': 'boolean'},
         'mindur': {'type': 'number'}, 'limit': {'type': 'integer', 'default': 12}, 'holder': {'type': 'string'}}}},
    {'name': 'broll_hold', 'description': '进入重度使用阶段（如一期选镜）时持有检索显存，期间不会因闲置释放。返回持有 id。',
     'inputSchema': {'type': 'object', 'properties': {'name': {'type': 'string', 'description': '谁在用，如“AI 会话 · 示例期次 EP-006 选镜”'}}, 'required': ['name']}},
    {'name': 'broll_release', 'description': '阶段结束主动放掉自己的持有（必须做）。',
     'inputSchema': {'type': 'object', 'properties': {'id': {'type': 'string'}}, 'required': ['id']}},
    {'name': 'broll_gpu', 'description': '查看检索显存状态：是否加载、谁持有、几秒后兜底释放。', 'inputSchema': {'type': 'object', 'properties': {}}},
    {'name': 'broll_use', 'description': '把一个镜头从原片截到工程 source/broll（前后各留 pad 秒），并记来源.csv。',
     'inputSchema': {'type': 'object', 'properties': {'md5': {'type': 'string'}, 'idx': {'type': 'integer'}, 'project': {'type': 'string'}, 'pad': {'type': 'number', 'default': 0.5}}, 'required': ['md5', 'idx']}},
    {'name': 'broll_note', 'description': '标注镜头：good（好用）/ bad（不能用，之后检索默认隐藏）/ 空（清除），可附备注。',
     'inputSchema': {'type': 'object', 'properties': {'md5': {'type': 'string'}, 'idx': {'type': 'integer'}, 'verdict': {'type': 'string', 'enum': ['good', 'bad', '']}, 'note': {'type': 'string'}}, 'required': ['md5', 'idx']}},
    {'name': 'broll_jobs', 'description': '建库任务概况：任务状态、进度、瓶颈工序、入库检查待处理项。', 'inputSchema': {'type': 'object', 'properties': {}}},
]


def call(path, body=None):
    req = urllib.request.Request(BASE + path, json.dumps(body).encode() if body is not None else None,
                                 {'Content-Type': 'application/json'} if body is not None else {})
    with urllib.request.urlopen(req, context=CTX if BASE.startswith('https') else None, timeout=300) as r:
        return json.loads(r.read())


def run_tool(name, a):
    if name == 'broll_search':
        p = {'limit': str(a.get('limit', 12))}
        if a.get('like'): p['like'] = a['like']
        else: p['q'] = a.get('q', '')
        for k in ('series', 'holder'):
            if a.get(k): p[k] = a[k]
        for k in ('nosub', 'nologo', 'good'):
            if a.get(k): p[k] = '1'
        if a.get('types'): p['type'] = ','.join(a['types'])
        if a.get('mindur'): p['mindur'] = str(a['mindur'])
        r = call('/api/search?' + urllib.parse.urlencode(p))
        keep = ('md5', 'idx', 'score', 'title', 'series', 'season', 't0', 't1', 'dur', 'type', 'tags', 'sub', 'sub_text', 'logo', 'res', 'verdict', 'thumbs')
        return {'n': r['n'], 'seconds': r['seconds'], 'items': [{k: it.get(k) for k in keep} for it in r['items']],
                'thumb_url': BASE + '/thumb/<md5>/<thumb>'}
    if name == 'broll_hold': return call('/api/gpu/hold', {'name': a['name']})
    if name == 'broll_release': return call('/api/gpu/release', {'id': a['id']})
    if name == 'broll_gpu': return call('/api/gpu')
    if name == 'broll_use': return call('/api/use', {k: a[k] for k in ('md5', 'idx', 'project', 'pad') if k in a})
    if name == 'broll_note': return call('/api/note', {**{k: a[k] for k in ('md5', 'idx', 'verdict', 'note') if k in a}, 'who': 'AI'})
    if name == 'broll_jobs':
        s = call('/api/jobs')
        return {'jobs': s['jobs'], 'bottleneck': s['lanes']['bottleneck'], 'busy': {l['name']: l['busy'] for l in s['lanes']['lanes']},
                'checks_open': [c for c in s['checks'] if c['status'] == 'open'], 'blockers': s['blockers']}
    raise ValueError('没有这个工具：' + name)


def main(argv=None):
    global BASE
    ap = argparse.ArgumentParser(); ap.add_argument('--base', default=BASE); BASE = ap.parse_args(argv).base.rstrip('/')
    out = sys.stdout
    for line in sys.stdin:
        try:
            msg = json.loads(line)
        except ValueError:
            continue
        mid, method = msg.get('id'), msg.get('method')
        if mid is None:
            continue                                   # 通知（如 notifications/initialized）不回
        try:
            if method == 'initialize':
                res = {'protocolVersion': msg['params'].get('protocolVersion', '2024-11-05'), 'capabilities': {'tools': {}},
                       'serverInfo': {'name': 'broll', 'version': '1.0'},
                       'instructions': '镜头库：选镜前 broll_hold，选完 broll_release；检索结果是候选，选哪个由你看缩略图判断。'}
            elif method == 'tools/list':
                res = {'tools': TOOLS}
            elif method == 'tools/call':
                r = run_tool(msg['params']['name'], msg['params'].get('arguments') or {})
                res = {'content': [{'type': 'text', 'text': json.dumps(r, ensure_ascii=False)}]}
            elif method == 'ping':
                res = {}
            else:
                out.write(json.dumps({'jsonrpc': '2.0', 'id': mid, 'error': {'code': -32601, 'message': 'method not found'}}) + '\n'); out.flush(); continue
            out.write(json.dumps({'jsonrpc': '2.0', 'id': mid, 'result': res}, ensure_ascii=False) + '\n')
        except Exception as e:
            out.write(json.dumps({'jsonrpc': '2.0', 'id': mid, 'result': {'isError': True, 'content': [{'type': 'text', 'text': f'{type(e).__name__}: {e}'}]}}, ensure_ascii=False) + '\n')
        out.flush()


if __name__ == '__main__':
    main()
