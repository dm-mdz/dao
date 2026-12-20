"""hfz45 跨平台共用辅助（Windows / macOS / Linux）：路径拼接、别名本地化、字体查找与明确报错、ffmpeg/AAC 解析与事件通知。"""
import datetime
import os
import platform
import shutil
import sys
import urllib.parse
from pathlib import Path
from typing import Optional

_TOOLS_DIR = str(Path(__file__).resolve().parent.parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from paths import P as VP, local as VL, url as VU  # noqa: E402


def norm_root(path_str: str) -> str:
    """去掉末尾 / 或 \\，保持跨平台目录根。"""
    return str(path_str).rstrip('\\/')


def pjoin(root: str, *parts: str) -> str:
    """跨平台路径拼接，自动拆分 part 中可能混入的 / 或 \\。"""
    segs = []
    for p in parts:
        segs.extend(s for s in str(p).replace('\\', '/').split('/') if s)
    return os.path.join(norm_root(root), *segs) if segs else norm_root(root)


def to_local(path_str: str) -> str:
    """将共享盘别名（按本机 aliases 映射）转换为本机路径并按当前系统分隔符规范化。"""
    if not path_str:
        return path_str
    return os.path.normpath(VL(path_str))


def file_url(path_str: str) -> str:
    """生成 FCPXML <pathurl>（兼容 Windows 盘符路径与 POSIX 绝对路径，无多余双斜杠）。"""
    p = str(path_str).replace('\\', '/')
    return 'file://localhost/' + urllib.parse.quote(p.lstrip('/'))


def ffmpeg_bin(name: str = 'ffmpeg') -> str:
    """解析 ffmpeg / ffprobe 可执行文件：优先本机配置 ffmpeg_dir，其次 PATH。"""
    exe = f'{name}.exe' if os.name == 'nt' else name
    try:
        cand = Path(VP('ffmpeg_dir')) / exe
        if cand.exists():
            return str(cand)
    except SystemExit:
        pass
    found = shutil.which(exe) or shutil.which(name)
    return found or name


def aac_codec(system: Optional[str] = None) -> str:
    """选择 AAC 音频编码器：macOS 用原生 AudioToolbox（aac_at，防帧 0 瞬态削波），其余用 aac。"""
    sys_name = platform.system() if system is None else system
    return 'aac_at' if sys_name == 'Darwin' else 'aac'


_FONT_CANDIDATES = {
    'sub': (
        '字幕字体（Noto Sans SC Bold）',
        [
            'Noto Sans SC Bold (TrueType).otf',
            'NotoSansSC-Bold.otf',
            'NotoSansSC-Bold.ttf',
            'NotoSansCJKsc-Bold.otf',
        ],
    ),
    'kw': (
        '关键词字体（华文中宋 STZHONGS）',
        [
            'STZHONGS.TTF',
            'STZHONGS.ttf',
            'STZhongsong.ttf',
            'STZhongsong.TTF',
        ],
    ),
    'ui': (
        '正文/标注字体（微软雅黑 msyh）',
        [
            'msyh.ttc',
            'msyh.ttf',
            'MSYH.TTC',
            'msyhl.ttc',
        ],
    ),
}

_FALLBACK_UI_FONTS = [
    '/System/Library/Fonts/PingFang.ttc',
    '/System/Library/Fonts/STHeiti Medium.ttc',
    '/System/Library/Fonts/Hiragino Sans GB.ttc',
    '/Library/Fonts/Arial Unicode.ttf',
    '/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc',
]


def find_font(kind: str, *, fallback_ok: bool = False) -> str:
    """在 fonts_dir 中查找目标字体；正式成片字体缺失时明确报错退出，不静默换字体。"""
    label, names = _FONT_CANDIDATES[kind]
    fdir = Path(VP('fonts_dir'))
    for nm in names:
        cand = fdir / nm
        if cand.exists():
            return str(cand)
    # 大小写不敏感扫描一次 fonts_dir（兼容不同 OS 拷贝后的文件名大小写差异）
    if fdir.exists():
        wanted = {nm.lower() for nm in names}
        for entry in fdir.iterdir():
            if entry.name.lower() in wanted:
                return str(entry)
    if fallback_ok:
        for fb in _FALLBACK_UI_FONTS:
            if os.path.exists(fb):
                print(
                    f'[font] 提示：{fdir} 缺少 {label}（期望 {" / ".join(names[:2])}），'
                    f'调试拼图临时改用系统字体 {fb}',
                    file=sys.stderr,
                    flush=True,
                )
                return fb
    raise SystemExit(
        f'[font] 缺少必备字体：{label}。请在 fonts_dir（{fdir}）中安装以下任一文件：'
        f'{", ".join(names)}（可从系统字体目录拷贝）'
    )


def load_font(kind: str, size: int, *, fallback_ok: bool = False):
    from PIL import ImageFont
    return ImageFont.truetype(find_font(kind, fallback_ok=fallback_ok), size)


def send_notify(title: str, msg: str, level: str = 'info') -> None:
    """跨平台通知：写 notify_dir/events.txt；Windows/macOS 尽最大努力发桌面提示但不阻断主流程。"""
    try:
        nd = Path(VP('notify_dir'))
        nd.mkdir(parents=True, exist_ok=True)
        ts = datetime.datetime.now().strftime('%Y-%m-%d %H:%M:%S')
        with (nd / 'events.txt').open('a', encoding='utf-8') as f:
            f.write(f'{ts}\t{level}\t{title}\t{msg}\n')
    except Exception:
        pass
    if platform.system() == 'Darwin':
        # 仅记录到 events.txt，避免后台脚本弹系统通知打扰或触发额外权限弹窗
        return


def default_column_key() -> str:
    """Resolve active column key: DAO_COLUMN_KEY env > first key in config column_assets > 'example-column'."""
    env_k = os.environ.get('DAO_COLUMN_KEY', '').strip()
    if env_k:
        return env_k
    try:
        from paths import load as _load_cfg
        ca = ((_load_cfg().get('paths') or {}).get('column_assets') or {}).get('值', {})
        if isinstance(ca, dict):
            for k in ca.keys():
                if not str(k).startswith('_'):
                    return str(k)
    except SystemExit:
        pass
    return 'example-column'


def style_lut_dir() -> str:
    """Resolve channel style LUT subdir under lut_dir:
    DAO_STYLE_LUT_DIR env > optional config vars.STYLE_LUT_DIR / paths.style_lut_dir > 'default'."""
    env_d = os.environ.get('DAO_STYLE_LUT_DIR', '').strip()
    if env_d:
        return env_d
    try:
        from paths import load as _load_cfg
        cfg = _load_cfg()
        var_d = str((cfg.get('vars') or {}).get('STYLE_LUT_DIR', '') or '').strip()
        if var_d and not var_d.startswith('<'):
            return var_d
        path_d = str(((cfg.get('paths') or {}).get('style_lut_dir') or {}).get('值', '') or '').strip()
        if path_d and not path_d.startswith('<'):
            return path_d
    except SystemExit:
        pass
    return 'default'


def style_lut_rel(filename: str = 'look_v2.cube') -> str:
    """Resolve channel style LUT relative path: DAO_STYLE_LUT env > '<style_lut_dir>/<filename>'."""
    env_p = os.environ.get('DAO_STYLE_LUT', '').strip()
    if env_p:
        return env_p
    return f'{style_lut_dir()}/{filename}'
