"""dao-v5 路径读取（视频流）：卡片和工具只认路径名，实际值由全局唯一根变量正本 + 本机配置展开。

单一根变量正本：`ti/qi/private/config/<电脑名>.vars.json`（可用环境变量 `DAO_VARS_FILE` 指定）。
本机业务流配置：`qi/private/config/<电脑名>.json`（可用环境变量 `DAO_PATHS` 或兼容的 `VW3_PATHS` 指定）。
变量展开优先级：`环境变量 DAO_VAR_<NAME>` > `流配置顶层 vars` > `ti/qi/private/config/<电脑名>.vars.json`。

用法（命令行）：
  python paths.py vars                 列出当前生效的全部全局/局部根变量
  python paths.py list                 列出所有路径名和展开后的本机值
  python paths.py get projects_root <channel>
  python paths.py check                按样例里的“必备/可选”检查本机：必备缺了报错（退出码 1），可选缺了只告警
  python paths.py spellings <video_root>   列出同一位置的所有写法（查引用时用）
  python paths.py service cutbuddy_review  读服务（端口、地址）
用法（脚本里）：
  from paths import get, P, url, local, spellings, vars_map
找不到配置、路径名或未定义变量时直接报错停下，不猜、不自动新建（dao-ti-03）。
"""
from __future__ import annotations

import importlib.util
import json
import os
import re
import socket
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent                 # qi/public/tools
QI = HERE.parent.parent                                # qi
MACHINE = (os.environ.get("COMPUTERNAME") or socket.gethostname()).strip().upper()
CONFIG = Path(
    os.environ.get("DAO_PATHS")
    or os.environ.get("VW3_PATHS")
    or (QI / "private" / "config" / f"{MACHINE}.json")
)


def _find_repo_root() -> Path | None:
    for p in (HERE, *HERE.parents):
        if (p / "ti").is_dir() or (p / "yong").is_dir():
            return p
    return None


def _load_dao_paths_module():
    root = _find_repo_root()
    if root is None:
        return None
    mod_path = root / "ti" / "qi" / "public" / "dao_paths.py"
    if not mod_path.is_file():
        return None
    spec = importlib.util.spec_from_file_location("_dao_paths_core", mod_path)
    if spec is None or spec.loader is None:
        return None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


_CORE = _load_dao_paths_module()
_VAR_RE = re.compile(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\}")


def _load_global_vars(repo_root: Path | None, machine: str) -> dict[str, str]:
    """读取全局唯一根变量正本 ti/qi/private/config/<MACHINE>.vars.json（支持 DAO_VARS_FILE 覆盖）。"""
    env_vars_file = os.environ.get("DAO_VARS_FILE")
    if env_vars_file:
        vars_path = Path(env_vars_file)
        if not vars_path.is_file():
            raise FileNotFoundError(f"[paths] 指定的全局根变量文件不存在：{vars_path}")
    elif repo_root is not None:
        vars_path = repo_root / "ti" / "qi" / "private" / "config" / f"{machine}.vars.json"
        if not vars_path.is_file():
            return {}
    else:
        return {}

    data = json.loads(vars_path.read_text(encoding="utf-8-sig"))
    src = data.get("vars") if isinstance(data, dict) and isinstance(data.get("vars"), dict) else data
    out: dict[str, str] = {}
    if isinstance(src, dict):
        for k, v in src.items():
            if isinstance(k, str) and not k.startswith("_"):
                out[k] = str(v)
    return out


def _resolve_vars_map(raw_vars: dict[str, str]) -> dict[str, str]:
    def resolve_one(name: str, stack: tuple[str, ...]) -> str:
        if name not in raw_vars:
            raise ValueError(f"[paths] 未定义的路径根变量：${{{name}}}")
        if name in stack:
            raise ValueError(f"[paths] 路径变量循环引用：{' -> '.join([*stack, name])}")
        if len(stack) >= 8:
            raise ValueError(f"[paths] 路径变量展开超过 8 层：{' -> '.join([*stack, name])}")
        return _VAR_RE.sub(lambda m: resolve_one(m.group(1), (*stack, name)), raw_vars[name])

    return {k: resolve_one(k, ()) for k in raw_vars}


def _fallback_expand(raw_cfg: dict) -> tuple[dict, dict[str, str]]:
    """内建展开（先读 ti/qi/private/config/<MACHINE>.vars.json，再叠加流配置 vars 与 DAO_VAR_*；跳过 _ 注释键）。"""
    raw_vars = _load_global_vars(_find_repo_root(), MACHINE)
    if isinstance(raw_cfg.get("vars"), dict):
        for k, v in raw_cfg["vars"].items():
            if isinstance(k, str) and not k.startswith("_"):
                raw_vars[k] = str(v)
    for k, v in os.environ.items():
        if k.startswith("DAO_VAR_") and len(k) > 8:
            raw_vars[k[8:]] = v

    resolved = _resolve_vars_map(raw_vars)

    def expand_val(obj):
        if isinstance(obj, str):
            cur = obj
            for _ in range(8):
                if "${" not in cur:
                    return cur
                cur = _VAR_RE.sub(
                    lambda m: resolved[m.group(1)]
                    if m.group(1) in resolved
                    else (_ for _ in ()).throw(ValueError(f"[paths] 未定义的路径根变量：${{{m.group(1)}}}")),
                    cur,
                )
            if _VAR_RE.search(cur):
                raise ValueError(f"[paths] 路径模板展开超过 8 层：{cur}")
            return cur
        if isinstance(obj, list):
            return [expand_val(x) for x in obj]
        if isinstance(obj, dict):
            out = {}
            for k, v in obj.items():
                if isinstance(k, str) and k.startswith("_"):
                    out[k] = v
                    continue
                nk = expand_val(k) if isinstance(k, str) and "${" in k else k
                out[nk] = expand_val(v)
            return out
        return obj

    return expand_val(raw_cfg), resolved


def _load_with_vars():
    if not CONFIG.exists():
        sys.exit(
            f"[paths] 找不到本机配置 {CONFIG}：复制 qi/public/config/machine.example.json 到这个位置，"
            "并在 ti/qi/private/config/<电脑名>.vars.json 填好全局根变量"
        )
    try:
        if _CORE is not None:
            return _CORE.load_config(CONFIG, repo_root=_find_repo_root(), machine=MACHINE)
        raw = json.loads(CONFIG.read_text(encoding="utf-8-sig"))
        return _fallback_expand(raw)
    except Exception as exc:
        sys.exit(str(exc))


def load():
    cfg, _ = _load_with_vars()
    return cfg


def vars_map() -> dict[str, str]:
    if CONFIG.exists():
        _, vs = _load_with_vars()
        return vs
    if _CORE is not None:
        return _CORE.build_vars(repo_root=_find_repo_root(), machine=MACHINE)
    try:
        raw_vars = _load_global_vars(_find_repo_root(), MACHINE)
        for k, v in os.environ.items():
            if k.startswith("DAO_VAR_") and len(k) > 8:
                raw_vars[k[8:]] = v
        return _resolve_vars_map(raw_vars)
    except Exception as exc:
        sys.exit(str(exc))


def get(key, sub=None):
    cfg = load()
    if key not in cfg.get("paths", {}):
        sys.exit(f"[paths] 路径名 {key} 不在配置里")
    v = cfg["paths"][key]["值"]
    if isinstance(v, dict):
        if sub is None:
            sys.exit(f"[paths] {key} 按 {list(v)} 分，要指定一个")
        if sub not in v:
            sys.exit(f"[paths] {key} 没有 {sub}；可选 {list(v)}")
        v = v[sub]
    return Path(v)


def P(key, sub=None):
    """脚本里最常用：返回字符串路径。"""
    return str(get(key, sub))


def url(key, lan=False):
    """服务地址。默认取本机配置里写的“地址”（旧写法“本机”也认）：每台电脑用自己配的服务，不自动去连别的电脑。
    lan=True 取“局域网”一栏：本机服务给别的设备打开用的地址（例如发给用户的审片链接）。"""
    s = service(key)
    if lan:
        v = s.get("局域网")
        if not v or str(v).startswith("<"):
            sys.exit(f"[paths] 服务 {key} 没写“局域网”地址：这台电脑的这个服务不对外，或还没填")
        return v
    v = s.get("地址") or s.get("本机")
    if not v or str(v).startswith("<"):
        sys.exit(f"[paths] 本机没配服务 {key} 的地址：本机跑这个服务就在本机配置 services.{key}.地址 填上；要用别的电脑上的服务，也明写在这一栏（不会自动去连别的电脑）")
    return v


def local(p):
    """把共享盘写法换成本机最快的写法（按 aliases 映射，如 <shared_root>/ → <local_root>/）；别的设备原样返回。"""
    s = str(p).replace("\\", "/")
    for a, b in load().get("aliases", {}).items():
        if not a.startswith("_") and s.lower().startswith(a.lower()):
            return b + s[len(a):]
    return s


def service(key):
    sv = load().get("services", {})
    if key not in sv:
        sys.exit(f"[paths] 服务名 {key} 不在配置里；可选 {[k for k in sv if not k.startswith('_')]}")
    return sv[key]


def spellings(p):
    """同一位置的所有写法，例如 <shared_root>/x 和 <local_root>/x。"""
    p = p.replace("\\", "/")
    out = {p}
    for a, b in load().get("aliases", {}).items():
        if a.startswith("_"):
            continue
        a, b = a.rstrip("/") + "/", b.rstrip("/") + "/"
        out |= {s.rstrip("/") + "/" for s in list(out) if s.lower().rstrip("/") + "/" in (a.lower(), b.lower())}
        for s in list(out):
            if s.lower().startswith(a.lower()):
                out.add(b + s[len(a):])
            if s.lower().startswith(b.lower()):
                out.add(a + s[len(b):])
    return sorted(out | {s.replace("/", "\\") for s in out})


EXAMPLE = QI / "public" / "config" / "machine.example.json"


def meta():
    """每个路径名是否必备、用于什么：只写在样例里（一处），各台配置只放值。"""
    try:
        return json.loads(EXAMPLE.read_text(encoding="utf-8-sig")).get("paths", {})
    except (OSError, ValueError):
        return {}


def check():
    """必备缺了报错，可选缺了告警。返回退出码：有必备缺失为 1，否则 0。"""
    cfg, m = load(), meta()
    have = cfg.get("paths", {})
    bad = warn = 0
    for k in list(m) + [k for k in have if k not in m]:
        e = have.get(k); need = bool(m.get(k, {}).get("必备")); use = m.get(k, {}).get("用于", "")
        vals = [] if e is None else (list(e["值"].items()) if isinstance(e["值"], dict) else [(None, e["值"])])
        if not vals:
            vals = [(None, None)]
        for sub, v in vals:
            name = k + (f".{sub}" if sub else "")
            ok = bool(v) and not str(v).startswith("<") and Path(v).exists()
            if ok:
                print(f"OK    {name:28} {v}")
            elif need:
                bad += 1; print(f"缺    {name:28} {v or '（配置里没有）'}  ← 必备：{use}")
            else:
                warn += 1; print(f"告警  {name:28} {v or '（配置里没有）'}  ← 可选，缺了影响：{use}")
    print(f"必备缺 {bad} 项，可选缺 {warn} 项" + ("：先补必备的" if bad else "：可以按 dao 走流程，可选缺的那些环节换做法或以后再搭"))
    return 1 if bad else 0


def _items(cfg):
    for k, e in cfg["paths"].items():
        v = e["值"]
        if isinstance(v, dict):
            for s, x in v.items():
                yield f"{k}.{s}", e["名"], x
        else:
            yield k, e["名"], v


if __name__ == "__main__":
    a = sys.argv[1:] or ["list"]
    if a[0] == "vars":
        vs = vars_map()
        for k in sorted(vs):
            print(f"{k:18} {vs[k]}")
    elif a[0] == "list":
        for k, n, v in _items(load()):
            print(f"{k:28} {n:10} {v}")
    elif a[0] == "get":
        print(get(a[1], a[2] if len(a) > 2 else None))
    elif a[0] == "check":
        sys.exit(check())
    elif a[0] == "service":
        print(service(a[1]))
    elif a[0] == "spellings":
        print("\n".join(spellings(a[1])))
    else:
        sys.exit(__doc__)
