# IndexTTS2 本地配音服务（IndexTTS2 专用可复用脚本）

> 本目录仅用于 **IndexTTS2**（Gradio 协议）本地配音部署；若使用其他本地 48 kHz 配音引擎（例如 VoxCPM 2），请在各自 `${RUNTIME_ROOT}/<engine>-local/` 目录部署，不混用本目录脚本。

每台需要运行 IndexTTS2 的电脑独立部署一套。这里只放可复用脚本；模型、虚拟环境、录音数据、令牌、日志均不进仓库，按以下步骤在本机搭建。完整搭建顺序和前置条件见 `qi/public/reference/环境搭建说明.md` 的“配音”一节。

## 部署目录结构

把本目录文件复制到本机部署目录（例：`<runtime_root>/indextts2-local`），并补齐以下目录（下文 `<venv_python>` 在 macOS/Linux 为 `trainer/.venv/bin/python`，在 Windows 为 `trainer/.venv/Scripts/python.exe`）：

| 位置 | 是什么 | 怎么来 |
|---|---|---|
| `trainer/` | IndexTTS 代码 + `.venv` | `git clone https://github.com/JarodMica/index-tts trainer`（带微调训练的分支；已验证提交 `4e62343587ec`；只配音不训练也可用官方 `index-tts/index-tts`），在 `trainer/` 内按其 README 用 `uv sync` 建环境 |
| `trainer/checkpoints/` | IndexTTS-2 底模和辅助模型 | 在部署目录跑 `<venv_python> download_models.py`（Hugging Face；国内可设 `HF_ENDPOINT=https://hf-mirror.com`） |
| `models/user_voice_v1/gpt.pth` | 微调过的声音模型（可选；不放就用底模，按参考音频克隆音色） | 从已有部署复制，或训练后跑 `<venv_python> export_best_model.py` 导出 |
| `data/recordings_v1/reference.wav` | 服务默认参考音频 | 复制频道声音绑定里的参考音频（素材库 `频道/<频道>/声音/`） |
| `manager/` | 管理端（启停服务、看状态） | 本目录的 `manager/`；首次跑 `python3 manager/setup_local.py` 生成本机 `manager-config.json` 和令牌 |

## 常用入口（跨平台 Python 主入口 + Windows 可选包装）

| 做什么 | 跨平台 Python 入口 | Windows 便利包装（可选） |
|---|---|---|
| 检查安装与冒烟 | `<venv_python> check_install.py` / `<venv_python> smoke_inference.py` | — |
| 本机前台启动服务 | `<venv_python> run_webui.py`（可加 `--host` / `--port` / `--is_fp16`） | `Start-IndexTTS2.cmd`（微调）/ `Start-Base-IndexTTS2.cmd`（底模） |
| 局域网开放服务 | `<venv_python> run_webui.py --host 0.0.0.0`（按需自行放行本网段防火墙） | `Start-LAN-IndexTTS2.cmd`；防火墙见管理员运行 `Enable-LAN-Firewall.cmd` |
| 停止服务 | 终止对应 `run_webui.py` 进程或通过管理端停止 | `Stop-IndexTTS2.cmd` |
| 管理端（工具链用它启停） | `python3 manager/indextts_manager.py`；本机配置 `paths.tts_manager` 填 `<部署目录>/manager`，`services.tts` 填服务地址 | `manager/Start-Manager.cmd` |
| 开机自启管理端（可选） | 使用当前系统的服务管理方式拉起 `manager/boot_start.py` | 管理员运行 `manager/Register-Boot-IndexTTS.ps1` |

## 本机按需配置项

- `ffmpeg` 不在 `PATH` 里：设环境变量 `INDEXTTS_FFMPEG_DIR`。
- 允许局域网其他设备访问管理端：生成配置前设 `INDEXTTS_HOST`（本机局域网 IP）和 `INDEXTTS_ALLOW`（允许的网段）；Windows 上若网卡名不是 WLAN，可给可选包装 `Enable-Manager-LAN.ps1` 传 `-InterfaceAlias`。
- 显存：IndexTTS2 用半精度（`--is_fp16`），8 GB 显卡可运行；6 GB 及以下未实测，建议先用 `<venv_python> smoke_inference.py` 验证。

## 来源

2026-10-28 从本机部署目录 `<runtime_root>/indextts2-local`（2026-09 搭建）收进本仓库，去掉写死的本机地址、账号和 ffmpeg 路径；未收录各期一次性生成/修补脚本，以及日志、报告、令牌、局域网客户端包。
