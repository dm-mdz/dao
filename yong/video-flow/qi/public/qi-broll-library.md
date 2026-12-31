---
id: qi-broll-library
layer: 器
mode: 固定
title: B-roll 镜头库：把纪录片和图库视频切成镜头、按画面语义检索、拼候选图给 AI 看图挑
parent: [shu-material-selection]
uses: [qi-netdisk, qi-source-conform]
roles: [画面]
use_when: 按画面需求找 B-roll，或要把新下载的纪录片、图库素材收进可检索的镜头库时
not_when: 主持人 A-roll（用栏目 A-roll 动作库）；梗、音效、音乐（用 qi-asset-library）
problem_types: ["选镜", "古今混用", "原片带字", "镜头过暗", "同一故事人物不一致", "显存占用"]
preconditions:
  - 镜头库服务 broll-core 已起（端口 services.broll_api），broll_db 可读
  - 要用的片子已入库（未入库先建库），带 torch 的 gpu_python 环境可用
  - 编导已写好 production/画面需求_v1.json
lifecycle: 在用
version: 5
derived_from: qi-broll-library v4；v5 补同系列跨期 B-roll 去重黑名单（归档清热区前落盘 used_broll_history_<系列>.json）
---
# qi-broll-library 镜头库

## 原则

避免无理由重复（含同系列跨期撞镜：归档删热区前先累积落盘跨期去重黑名单，下期选镜主动排重），有意回切必写理由；原片带字、过暗、古今与人物组在选镜时即查，不留成片；同一故事找不到一致镜头记缺口不硬凑；选镜前 `broll_hold`、结束必 `broll_release`。

## 执行清单

1. 选镜前 `broll_hold`，阶段结束（配音前必做）`broll_release`
2. 跑 `cands.py` 按段出候选拼图
3. 逐张看图挑镜写 `picks<期>.json`，每槽一句备注
4. 古今交界用 `@旁白短语` 钉镜；有意回切以 `回切：理由` 开头
5. 选镜时查原片带字、过暗、古今与人物组
6. 跑 `pickext.py` 补备选，再跑 `videos.py` 出路径表
7. 镜头库新入库重出候选后先 `pickremap.py` 对回再 `pickext.py`；同系列选镜读 `used_broll_history_<系列>.json` 排除近期已用镜，归档删热区前从当期选镜/EDL 累积回写黑名单

## AI 做不到的

要求只有“高级/有趣”等宽泛词时具体方向由用户确认；意图不明问知情人；整体观感以用户看样片为准。

## 做法

### 一、工具与服务位置

| 工具 | 入口 | 什么时候选 |
| --- | --- | --- |
| `broll-core` + 桌面端（中文 CLIP + 镜头切分 + 字幕/台标检测；AI 走 MCP） | 自建（默认） | 常规选镜与建库 |
| 每 4 秒抽帧索引图 | 文件 + 看图 | 仅一两部未入库片 |
| 网盘 `find`（`qi-netdisk`） | 自建 | 按片名/集号定位 |

- 代码 `engine_root/tools/broll/`（`core/`、`pipeline/worker.py`、`web/`、`desktop/`），桌面端 `runtime_root/apps/broll-desktop`，数据 `broll_db`（`broll.sqlite`/`emb/`/`thumbs/`/`settings.json`/`jobs.json`），端口 `services.broll_api`；均从本机配置读（古代/现代系列名在 `cands.py`）。
- 仅开服务：`python -X utf8 -m core.server --local-port <broll_api>`；AI MCP：`python -m core.mcp_server --base http://127.0.0.1:<broll_api>`。
- **显存与下载限速**：重度选镜前 `broll_hold`、结束 `broll_release`（闲置超时自动释放，配音前必 release 见 `qi-voice`）；建库遇勾选的让路程序（达芬奇/AE/PR/配音）做完当前集暂停退出还显存、关后自动续跑（`0 MB` 僵尸进程不算阻塞）。网盘下载在 `settings.json` 控 `dl_limit_mbps`（建议留三成带宽）与 `dl_conns`（默认 3），调用 `cfg.netdisk_tool`。
- **建库**：NVDEC 解码 → TransNetV2（阈值 `0.3`，遮字幕/台标行、黑场检测）→ 每 `0.5 s` 算中文 CLIP（相邻 `<0.80` 补切）→ 底部 OCR 与台标检测（CPU OCR 一集约 `160 s`）。入库门禁：镜头数与向量对齐、缩略图齐、覆盖时长 `≥90%`、密度 `1–60 个/分钟`。

### 二、选镜标准命令链

1. 读 `production/画面需求_v1.json`：`{段: [{kind: "broll"|"modern", q: [检索词…]}, …]}`。
2. 拼候选图（`NCAND` 默认 `8`，最短 `1.5 s`；`MODERN` 含授权现代实拍图库、Pexels）：
```bash
gpu_python tools_root/hfz45/cands.py <工程> <工程>/review/cands [段…]
```
   输出 `<段>.jpg`（编号/时长/类型/带字/片名）与 `cands.json`。
3. AI 逐张看图写 `production/picks<期>.json`（`{段: [["R0/3", "备注"], …]}`，跨段借镜 `"P13:R1/1"`），再补备选：
```bash
python tools_root/hfz45/pickext.py <工程> picks<期>.json
```
   - 保留 AI 挑在前（原稿另存 `*_AI挑.json`），后端补同段其余候选，剔台标、私有频道/栏目包指定的年代禁忌镜头及古今不符；本地“现代实拍图库”不按台标剔（固定机位误报高），仅补本期自己 `source` 下原片（防跨期重镜）。
   - **重复、回切与跨期去重黑名单**：`edl.py` 自动取镜不重复；有意回切须备注以 `回切：<理由>` 开头（仅写“回切”无理由报错停下），放行一次并记入剪辑表。**跨期去重**：同系列连续制作时，每期冷热归档删热区前须从当期选镜/EDL 抽取已用源片 ID/MD5 累积落盘 `${LOCAL_WORK_ROOT}/active/used_broll_history_<系列>.json`，下期选镜主动读取排除近期已用镜头，防止连续撞镜。
   - **钉在句子上（`@旁白短语`）**：古今混段至少在交界句钉一条（短语与逐字稿一致、无标点，如 `["R4/3", "举棍（逆光）@这个廷理抄起"]`），短于空位 `15%+` 时按自身长度落句；未钉空位按推断年代取镜，无同年代才打 `ERA 放宽`；已用未写回切打 `ANCHOR 重复`，落图形/主持段打 `ANCHOR 没用上`。
4. 出路径表与查单条：
```bash
gpu_python tools_root/hfz45/videos.py <工程>/review/videos.json
python tools_root/hfz45/dbq.py <md5 前缀>
```
5. 新入库重跑 `cands.py` 后对回旧选镜（防 `R行/列` 错位）：
```bash
python tools_root/hfz45/pickremap.py <工程> picks<期>.json <旧 cands.json> [新增选镜.json] [基底选镜.json]
```
   按 `md5 + 镜头号` 对回；新增写法 `["@标题开头|镜头号", "备注"]`，键 `P07` 插最前、`P07+` 接原挑后补位；完后再跑 `pickext.py`。后续进 `qi-timeline-assembly` 与 `qi-source-conform`。

### 三、现代实拍补素材

1. **授权商用图库**：仅下载账号授权的横屏高清免费/合规档位，禁点未授权付费项、不下竖屏（具体图库名与个人会员限额见私有频道包）；获取签名直链后由本机跨平台 `curl` 下载，遇限流稍候。
2. **Pexels（免费商用免署名）**：搜 `?orientation=landscape` 取 `videos.pexels.com/video-files/<id>/…_1920_1080_…mp4` 直链，本机多进程并行 `curl` 下载（单链 100–200 KB/s），**禁云端容器下再传回**（文件字节会变），避外币/外文大字。
3. 原位存 `<工程>/source/<图库来源>/`（如 `<工程>/source/Pexels/`）并各附 `来源.json`（页/直链/许可/时间）。
4. 入库：`POST /api/jobs/create {kind: folder, folder: <工程>/source/<图库来源>, category, source_label: "现代实拍图库"}`；**禁把整个 `<工程>/source` 当根**（会误收 `source/conform/` 补帧片）；续加调 `POST /api/jobs/<id>/resume` + `POST /api/reload`，重复片调 `POST /api/note` 标 `bad`；再按 `videos.py → cands.py → pickremap.py → pickext.py` 刷新。

### 四、选镜三查与已知坑

- **原片带字**：库标只看底部，漏地名条/印章/场景牌（如“宋城”），取用后经 `qi-source-conform` 整帧 OCR。
- **过暗 / 古今与人物组**：暗镜先标（`qi-color` 判能否救）；同故事优先同片相邻号，缺则记缺口不硬凑；看图防语义误检。
- **已知坑**：① 某段候选用完只在本段与 `plan` 借镜链找，缺即停；② 备注以“补”开头的备选不抢任何段 AI 挑过的镜头。

## 做到什么算好

- 每槽均有看图选择与备注、无 `NO PICK`；古今对、人物组一致（或有缺口）、整帧 OCR 无字或已裁、亮度可读；同系列已核跨期去重黑名单并于归档删热区前累积落盘；阶段结束已 `broll_release`。

## 为什么成立

模型做切镜与语义粗筛，AI 看图把关，取用后整帧 OCR 兜底，兼顾速度与准确。

## 什么现象说明它可能错了

- 大量换词重搜说明词法或库覆盖不足；成片仍现带字/过暗/古今混说明选镜三查未落实。

## 来源与继承

- 挂 `shu-material-selection`（主父）与 `shu-shot-design`；承 2.0 `broll-library` 与 hfz45 全套脚本；v3 调正主父、去重精炼并排齐 8 段顺序（0 命令/规则丢失）；v4（`DAO-069`）删失效检索脚本条目，泛化商用图库限额与年代禁忌过滤至私有包，统一跨平台 `curl` 口径；v5 补同系列跨期 B-roll 去重黑名单（`used_broll_history_<系列>.json`）。
