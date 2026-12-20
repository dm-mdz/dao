"""进程内事件总线：服务端推送（SSE）给桌面端和网页，用于泳道图、显存状态、任务进度。"""
import json
import queue
import threading
import time
from collections import deque


class Events:
    def __init__(self, keep=500):
        self.lock = threading.Lock()
        self.subs = set()
        self.recent = deque(maxlen=keep)
        self.seq = 0

    def publish(self, topic, data):
        with self.lock:
            self.seq += 1
            ev = {'seq': self.seq, 'topic': topic, 't': time.time(), 'data': data}
            self.recent.append(ev)
            subs = list(self.subs)
        for q in subs:
            try:
                q.put_nowait(ev)
            except queue.Full:
                pass                       # 慢的订阅者丢事件，不拖慢服务

    def subscribe(self, since=0):
        q = queue.Queue(maxsize=1000)
        with self.lock:
            for ev in self.recent:
                if ev['seq'] > since:
                    q.put_nowait(ev)
            self.subs.add(q)
        return q

    def unsubscribe(self, q):
        with self.lock:
            self.subs.discard(q)

    @staticmethod
    def sse(ev):
        return f"id: {ev['seq']}\nevent: {ev['topic']}\ndata: {json.dumps(ev, ensure_ascii=False)}\n\n".encode('utf-8')
