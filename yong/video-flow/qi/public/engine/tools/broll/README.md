# broll：B-roll 镜头库（服务 + 桌面端 + 网页 + AI 接口）

把纪录片、图库视频切成镜头，按中文画面描述检索，取用到本期工程。2026-10-24 起由桌面端统一管理（用户要求：桌面端不用手动开服务，网页服务保留）。

| 目录 | 是什么 |
|---|---|
| `core/` | 后台服务 broll-core（Python）：检索、检索显存持有/释放、建库任务、资源监控、局域网 https 网页、本机 http（桌面端用）、SSE 推送；`mcp_server.py` 是 AI 接口 |
| `pipeline/worker.py` | 建库工作进程：模型只加载一次，逐集 解码→切镜头→画面特征→缩略图→字幕识别→台标→写库，每道工序报事件（泳道图） |
| `web/` | 界面（Svelte + Vite）：检索、建库任务（泳道图）、素材来源、入库检查、显卡与资源。桌面端和局域网网页用同一套 |
| `desktop/` | 桌面外壳（Tauri 2）：托盘常驻，启动时拉起服务，关窗口收到托盘，退出时先让服务体面收尾 |
| `tests/` | 合成数据测试（不需要显卡）：`python3 -m unittest tests.test_core tests.test_jobs tests.test_mcp tests.test_download` |

## 跑起来

- 桌面端：安装当前平台的桌面构建产物后启动（如 Windows 下的 `desktop/src-tauri/target/release/bundle/nsis/` 安装包，或 macOS/Linux 对应包）。首次运行在系统应用配置目录生成 `desktop.json`（代码目录、Python、本机端口均从机器配置 `broll.port` / `services.broll_api` 自动推导）。
- 只开服务：`python3 -X utf8 -m core.server --local-port <broll_local_port>`（在本目录下，用带 torch 的环境；端口读本机配置 `services.broll_api`）。局域网网页 `https://<本机IP>:<broll_lan_port>/`（证书沿用本机配置 `workbench.runtime_root` 下的 `lan-tls`）。
- AI 接口：`python3 -m core.mcp_server --base <broll_api>`（stdio MCP，地址读本机配置 `services.broll_api`）。

## 显存规则（用户 2026-10-24 定）

- AI 进入选镜等重度使用阶段先 `broll_hold`，常驻；阶段结束 `broll_release`。
- 没人持有时，闲置超过设置的分钟数自动释放——只是兜底（如上下文压缩后忘了放），分钟数界面可调，另有“立即释放”。
- 建库：设置里勾选的程序（达芬奇、AE、PR、配音……）一打开，当前这集做完后暂停并退出工作进程还显存；程序关了自动续跑。

## 建库

- 来源：百度网盘分类（按网盘索引，边下边建，缓存上限可调，确认入库后删缓存）或本地文件夹（原片不动、永不删除）。
- 下载限速（2026-10-29）：“建库任务”页显示下载速度，可调总限速（Mbps，0 = 不限，立即生效）和每个文件连接数（默认 3）。不限速会占满宽带、全家网络变卡。暂停时下载几秒内停，已下分段保留续传。下载用仓库里的 `tools/netdisk/netdisk.py`。
- 改了 `web/` 界面要重编桌面端（界面编进桌面二进制）：`cd desktop`，设 `CARGO_TARGET_DIR` 后执行 `tauri build --no-bundle`，产物替换本机 `runtime/apps/broll-desktop/` 下的可执行文件。局域网网页直接用 `web/dist`，不用重编。
- 做法与 2026-10-23 的 broll_index.py 相同（用户：原方法不提速）。
- 入库检查：库里有记录、镜头数与向量对得上、缩略图齐、镜头覆盖时长 ≥ 90%、镜头密度 1–60 个/分钟；不合格的不删缓存，进“入库检查”页，可重试或写理由忽略。

## 机器配置

机器相关路径都来自 `qi/private/config/<机器>.json`（`netdisk.python`、`netdisk.data_dir`、`workbench.ffmpeg_directory`、`workbench.runtime_root` 的 lan-tls），可在其中加 `"broll": {...}` 覆盖（`library_dir`、`cache_dir`、`port`、`tls`、`lan_ip`、`clip_model`）。代码里不写死盘符与端口。
