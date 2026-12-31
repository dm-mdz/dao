---
id: qi-code-mg
layer: 器
mode: 固定
title: Track 2 代码动效（Code-MG）与透明精灵/AI 绿幕编排：确定性逐帧渲染、1:1 UI 与 15 风格种子
parent: [shu-packaging]
uses: [fa-tool-route, shu-ai-gen-consistency, qi-qa]
roles: [画面, 技术美术, 剪辑包装]
use_when: 制作现代科技原理图解、数据可视化、1:1 产品 UI 演示、原生 RGBA 像素精灵/AI 绿幕+代码编排或竖屏程序化动效（Track 2，含 16:9 口播中片与 9:16 无对白短片）时
not_when: 古风历史片（宣纸/水墨/卡牌/原典卡等需真 AE 电影四件套场景，必须走 qi-cards-and-charts）或常规口播底部字幕（走 qi-subtitles）
problem_types: ["代码动效丢帧不同步", "长单文件生成失控", "UI演示虚构或数字掠过", "像素风模糊或绿幕毁1px边", "字体豆腐块或裁字", "内置盘缓存爆盘"]
preconditions:
  - 已按 fa-tool-route 确认走 Track 2（非古风历史片），画面具体化表与 cues.json 锚点已定
  - 具备无头 Chromium、FFmpeg 与中英文字体，全部目录指派至外置工作区 ${LOCAL_WORK_ROOT}
  - 1:1 UI/图表已备真截图/录屏与出处 ID；AI 绿幕已备多视图定妆与算力授权
lifecycle: 在用
version: 1
derived_from: video-flow v3 新增 Track 2 公共器卡（确定性逐帧代码动效、双入口透明资产编排、15 风格种子与内置盘零写入红线）
---
# qi-code-mg Track 2 代码动效与透明精灵/绿幕编排

## 原则

1. **确定性时间轴与双画幅双语态**：场景须暴露纯函数 `window.renderAt(tSeconds)`（**禁依赖 `requestAnimationFrame`/实时时钟**），时间唯一源于 `cues.json`；一等支持 `16:9`（`1920×1080`）口播中片与 `9:16`（`1080×1920`）无对白短片（`silent_short=true` 免旁白字幕，仅对音效/节拍）。
2. **轨道隔离与分段生成**：古风历史片永久锁死 Track 1 真 AE 四件套，禁降本卡；代码动效严格按 **`15–60s` / 段**拆独立工程，首段出联系表过审再扩段，禁单次生成 3–5 分钟巨型单文件。
3. **0 占重槽 + 内置盘零写入硬红线**：无头 Chromium 捕帧不占 AE/Resolve 重槽（`nice -n 12` 留 20–30% CPU 余量）；**全部临时帧、浏览器配置/缓存、中间序列与渲染产物须严格落 `${LOCAL_WORK_ROOT}`，严禁向 `/`、`~`、`~/Library/Caches`、`/tmp` 写任何非必要文件**。
4. **双入口透明资产隔离**：像素风与 2D 拆件直食**原生 4 通道 RGBA 精灵表/拆件**（禁强走 `#00FF00` 绿幕毁 1px 边与绿色道具）；非像素 AI 演戏才走 `#00FF00` 绿幕去溢转 RGBA。
5. **阳类零硬门禁**：15 风格种子与 S5 可选 `1–2` 轮自检仅作创作参考，永不阻断放行。

## 执行清单

1. 定画幅语态（`16:9` 口播或 `9:16` `silent_short=true`），按 `15–60s` 分段建 `window.renderAt(t)` + `cues.json` 工程，源码、浏览器缓存与临时帧全部落 `${LOCAL_WORK_ROOT}`（内置盘 0 写入）
2. 核真实性与资产：1:1 UI 拆入 `fx/<段>/ui_kit/` 对齐真截图/录屏；实证图表/引文标出处 ID 并保留读时长；透明资产守做法·二原生 RGBA/像素整数网格或 AI 绿幕去溢契约
3. 开渲前验 `document.fonts.ready`（0 豆腐块 `□`/0 裁字），`nice -n 12` 逐帧捕获并 FFmpeg 封装（30fps、BT.709 `nclx 1/1/1`、`-g 60 -keyint_min 60 -movflags +faststart`，或透明 PNG 序列/ProRes 4444）
4. 跑 `ffprobe` 与联系表验帧数精确、0 黑帧、0 像素模糊（像素风）与精灵无穿模，交接可编辑源码（S5 可选 `≤2` 轮自检，封顶禁内耗）

## AI 做不到的

风格选型、版式美感、创意惊喜度（`wow_factor`）及某段是否切回真人口播，由编导与用户看联系表/样片拍板。

## 做法

### 一、确定性工程、1:1 UI 重建与实证图表契约

1. **渲染接口与外置落盘**：`window.renderAt(t)` 按 `t = frame / fps` 同步驱动 SVG/Canvas/WebGL/Three.js；无头浏览器必传 `--user-data-dir=${LOCAL_WORK_ROOT}/tmp/chrome_profile_<段>` 与 `--disk-cache-dir=${LOCAL_WORK_ROOT}/tmp/chrome_cache_<段>`，帧序列落 `${LOCAL_WORK_ROOT}/active/<期号>/fx/<段>/frames/`，封装后清临时帧。
2. **1:1 截图 UI 重建与复用**：产品演示把真实截图转为独立可寻址 DOM/Canvas 组件，沉淀于 `fx/<段>/ui_kit/` 跨期复用；界面状态与交互须 1:1 核对真截图/录屏，绝不虚构功能。
3. **实证图表/引文出处留读**：展示真实产品数据、实证图表或引文卡时，须同步核真并标出处 ID，按 `shu-text-hierarchy` 保足留读时长，禁掠过关键数字。
4. **交付规格**：全屏段 `libx264`、`yuv420p`、`crf 16`、`30fps`、`-g 60 -keyint_min 60 -movflags +faststart`、BT.709 `nclx 1/1/1`（`colorprim=bt709:transfer=bt709:colormatrix=bt709:fullrange=off`）；叠加层用无损 RGBA PNG 序列或 ProRes 4444，配 48kHz 24bit WAV（无对白短片可仅音效/音乐轨）。

### 二、双入口透明资产 + 代码编排（原生 RGBA 像素/拆件 & AI 绿幕）

- **入口 A（原生 RGBA 像素精灵表 / 关节拆件，像素风与 2D 拆件首选）**：直食 4 通道 RGBA（主体 `alpha=255`、底 `alpha=0`）；**严禁强转 `#00FF00` 绿幕去绿溢**（会毁 1px 边与绿色道具）。
- **入口 B（AI 绿幕 `#00FF00` 循环，非像素 AI 演戏用）**：按 `shu-ai-gen-consistency` 锁多视图定妆，低清 `×1` 验真守 `≤300` 算力预算；去绿溢转 RGBA 后双底色查 `alpha=255` 与 0 绿边；AI 24fps 源先去重再 conform 至 30fps。
- **像素风底线（`20-pixel` 必守）**：强制 **`image-rendering: pixelated`**（Canvas `imageSmoothingEnabled = false`，禁双线性模糊）、**整数像素网格吸附**、**`0` 运动模糊**，并逐帧抽查精灵接触/遮挡防穿模滑步。
- **代码编排**：`window.renderAt(t)` 精准控制多角色分屏、抛物线/缩放轨迹、抓放时序、2D-to-3D 破墙转场与镜头穿行，守缓动曲线、预备动作与跟随惯性，禁 PPT 大字报。

### 三、阳类 15 风格种子速查（`mg-styles-15`，留 `Signature features`、换 `Creative seed`）

| 风格 | 技术栈 | 标志特征（Signature features） | 适配题材 |
| --- | --- | --- | --- |
| `01` 扁平矢量 | SVG/Canvas | 干净几何色块、强对比、利落弹性缓动 | 概念科普、产品流程 |
| `02` 极简线条 | SVG 路径 | 单双色细线动态勾勒、大面积留白 | 逻辑拆解、架构原理 |
| `03` 2.5D 等距 | SVG/Three.js | 30° 等距网格、分层投影、模块化装配 | 系统拓扑、空间流程 |
| `04` 3D 柔光 | Three.js/WebGL | 柔和体积光、磨砂球体、景深漂浮 | 品牌概念、抽象模型 |
| `05` 手绘抖动 | Canvas/SVG | 3–6fps Cel Boil 线微抖、纸纹手写标尺 | 故事比喻、轻松科普 |
| `06` 拼贴剪纸 | DOM/Canvas | 撕纸边缘、硬投影、错位分层入场 | 观点评论、文化故事 |
| `07` 流体液态 | WebGL/SVG | 有机融球变形、丝滑过渡与高光流动 | 品牌宣发、视觉转场 |
| `08` 图形变形 | SVG Morph | 轮廓无缝形变串起相邻概念 | 节奏快切、因果演变 |
| `09` 包豪斯几何 | Canvas/SVG | 红黄蓝黑原色、粗几何网格、瑞士排版 | 设计理论、硬核综述 |
| `10` 80s 赛博 | WebGL/Canvas | 霓虹透视网格、扫描线、色散辉光 | 怀旧科技、游戏专题 |
| `12` 极光毛玻璃 | CSS/Canvas | 弥散渐变底、半透明毛玻璃卡片 | 现代 SaaS/AI UI 演示 |
| `18` 综艺花字 | DOM+CSS | 高能弹出花字、强节拍缩放、竖屏安全区 | 9:16 快节奏短视频 |
| `19` 贴纸科普 | Canvas/RGBA | 白边贴纸轮廓、弹性落位、手绘箭头 | 趣味知识、轻快种草 |
| `20` 像素艺术 | Canvas 近邻 | 复古低分像素、整数网格、0 模糊精灵 | 9:16 无对白像素短剧 |
| `22` 赛博 HUD | Canvas/SVG | 精密准星、遥测仪表、实时数据滚屏 | 硬件评测、系统监控 |

### 四、S5 可选 `1–2` 轮自迭代（非阻断）

Track 2 交剪辑前可按 `mg15_rubric` 7 维量表（`technical / style_fidelity / concept_wow / motion_craft / design_typography / finish_texture / sound_sync`）自检 **`1–2` 轮**（留旧版 `vN` 备份）：先清所有 `technical` 硬伤，再挑 1–2 条最高冲击力 `wow_factor` 升级，**封顶 2 轮**防内耗。

## 做到什么算好

- 精确输出目标帧数（如 3s@30fps=90 帧）、BT.709 `nclx 1/1/1`、`max_gop ≤ 60`、`moov` 前置、0 豆腐块 `□`、0 黑帧、`pgrep -f "After Effects|Resolve" == 0`、系统内置盘 0 临时写入。
- 像素风满足 `image-rendering: pixelated` + 整数网格 + 0 模糊 + 0 穿模；UI/图表 1:1 核真且含出处 ID 与留读；交付可编辑源码。

## 为什么成立

Track 2 独立成卡既与古风 AE 四件套物理隔离，又避开重软件槽实现真并发，以分段与双入口契约稳控质量与成本。

## 什么现象说明它可能错了

- 画面像 PPT：缺缓动节奏、预备动作与留白；像素边发虚或绿道具破洞：误开双线性缩放或误走绿幕去溢；内置盘空间降：核无头浏览器目录是否漏指 `${LOCAL_WORK_ROOT}`。

## 来源与继承

- 挂 `shu-packaging` 下，引用 `fa-tool-route`、`shu-ai-gen-consistency`、`qi-qa`；v1 为 `video-flow v3` 新建公共器卡，100% 开源中性。
