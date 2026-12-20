"""检索用的文字模型（Chinese-CLIP 文字塔）占显存的规则。

用户 2026-10-24 定：AI 在重度使用阶段（比如选镜）持有，常驻；该阶段结束由 AI 主动释放；
闲置自动释放只是兜底（例如 AI 上下文压缩后忘了释放），时间可调；界面上还能手动立即释放。

- 持有（hold）：调用方报名字（如“AI 会话 · 第三期选镜”），持有期间不因闲置释放。
- 释放（release）：调用方自己放；全部放完后才按闲置计时。
- 立即释放（release_all）：清空持有者并卸载模型。
- 没人持有时的检索照样能用：用时加载，闲置超时卸载。"""
import gc
import os
import threading
import time
import uuid


class TextModel:
    def __init__(self, cfg, events=None):
        self.cfg = cfg
        self.events = events
        self.lock = threading.RLock()
        self.model = self.proc = None
        self.device = None
        self.loaded_at = None
        self.last_use = None
        self.holders = {}               # id -> {name, since, last_use}
        self.fake = os.environ.get('BROLL_FAKE_MODEL') == '1'
        self._stop = threading.Event()
        threading.Thread(target=self._idle_loop, daemon=True, name='gpu-idle').start()

    # ---------------------------------------------------------------- state
    def state(self):
        with self.lock:
            now = time.time()
            idle_limit = self.cfg.settings['idle_release_min'] * 60
            left = None
            if self.model is not None and not self.holders and self.last_use:
                left = max(0, int(idle_limit - (now - self.last_use)))
            return {'loaded': self.model is not None, 'device': self.device,
                    'loaded_at': self.loaded_at, 'last_use': self.last_use,
                    'holders': [dict(id=k, **v) for k, v in self.holders.items()],
                    'idle_release_min': self.cfg.settings['idle_release_min'],
                    'release_in_s': left, 'vram_gb': self._vram()}

    def _vram(self):
        if self.fake or self.model is None:
            return 0.0
        try:
            import torch
            if self.device == 'cuda' and torch.cuda.is_available():
                return round(torch.cuda.memory_allocated() / 1e9, 2)
            if self.device == 'mps' and hasattr(torch, 'mps') and hasattr(torch.mps, 'current_allocated_memory'):
                return round(torch.mps.current_allocated_memory() / 1e9, 2)
            return 0.0
        except Exception:
            return None

    def _emit(self, kind, **kw):
        if self.events:
            self.events.publish('gpu', dict(kind=kind, **kw, state=self.state()))

    # ---------------------------------------------------------------- load / unload
    def _load(self):
        if self.model is not None:
            return
        t0 = time.time()
        if self.fake:
            self.model, self.proc, self.device = 'fake', 'fake', 'fake'
        else:
            os.environ.setdefault('HF_HOME', self.cfg.hf_home)
            os.environ.setdefault('HF_HUB_OFFLINE', '1')
            import torch
            from transformers import ChineseCLIPModel, ChineseCLIPProcessor
            if torch.cuda.is_available():
                dev = 'cuda'
            elif hasattr(torch.backends, 'mps') and torch.backends.mps.is_available():
                dev = 'mps'
            else:
                dev = 'cpu'
            dtype = torch.float16 if dev == 'cuda' else torch.float32
            m = ChineseCLIPModel.from_pretrained(self.cfg.clip_model, torch_dtype=dtype)
            # 检索只用文字塔：图像塔不进显存
            m.vision_model = None
            self.model = m.to(dev).eval()
            self.proc = ChineseCLIPProcessor.from_pretrained(self.cfg.clip_model)
            self.device = dev
        self.loaded_at = time.time()
        self._emit('loaded', seconds=round(time.time() - t0, 1))

    def _unload(self, why):
        if self.model is None:
            return
        prev_dev = self.device
        self.model = self.proc = None
        self.loaded_at = None
        self.device = None
        gc.collect()
        if not self.fake:
            try:
                import torch
                if prev_dev == 'cuda' and torch.cuda.is_available():
                    torch.cuda.empty_cache()
                elif prev_dev == 'mps' and hasattr(torch, 'mps') and hasattr(torch.mps, 'empty_cache'):
                    torch.mps.empty_cache()
            except Exception:
                pass
        self._emit('released', why=why)

    # ---------------------------------------------------------------- holders
    def hold(self, name, holder_id=None):
        with self.lock:
            hid = holder_id or uuid.uuid4().hex[:12]
            now = time.time()
            self.holders[hid] = {'name': name or '未署名', 'since': self.holders.get(hid, {}).get('since', now), 'last_use': now}
            self._load()
            self.last_use = now
            self._emit('hold', holder=hid, name=name)
            return hid

    def release(self, holder_id):
        with self.lock:
            h = self.holders.pop(holder_id, None)
            self.last_use = time.time()     # 放完后从现在开始算闲置
            self._emit('release', holder=holder_id, name=(h or {}).get('name'))
            return h is not None

    def release_all(self, why='手动立即释放'):
        with self.lock:
            self.holders.clear()
            self._unload(why)
            return True

    # ---------------------------------------------------------------- use
    def embed_text(self, text, holder_id=None):
        with self.lock:
            self._load()
            now = time.time()
            self.last_use = now
            if holder_id in self.holders:
                self.holders[holder_id]['last_use'] = now
            if self.fake:
                import hashlib
                import numpy as np
                seed = int(hashlib.md5(text.encode()).hexdigest()[:8], 16)
                v = np.random.default_rng(seed).standard_normal(768).astype('float32')
                return v / np.linalg.norm(v)
            import torch
            with torch.no_grad():
                t = self.proc(text=[text], padding=True, return_tensors='pt').to(self.device)
                e = self.model.get_text_features(**t)
                e = e if hasattr(e, 'norm') else e.pooler_output
                e = (e / e.norm(dim=-1, keepdim=True)).float().cpu().numpy()[0]
            return e

    def _idle_loop(self):
        while not self._stop.wait(5):
            with self.lock:
                if self.model is None or self.holders or not self.last_use:
                    continue
                if time.time() - self.last_use >= self.cfg.settings['idle_release_min'] * 60:
                    self._unload(f"闲置 {self.cfg.settings['idle_release_min']} 分钟自动释放（兜底）")

    def close(self):
        self._stop.set()
        self.release_all('服务退出')
