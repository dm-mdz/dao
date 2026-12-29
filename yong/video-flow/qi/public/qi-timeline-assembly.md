---
id: qi-timeline-assembly
layer: 器
title: 剪辑表与装配：按旁白时间自动排图形、主持人、B-roll，生成时间线 XML，导入达芬奇
parent: [shu-cutting]
uses: [qi-episode-runner, qi-source-conform, qi-cut-and-transition, qi-color, qi-audio-mix, qi-render-and-review, fa-rough-cut-review]
roles: [剪辑包装]
use_when: 旁白、图形时间、选镜就绪后，排剪辑表（edl.py）、核图形帧数（gfxpad.py）、出时间线 XML（xmlgrade.py）并在达芬奇装配读回（dv_build.py）时
not_when: 一键串联全链/断点续跑/纯改声音 3 分钟快出（见 qi-episode-runner）；仅改个别镜头调色（改 plan.grade_rules 从 xml 重跑）
problem_types: ["剪辑表", "时间线装配", "主持人镜头", "镜头顶替", "古今混用", "读回核对"]
preconditions:
  - 旁白与逐字时间、events.json、选镜 picks、videos.json、plan_v1.json 已就绪
  - 达芬奇与脚本接口配置（resolve_modules、resolve_dll）及 A-roll 动作索引可用
lifecycle: 在用
version: 7
derived_from: qi-timeline-assembly v6；v7（DAO-143）归档去批量 SHA-256，改 S8 PASS 精确字节数+只读流通态核验
---
# qi-timeline-assembly 剪辑表与装配

## 原则

选镜只在本段与 `plan.lend` 借镜链里找，缺镜即停不跨段乱顶；旁白逐字时间是唯一时钟，时间线导入达芬奇后必须自动读回片段数与首尾帧核对；遵循冷热分层存储——活跃制作/待审期（≤ 1–2 期）全部装配、中间 ProRes 与 `dv_build.py` 渲染在高速外置工作区 `${LOCAL_WORK_ROOT}/active/<期号>/` 执行（避开 SMB 抖动，系统盘禁放工程），仅获终局 `S8 PASS` 喊「归档」后同步 2–4 GB 精简可复用底稿至 `${MEDIA_ROOT}`（禁拷几十 GB 可重算 `clips_v*`/`*_ungraded_master.mov`/`resolve_graded_master*.mov`）并凭 `exit 0`+精确字节数核验（免批量 SHA-256）整目录清场热区；一键全链编排、出错分级与 `audfast` 见 `qi-episode-runner`。

## 执行清单

1. 跑 `events<期>.py` 出全屏图形窗口 `events.json`
2. 跑 `edl.py` 出剪辑表，处理 `NO PICK`/`SHORT`/`WARN` 提示
3. 图形渲完用 `gfxpad.py` 按 `span` 核帧数，**只补 `≤3` 帧**，超则回 AE 重渲
4. 素材、关键词、字幕齐后跑 `xmlgrade.py` 出 XML
5. 核对活跃期工程与输出路径位于高速外置热区 `${LOCAL_WORK_ROOT}/active/<期号>/`（避开 SMB 抖动、系统盘禁放工程）、达芬奇无更新弹窗（或经 `resolve_guard.py`），跑 `dv_build.py`
6. 核对 `readback_<ver>.json` 各轨片段数与首尾帧同剪辑表一致
7. 粗剪自审逐镜查古今、人物组与视线
8. 仅获终局 `S8 PASS` 喊「归档」后同步 2–4 GB 精简可复用底稿至 `${MEDIA_ROOT}` 既有目录（禁拷几十 GB 可重算 `clips_v*` 与大母片），凭 `exit 0`+精确字节数核验（免批量 SHA-256，整包只读见 `qi-render-and-review`）整目录删热区及离线审片软件本期项目与媒体池/波形缓存至 0 残留

## AI 做不到的

达芬奇弹“软件更新”是否更新由用户定（AI 只点跳过）；粗剪结构与古今人物观感最终以看片核验为准。

## 做法

### 工具选择

| 工具 | 入口 | 什么时候选 |
| --- | --- | --- |
| 达芬奇 | 导入 XML（现用）+ 官方 Python 接口 | 复杂片默认：剪辑/调色/出片同工程 |
| 轻量离线装配台 | 桌面离线审片/装配工具（具体选型见私有包） | 简单片：模板图文不调色 |
| PR | XML / Higgsfield | 备用：接口做不到或用户需在 PR 手改（写决策） |

**主链顺序**（一键跑见 `qi-episode-runner`）：`narr.py → asr.py → events<期>.py → edl.py → AE 建图+render_gfx.py+gfxpad.py → fetch_src.py → conform.py → ocr.py → kwsub.py → aud<期>.py → stems_final.py → xmlgrade.py → dv_build.py → post.py → bridges.py → review_sheets.py → 离线审片工程`（配音/图形/选镜可并行，注意显存）。

### 1. 图形时间：`production/scripts/events<期>.py`

`python3 …/events<期>.py <工程> <ver>` → `fx/G_v1/ae/events.json`，按逐字时间算全屏图形 `span` 与动作时刻（成片时间）。

### 2. 剪辑表：`tools_root/hfz45/edl.py`

```bash
python3 tools_root/hfz45/edl.py <工程> <ver> <工程>/production/picks<期>.json <工程>/review/videos.json
```

- **输入**：`words_<ver>.json`、`narr_timing_<ver>.json`、`events.json`、`plan_v1.json`（`host[]` 含 `a`/`b` 锚点、`shots[[AR或null, W/M/C]]`、`kw`；`bcut` 人工切点；`lend` 借镜链；`bkw`）、`画面需求_v1.json`、`cands.json`、`tts_lines.json`、A-roll `动作索引.json`（相对路径 `../../共用素材/A-roll动作库/动作索引.json` 与 `videos_index`）。
- **排法**：① 全屏图形优先占位；② 主持人块按停顿切 `1–4` 镜（切最长句读处），同块内相邻景别必不同、镜内不推；③ 其余铺 B-roll，按句读约 `3.6 s` 一镜（`≥2 s`，实测 `2.2–5 s`），同镜不重复。
- **主持人规则**：`shots` 写 `[null, 景别]` 时首镜自动取**全片用量最少**动作，后续沿同条换景别；单条可用约 `3.85 s`（`MAXS`），超先再平衡；带关键词首镜 `≥ max(2.0, 字数/5+0.6)` 秒，不够并第二镜；动作状态必为“顺滑/可用”否则停下。
- **B-roll 规则**：可用长/需要长 `≥0.85` 才取，不够最慢 `0.85` 倍，入点在余量 `35%` 处；`<1.2 s` 空隙并给邻镜或图形（回写 `span`）；片尾告别后 `<2.5 s` 零头由主持人延至片尾。
- **输出与缺镜拦截**：写 `review/v1/edl_<ver>.json`（`END`、`segs[]`：`gfx/host/broll`、`f0/f1`、源片、速度）并**回写** `events.json` `span`；仅在本段与 `lend` 找镜，出现 `NO PICK` 写 `edl_missing_<ver>.json` 并停下。核对日志：`NO PICK`、`SHORT`、`WARN host clip short`（放慢 `<0.9x`）、`host too short`、`kw 镜并镜`。

### 3. 时间线 XML：`tools_root/hfz45/xmlgrade.py`（兼算调色见 `qi-color`）

```bash
gpu_python tools_root/hfz45/xmlgrade.py <工程> <ver> <序列名>
```

- 前置：`source/conform/`、`pkg_<ver>/kw.json`、`subs_<ver>.json`、`sub_<ver>/` 字幕 PNG、可选 `bridges.json`。
- 轨道：`V1` 主画面、`V2` 关键词（ProRes 4444）、`V3` 字幕 PNG、`V4` 漏光桥接（按需）；音轨在达芬奇放分轨；`xmeml v5`、`30 fps`、`1920×1080`；运镜关键帧见 `qi-camera-move`。
- 输出 `review/v1/full_<ver>.xml`、`review/v1/b3_<ver>.json`；`plan` 含 `grade_rules` 时末尾套本期调色规则。

### 4. 达芬奇装配与渲染：`tools_root/hfz45/dv_build.py`

```bash
python3 tools_root/hfz45/dv_build.py <工程> <ver> <达芬奇工程名> <时间线名> <输出名> <分轨目录名>
```

- 用本机配置指定的 Python 环境读 `resolve_modules`/`resolve_dll`；等接口就绪（最长约 `4` 分钟）→ 开/建工程（`30 fps/1080p`）→ 删同名时间线 → 导 XML → `V1` 逐镜套 CDL + 风格 LUT → 导分轨（有 `fx.wav` 按 5 条导，否则 3 条）→ **读回**各轨片段名与首尾帧写 `readback_<ver>.json` → 在活跃热区 `${LOCAL_WORK_ROOT}/active/<期号>/tmp/<输出名>.mov` 渲 ProRes 422 HQ + LPCM `24 bit / 48 kHz`（严禁放系统盘，归档时不拷几十 GB 可重算大母片上共享盘）→ 存工程写 `dv_<ver>.json`，交 `post.py`。
- **粗剪出口（待建）**：现 `xmlgrade.py` 需关键词与字幕，暂手工于 `edl.py + conform.py` 后仅导 V1 + 旁白 + 临时配乐看结构，锁剪后再跑精剪链。

### 五、已知坑

- **古今混用与备选抢镜**：仅找本段和 `lend` 缺即停；`pickext.py` 以“补”开头备选不碰任何段 AI 亲挑镜头。
- **主持人放慢**：脚本最慢可放 `0.6x` 但仅警告，动作库建议 `≥0.9x`，见 `WARN host clip short` 必处理。
- **数字文件名被当序列**：字幕与叠层图文件名用字母编号防达芬奇误认图像序列致离线。
- **达芬奇项目管理器与更新弹窗**：脚本启动停在项目管理器需点一下选中项目接口才连；开机弹“软件更新”会卡死 `dv_build.py`，点“跳过”不更新。
- **离线审片工具启动与锁文件**：未起时按本机配置拉起正式审片实例，数据目录残留锁文件改名挪走不手删（具体启动命令见私有频道包）。
- **图形短帧 `gfxpad.py`**：`edl.py` 回写 `span` 后图形常短 1–2 帧露黑帧，用 `tools_root/hfz45/gfxpad.py` 按 `span` 补齐末帧（原件备份至 `fx/G_v1/_v1.1交付`），**仅允许补 `≤3` 帧**，超过报错回 AE 重渲。

## 做到什么算好

- `readback_<ver>.json` 各轨片段数与首尾帧同剪辑表 100% 一致；无 `NO PICK`；主持人无相邻同景别、无 `<0.9x` 放慢且动作均匀；粗剪自审逐镜查过古今/人物组/视线。

## 为什么成立

旁白逐字时间作单一时钟驱动图形/主持/B-roll，改一处重跑整体对齐；XML 导入加自动读回让达芬奇装配结果可机检核验。

## 什么现象说明它可能错了

- 每期大量手改剪辑表：把规则改回 `plan` 而不手改输出；读回对不上先查数字文件名与帧率。

## 来源与继承

- 挂 `shu-cutting`（主父）与 `shu-aroll-usage`；承 2.0 `timeline-assembly` 与 `edl.py`/`xmlgrade.py`/`dv_build.py`/`gfxpad.py`；v6（`DAO-067`）切跨平台 Python 入口并清私有审片工具名。
