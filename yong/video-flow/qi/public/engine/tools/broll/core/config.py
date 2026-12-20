"""机器配置与用户设置。

机器配置（路径、端口、证书）来自 dao 的 qi/private/config/<机器>.json 里的 "broll" 段，没有就用默认推导；
用户设置（闲置释放分钟、缓存上限、让路程序等）存在库目录 settings.json，界面上改，改完即时生效。"""
import importlib.util
import json
import os
import socket
import threading
from pathlib import Path


def _load_dao_paths():
    for p in Path(__file__).resolve().parents:
        mod_path = p / 'ti' / 'qi' / 'public' / 'dao_paths.py'
        if mod_path.is_file():
            spec = importlib.util.spec_from_file_location('_dao_paths_broll', mod_path)
            if spec and spec.loader:
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                return mod
    return None


def _read_machine_json(path: Path):
    mod = _load_dao_paths()
    if mod is not None:
        cfg, _ = mod.load_config(path)
        return cfg
    return json.loads(path.read_text(encoding='utf-8-sig'))

def _find_repo():
    for p in Path(__file__).resolve().parents:            # qi/public/engine/tools/broll/core → 仓库根
        if (p / 'qi').is_dir() and (p / 'dao').is_dir():
            return p
    return Path(__file__).resolve().parents[1]


REPO = _find_repo()
DEFAULT_SETTINGS = {
    'idle_release_min': 10,          # 兜底：没人持有、闲置多久自动释放检索显存
    'cache_limit_gb': 120,           # 建库下载缓存上限
    'preview_cache_gb': 10,          # 预览片段缓存上限（超出先删最久没看的）
    'batch_gb': 40, 'batch_n': 25,
    'dl_limit_mbps': 0,              # 网盘下载总限速（Mbps，和宽带“多少兆”同单位）；0 = 不限速。改了立即生效
    'dl_conns': 3,                   # 每个文件同时开几条连接（原来固定 8 条，会把局域网带宽抢光）
    'yield_apps': [                  # 这些程序开着时，当前这集做完后暂停建库（给显卡让路）
        {'exe': 'Resolve.exe', 'name': 'DaVinci Resolve', 'on': True},
        {'exe': 'AfterFX.exe', 'name': 'After Effects', 'on': True},
        {'exe': 'Adobe Premiere Pro.exe', 'name': 'Premiere Pro', 'on': True},
        {'exe': 'JianyingPro.exe', 'name': '剪映', 'on': False},
        {'exe': 'python.exe:indextts', 'name': 'IndexTTS 配音', 'on': True},
    ],
    'lan': True,
}


def machine_config():
    explicit = os.environ.get('BROLL_CONFIG') or os.environ.get('DAO_PATHS')
    host = (os.environ.get('COMPUTERNAME') or socket.gethostname()).strip().upper()
    cands = [Path(explicit)] if explicit else []
    cands.append(REPO / 'qi' / 'private' / 'config' / f'{host}.json')
    for p in cands:
        if p and p.exists():
            return _read_machine_json(p), p
    return {}, None


class Config:
    def __init__(self, overrides=None):
        raw, self.source = machine_config()
        b = dict(raw.get('broll', {}))
        b.update(overrides or {})
        nd = raw.get('netdisk', {})
        runtime = Path(b.get('runtime_root') or Path(nd.get('data_dir', 'runtime/netdisk')).parent)
        self.runtime = runtime
        self.lib = Path(b.get('library_dir') or runtime / 'broll_lib')
        self.cache = Path(b.get('cache_dir') or runtime.parent / 'broll_cache')
        self.scripts = Path(b.get('scripts_dir') or Path(__file__).resolve().parents[1] / 'pipeline')
        self.python = b.get('python') or nd.get('python') or 'python'
        self.netdisk_data = Path(nd.get('data_dir') or runtime / 'netdisk')
        self.netdisk_tool = Path(b.get('netdisk_tool') or REPO / 'qi' / 'public' / 'engine' / 'tools' / 'netdisk' / 'netdisk.py')
        ff = b.get('ffmpeg_directory') or raw.get('workbench', {}).get('ffmpeg_directory')
        self.ffmpeg = str(Path(ff) / ('ffmpeg.exe' if os.name == 'nt' else 'ffmpeg')) if ff else 'ffmpeg'
        self.port = int(b.get('port', 43210))
        self.host = b.get('host', '0.0.0.0')
        tls = b.get('tls') or {}
        wb = raw.get('workbench', {}).get('runtime_root')
        if not tls and wb:
            d = Path(wb) / 'app' / 'lan-tls'
            if (d / 'server.pem').exists():
                tls = {'cert': str(d / 'server.pem'), 'key': str(d / 'server-key.pem')}
        self.tls = tls
        self.lan_ip = b.get('lan_ip', '')
        self.clip_model = b.get('clip_model', 'OFA-Sys/chinese-clip-vit-large-patch14')
        self.clip_dtype = b.get('clip_dtype', 'fp16')   # fp16 / fp32；GTX 16 系显卡若半精度算出 NaN 就用 fp32
        self.hf_home = b.get('hf_home') or str(runtime / 'gpu-tools' / 'models' / 'hf')
        self.settings_path = self.lib / 'settings.json'
        self._lock = threading.Lock()
        self.settings = self._load_settings()

    def _load_settings(self):
        s = json.loads(json.dumps(DEFAULT_SETTINGS))
        try:
            s.update(json.loads(self.settings_path.read_text(encoding='utf-8')))
        except (OSError, ValueError):
            pass
        return s

    def update_settings(self, patch):
        allowed = set(DEFAULT_SETTINGS)
        bad = set(patch) - allowed
        if bad:
            raise ValueError('未知设置项：' + '、'.join(sorted(bad)))
        if 'idle_release_min' in patch:
            v = float(patch['idle_release_min'])
            if not 1 <= v <= 240:
                raise ValueError('闲置释放时间要在 1–240 分钟之间')
        if 'cache_limit_gb' in patch and not 20 <= float(patch['cache_limit_gb']) <= 2000:
            raise ValueError('缓存上限要在 20–2000 GB 之间')
        if 'dl_limit_mbps' in patch and not 0 <= float(patch['dl_limit_mbps']) <= 10000:
            raise ValueError('下载限速要在 0–10000 Mbps 之间（0 = 不限速）')
        if 'dl_conns' in patch:
            if not 1 <= int(patch['dl_conns']) <= 16: raise ValueError('连接数要在 1–16 之间')
            patch = dict(patch, dl_conns=int(patch['dl_conns']))
        if 'preview_cache_gb' in patch and not 1 <= float(patch['preview_cache_gb']) <= 200:
            raise ValueError('预览缓存上限要在 1–200 GB 之间')
        with self._lock:
            self.settings.update(patch)
            self.settings_path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.settings_path.with_suffix('.tmp')
            tmp.write_text(json.dumps(self.settings, ensure_ascii=False, indent=1), encoding='utf-8')
            os.replace(tmp, self.settings_path)
        return self.settings

    def public(self):
        return {'library': str(self.lib), 'cache': str(self.cache), 'port': self.port, 'https': bool(self.tls),
                'lan_ip': self.lan_ip, 'config_file': str(self.source) if self.source else None, 'settings': self.settings}
