---
id: qi-compositing
layer: 器
mode: 固定
title: 抠像分层与视效：把字放到人物后面、多层合成、遮罩、跟踪、擦除
parent: [shu-motion-compositing]
uses: [qi-text-motion, qi-cards-and-charts, qi-qa]
roles: [剪辑包装, 画面]
use_when: 要做抠像分层（关键词或图形在人物后面）、多层合成、遮罩、跟踪贴合、擦除画面内容时；是否本期必做见工作流
not_when: 只叠一层素材（留在主线工具里叠）；去原片字幕和台标（默认用裁切，见 qi-source-conform）
problem_types: ["抠像", "分层", "遮罩", "跟踪", "擦除", "黑边"]
preconditions:
  - 主持人取源补帧素材已在 source/conform/
  - plan_v1.json 和剪辑表已就绪（关键词以 plan 为准）
  - gpu_python 环境和 SAM2.1 本地权重就绪；显卡空闲（配音没在跑）
  - 做视效时 AE 已装好
lifecycle: 在用
version: 5
derived_from: qi-compositing v4；v5 补 mode: 固定、将 hfz45/kwsub.py C 做法下沉至做法·二并补做法·五 AI 绿幕/原生 RGBA 拆件核验，清单重构为 4 条全合成通用内核消除全卡 high_na
---
# qi-compositing 抠像分层与视效

> 主持人关键词抠像分层（C 做法，S7 必做）与内容寻址遮罩缓存已稳定在用；B-roll 复杂动态分层按需单抠。

## 原则

只叠一层留在主线工具；真正需要多层合成、跟踪、擦除时在 AE 做成片段进达芬奇；原片字幕和台标默认裁掉，裁切丢主体才擦除；主持人关键词分层以 `matte.py` + `KW_LAYOUT=C kwsub.py` 走 C 做法，共用素材遮罩优先命中内容寻址持久缓存（`${RUNTIME_ROOT}/tools/vtools_v1/matte_cache.py`）避免每期重抠。

## 执行清单

1. 核遮罩/Alpha 通道主体内部 `alpha=255` 且面积无异常跳变闪烁（Track 1 主持人后置关键词按做法·二，AI 绿幕或原生 RGBA 透明拆件按做法·五）
2. 抽帧核查手部、发丝、衣帽边缘有无丢手、绿溢残色或预乘黑边，透明合成层在双底色上复核
3. 核查跟踪漂移、前景遮挡（如 `hidden_max` 越界或回退 A 做法写报告）及擦除区有无纹理游动
4. 导出后用 `video_cadence.py` 验帧率与重复帧，共用遮罩优先命中内容寻址缓存

## AI 做不到的

关键词被人物挡多少能接受，由用户看片判断（如嫌遮挡重则调 `kw_out` 离头更远）。

## 做法

### 一、工具选择

| 工具 | 入口 | 什么时候选它 |
| --- | --- | --- |
| AE | jsx + aerender；Higgsfield | 真正需要多层合成、跟踪、擦除（默认） |
| 主线工具（达芬奇合成模式；PR 备用） | 时间线文件 / 接口 | 仅一两层简单叠加，免交接 |
| 达芬奇 Fusion | 界面 | 一般不用 |
| 抠像：`matte.py`（SAM2.1，`gpu_python`） | 脚本（现用） | 主持人镜头批量抠，输出遮罩按镜缓存、可核验 |
| 达芬奇魔术遮罩 / 跟踪器（自动 Roto，吃资源） | 界面 / 接口（待核实） | 少量镜头留主线 |
| AE Roto 笔刷 | Higgsfield / 界面 | 个别难镜头精修 |

### 二、主持人后置关键词 Track 1 参考实现（C 做法：`matte.py` + `kwsub.py`）

不加轨：将人物遮罩乘进关键词透明度（`字不透明度 × (1 − 人物遮罩)`），输出仍在 V2 一条叠层（字号/对称/字数差/离头距离属频道参数，见势层风格版本）。

1. **抠像 `matte.py`**：SAM2.1（`facebook/sam2.1-hiera-large`，本地权重不跑远程代码）。第 0 帧给人物框（默认 `x 0.20–0.78, y 0.03–1.0`）一路跟踪；每帧只留最大一块（人），边缘柔化 `1.2 px`。
```bash
gpu_python tools_root/matte.py <输入视频> <输出.mkv> [x0 y0 x1 y1]
```
   - 输出无损灰度遮罩（FFV1）与 `<输出>.json`（帧数、耗时、显存峰值、遮罩面积最小/最大/相邻帧最大跳变；跳变 `>0.02` 打印提示须抽帧看边缘）。
   - 脚本调用 `from matte import alpha_of`；`kwsub` 按镜缓存在 `tmp/matte/<素材名>.mkv`。
2. **排字 `kwsub.py`**（设 `KW_LAYOUT=C`；不设时为 A 做法见 `qi-text-motion`）：
```bash
KW_LAYOUT=C gpu_python tools_root/hfz45/kwsub.py <工程> <ver>
```
   - 中间帧遮罩量头中线与字行高度上人物左右边，左右各往人后藏约 `0.15` 字（左右对称）；字号从 `130` 缩到两边距画边均 `≥60 px`；深墨色字 + 浅光晕、`0.25 s` 淡入淡出、ProRes 4444，输出 `pkg_<ver>/kwc_<段>_<时刻>_<指纹>.mov` 及 `.json`（记字号、两边位置、`hidden_max`、`hidden_mean`）。
   - **`hidden_max >10%` 重排**：改取字出现期间每帧人物边缘最外侧重排（`.json` 记 `edges_from: union`）。
   - **plan 的 `kw_out`**：`{段: 像素}`，不往人后藏而按整段边缘再往外让指定像素（如加 `30 px`）。
   - 左右字数差 `>1`、留读时间长于镜头均打印提示；抠像失败自动退回 A 做法并打 `kwc failed, fallback to A`（须写报告）。
   - 输入 `source/conform/`、`plan_v1.json`、剪辑表；输出 `pkg_<ver>/kw.json`，由 `xmlgrade.py` 放 V2。
3. **已知限制**：
   - 关键词以 `plan` 为准，`kwsub` 覆盖剪辑表副本并打印；两者带关键词主持人块数目不符直接停下，先重跑 `edl.py`。
   - 文件名带字/时间/`kw_out` 内容指纹，改动自动重出，但旧文件不自动清理（`pkg_<ver>` 会累积）。
   - 占显存约 `5–6 GB`，禁与配音并行，达芬奇开着也抢显存（单期 13–15 镜空闲约 7 分钟、开达芬奇可慢至 26 分钟）。
   - 只做全景/中景（近景跳过）；换机位/主持人需重给人物框；每帧仅留最大块，手离身时可能丢手须抽帧看。
   - `matte.py` 读 `paths.py`（`ffmpeg_dir`、`runtime_root`），权重默认在 `runtime_root/gpu-tools/models/hf`；`kwsub` 字体/坐标写死见 `qi-text-motion`。

### 三、内容寻址持久遮罩缓存（`${RUNTIME_ROOT}/tools/vtools_v1/matte_cache.py`）

- **缓存键与存储**：以 `source_sha256 + model_id + 规范化参数` 生成内容寻址键，持久落盘于 `${LOCAL_WORK_ROOT}/cache/mattes/`（或频道配置 `matte.cache_dir` 注入目录，零硬编码路径），存 `meta.json` 与 `matte.gray`。
- **回读校验与原子复用**：命中缓存时校验 `matte.gray` SHA-256 后直接原子硬链/物化至当期工作目录，免重复跑 SAM2.1；未命中时原子写入临时目录再重命名提交，防半成品污染缓存；若画面施加推摇，须按 `qi-camera-move` 对 RGB 与 `.gray` 遮罩套同一仿射矩阵。
- **可选加轨路线**：固定背景动作库亦支持一次性导出透明人物层，按 `conform.py` 同入点/缩放/补帧逐帧对齐后叠放 `V1 原画面 → V2 关键词 → 新增轨人物层`，B-roll 分层按需单抠。

### 四、视效、检查与已知坑

- **视效**：默认 AE 做成片段进达芬奇；去原字幕/台标默认裁切，裁切丢主体才做擦除（如内容识别填充），擦除后逐帧查纹理游动。
- **检查**：边缘/预乘黑边（AE 导 ProRes 4444 核直通/预乘）/跟踪漂移；C 做法看 `hidden_max`（`subcheck` 报 `>10%`）；头发/帽子/衣服边缘是否闪；`engine_root/tools/qa/video_cadence.py` 查帧率与重复帧；人物层抽 3 时刻叠原画面验无错位。
- **已知坑**：抠像占显卡不与配音并行（`qi-voice`）；预乘设置错出黑边。

### 五、AI 绿幕 `#00FF00` 抠像色溢与原生 RGBA 透明拆件核验

- **原生 RGBA 透明拆件/像素精灵优先**：像素风与 2D 拆件直接消费原生 4 通道 RGBA 资产，**严禁强转 `#00FF00` 绿幕再做去绿溢**（会损毁 1px 像素边缘与绿色道具）；核查主体内部 `alpha=255`、背景 `alpha=0`、无半透明黑边。
- **AI 绿幕 `#00FF00` 抠像核验**：非像素 AI 视频绿幕循环素材去绿溢转 RGBA 后，须在深浅双底色上逐帧抽查主体 `alpha=255`、发丝/肢体边缘 0 绿溢残色与 0 闪烁，24fps AI 源先去重再 conform 至 30fps（协同代码编排见 `qi-code-mg`）。

## 做到什么算好

- 人物层与原画面逐帧对齐，正常播放看不出抠像痕迹。
- 字在人后不挡关键笔画且留读时间不受影响（`hidden_max ≤ 10%` 或已用 `union`/`kw_out` 处理）；擦除画面无纹理游动。

## 为什么成立

抠像分层建立字与人物前后层次；SAM2.1 本地遮罩乘透明度免加轨可批量可核验；固定背景动作库一次抠好复用成本最低。

## 什么现象说明它可能错了

- 抠像边缘问题多、返工大：换抠像工具或只在静止较多动作片用；每期重抠说明未存共用素材或动作库已换。

## 来源与继承

- 挂在 `shu-motion-compositing` 下；继承 2.0 `compositing` 与 `matte.py`/`kwsub.py` C 做法；v3 精炼冗余历史叙述并排齐 8 段顺序（0 命令/参数丢失）；v4 沉淀 `matte_cache.py` 内容寻址持久遮罩缓存契约。
