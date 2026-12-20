"""AI 接口：初始化、列工具、持有→检索→释放。"""
import json, os, subprocess, sys, threading, time, unittest
from pathlib import Path
HERE = Path(__file__).resolve().parent; sys.path.insert(0, str(HERE.parent)); sys.path.insert(0, str(HERE))
from test_core import CoreTests


class McpTests(CoreTests):
    def test_mcp_roundtrip(self):
        p = subprocess.Popen([sys.executable, '-m', 'core.mcp_server', '--base', f'http://127.0.0.1:{self.port}'], cwd=str(HERE.parent),
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding='utf-8')
        def rpc(i, method, params=None):
            p.stdin.write(json.dumps({'jsonrpc': '2.0', 'id': i, 'method': method, 'params': params or {}}) + '\n'); p.stdin.flush()
            return json.loads(p.stdout.readline())
        self.assertEqual(rpc(1, 'initialize', {'protocolVersion': '2024-11-05'})['result']['serverInfo']['name'], 'broll')
        names = [t['name'] for t in rpc(2, 'tools/list')['result']['tools']]; self.assertIn('broll_search', names)
        hid = json.loads(rpc(3, 'tools/call', {'name': 'broll_hold', 'arguments': {'name': 'AI 测试'}})['result']['content'][0]['text'])['id']
        r = json.loads(rpc(4, 'tools/call', {'name': 'broll_search', 'arguments': {'q': '夜战', 'limit': 3, 'holder': hid}})['result']['content'][0]['text'])
        self.assertEqual(len(r['items']), 3)
        rpc(5, 'tools/call', {'name': 'broll_release', 'arguments': {'id': hid}})
        self.assertEqual(self.get('/api/gpu')['holders'], [])
        p.stdin.close(); p.wait(5)


if __name__ == '__main__':
    unittest.main()
