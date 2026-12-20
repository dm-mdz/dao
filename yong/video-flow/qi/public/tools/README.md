# 器层工具（路径名 `tools_root`）

本目录存放视频流出片脚本工具链（跨平台 Python 3 为主入口）；本机路径从全局根变量 `ti/qi/private/config/<电脑名>.vars.json` 与 `yong/video-flow/qi/private/config/<电脑名>.json` 读（主入口 `paths.py`，也可用环境变量 `DAO_PATHS` / `VW3_PATHS` 指定）。

| 文件 | 干什么 | 器卡 |
|---|---|---|
| `paths.py` | 读本机路径配置（跨平台主入口）；`python3 paths.py check` 做环境自检 | 见 dao-ti-03「路径只存一处」 |
| `stage_gate.py` | 出片链阶段末尾的关口（S5、S6、S7） | qi-timeline-assembly |
| `matte.py` | 主持人抠像遮罩（关键词方案 C） | qi-compositing |
| `hfz45/` | 通用跨平台出片链：`run_episode.py`（主控入口）、`_xplat.py`（跨平台路径/字体/FFmpeg/AAC 与事件通知 `send_notify()`）、`post.py`（母版转交付与 QA）、`preflight.py`（开工自检）、各步 Python 脚本与 `templates/` 混音/图形模板 | 各器卡里写 `tools_root/hfz45/<脚本>` |

- **跨平台主入口约定**：出片链核心步骤已统一收口为跨平台 Python 入口（`paths.py`、`hfz45/run_episode.py`、`hfz45/post.py`、`hfz45/preflight.py`、`hfz45/_xplat.py`），且已移除历史 0.0 门禁；若目录内仍保留个别历史 Windows 包装脚本，仅作兼容备查，不再作为主入口。
- **未纳入本目录的项**：`episode_table.py`（旧本期总表和 0.0 门禁，已退役）、`cards3.py`（旧卡片工具，由 `dao` 工具代替）、`hfz45/ec_compare.py`、`hfz45/ec_prep.py`（试验脚本，不在主线）、调试残留与 `__pycache__`。
- 服务型、脚本型引擎工具在 `engine_root`（`yong/video-flow/qi/public/engine`，不含旧会议室与旧网页版）；历史存档只读源码在 `vw3_engine_root`。
