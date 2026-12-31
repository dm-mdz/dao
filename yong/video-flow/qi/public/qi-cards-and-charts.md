---
id: qi-cards-and-charts
layer: 器
mode: 固定
title: 全屏图形（AE）：卡牌、原文卡、关系图、地图年表；AE 电影工艺底线、脚本建工程、aerender 出片、避崩规矩
parent: [shu-packaging]
uses: [qi-text-motion, qi-timeline-assembly, qi-qa]
roles: [画面, 剪辑包装]
use_when: 要做卡牌、章节卡、原文卡、关系图、信息图、地图和年表动画等全屏或重点包装图形时；任何要用 AE（或 PR、达芬奇、Blender）脚本操作时先读“专业软件通用规矩”
not_when: 叠在画面上的关键词和人名条（用 qi-text-motion）；普通字幕
problem_types: ["AE 崩溃", "全屏图形", "卡牌", "关系图", "地图年表", "图形渲染", "AE 质感退化成 JS"]
preconditions: 
  - AE 已装好、版本和许可已确认，aerender 路径在本机配置
  - 编导脚本和包装清单已定（具体对象、来源路线）
  - events.json 已出（每个图形的 span 和动作时刻）
  - 空白工程 ae_blank、字体 fonts_dir 已配置
  - 照片、插画等具体素材已备齐（做不到的已退回编导）
lifecycle: 在用
version: 6
derived_from: qi-cards-and-charts v5；v6（DAO-067）切跨平台 render_gfx.py 渲染入口并清除公卡私有 TTS 引擎名
---
# qi-cards-and-charts 全屏图形（AE）

## 执行清单

1. 新画风、新模板先 aerender 渲样片给用户定调；**后续批产严格锁死已过审样片的 AE 电影工艺，严禁为赶批量偷工减料退化成光滑矢量淡入（JS 味）**
2. 写 lib/build/run<期>.jsx，一次送入建全部合成（必含 3D 灯光受光/投影、DOF 景深 + 180° Motion Blur、水墨/手绘肌理滤镜如 `Roughen Edges`/`Turbulent Displace` 及焦外显字，且宣纸底高光控在 ~85–88% 温润区间）
3. 脚本末尾存盘，必先 `app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES)` + `app.quit()` 优雅退出 AE 后再调 `aerender`（**严禁使用 `pkill -KILL` / `kill -9`**）
4. 用跨平台 `python3 render_gfx.py` / render 脚本走 aerender 逐个渲出
5. 用 gsheet.py 抽帧拼图，查元素消失、压字、穿帮、质感是否与过审样片一致
6. 画面下部的说明字让出字幕区，用成片抽帧量
7. 读回源码参数核对数据，video_cadence.py 查帧率
8. 严守重型软件（AE / Resolve / 本地配音服务 / 重 FFmpeg）错峰独占（启前 `pgrep = 0`）；崩溃按避崩规矩收尾，时间、模块、操作记进证据

## 做法

**工具选择**（2.0 打分）

| 工具 | 入口 | 什么时候选它 |
| --- | --- | --- |
| AE | 脚本 `AfterFX.exe -r` / macOS `osascript DoScript $.evalFile` + aerender（现用）；Higgsfield AE MCP（短操作） | 卡牌、章节卡、原文卡、概念图等要电影质感的重点包装（3D 受光、投影、景深、运动模糊、水墨肌理） |
| Remotion / HyperFrames / 网页渲染 | 代码 | 纯数据表格或明确不需要电影质感的极简文字卡 |
| three.js | 代码 | 需要三维的数据或空间关系 |
| EffectCraft（开源 AE 替代，alpha） | 命令行 | AE 崩溃挡住进度时的备用；用户 10-26：“先保持 AE” |

**AE 电影质感工艺底线（防止“拿 AE 写出 JS 塑料感”）**
- **硬规矩**：
  1. **样片工艺锁定**：凡经用户拍板认可的 AE 样片脚本，直接作为本期批产母库（`lib<期>.jsx`）底座，**严禁另起炉灶简化省略灯光与肌理**；
  2. **四件套自查**：重点包装合成（天平、原文卡、卡牌、地图、印章等）须具备：① 真实 3D 灯光与立体投影；② 真 3D 摄像机景深（DOF）+ 180° 快门运动模糊；③ `Roughen Edges` / `Turbulent Displace` / 纸纹叠加等水墨肌理；④ `Gaussian Blur` 焦外入画或笔触显影（杜绝纯透明度淡入）；
  3. **宣纸高光控制（对齐 `qi-color v3`）**：手工宣纸底最亮处压在 ~85–88% 温润古纸暖调 + 柔和暗角，避惨白过曝与暗场裸切刺眼。

**具体画面优先，图形不悄悄替换设计**（11-01 加）
- 编导在“具体对象”栏写了的，按来源路线做：照片抠图、统一画风插画、实拍素材；AE 管排版、运动和合成，不用几何符号代替具体东西；做不到就退回编导记交接单。
- 新画风、新栏目模板第一次由用户看过样片再批量做。数据和文字放参数里，导出 ProRes 进主时间线。

**AE 路线与跨平台建工程（006–008）**
1. 时间：`events<期>.py` 出 `fx/G_v1/ae/events.json`（每个图形的 `span` 和动作时刻）。
2. 建工程：每期 `lib<期>.jsx`、`build<期>.jsx`、`run<期>.jsx`，一次建完存 `.aep` 后关工程、退出 AE。Windows 用 `AfterFX.exe -r` 或菜单「文件 › 脚本 › 运行脚本文件」；macOS AE 2026 经 `osascript DoScript "$.evalFile('/abs/path.jsx');"` 且脚本内零 `File.write` 可 0 弹窗、0 崩溃建工程。
3. 渲染：全部走无界面 `aerender`（中文版模板「最佳设置」+「无损」或「高品质」，经 ffmpeg 直转 10-bit ProRes 422 HQ 无音轨）。
4. 抽帧看：`gsheet.py` 拼图 + 关键镜 1080p 原寸帧（含尾帧检查不裁字、不压字幕）。
5. 合成参数：1920×1080、30 fps、开运动模糊（快门 180°）。

**AE 避崩与安全退出红线**（2.0 AE-PR-LOCAL ①–⑫ + 实证升级）
- **严禁对 After Effects 使用 `pkill -KILL` / `kill -9`**：强杀会遗留 `SentryIO-db/*.run.lock` 与孤儿 `crashpad_handler`，导致 AE 后续循环报错崩溃。
- **优雅退出与错峰独占**：先核重型软件（AE / Resolve / 本地配音服务 / 重 FFmpeg）启前 `pgrep = 0`；开 AE 等主窗就绪，建图脚本合并一次送入，建完存盘后**必须先 `app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES)` + `app.quit()` 优雅退出，确认主进程退净后再调 `aerender`**，绝不在交互 AE 里渲染。
- 冷启动遇「崩溃修复选项」点「继续」（绝不点安全模式或重置首选项），不用 `app.newProject()` 改为打开 `blank.aep`；若遇 `commandLineRenderer.jsx` 崩溃改走菜单运行脚本；每次崩溃记录时间、模块与操作。

**AE 脚本的坑与字幕让位**：3D 卡牌父级空对象默认不透明度 0 须显式设 100；注意 `setParentWithJump()` 与子层局部坐标避免偏移；底部说明字严格让出下方 15% 字幕区（`y <= 892`，实测避让 54 px 字幕顶 `y≈965`）。

**专业软件通用规矩**（AE、PR、达芬奇、Blender 共用）
- 操作入口顺序：① 文件（XML/SRT/JSON/ffmpeg）② 官方脚本和命令行 ③ 本库自建工具 ④ 官方/Higgsfield MCP 插件 ⑤ 后台桌面兜底（如 Peekaboo，不抢鼠标）。
- 改结构前先备份另存新版本；完成要「重读状态 + 亲眼看导出画面」双证据；大型软件用完即关不常驻。
- AE 脚本改完必跑 `jsx_check.py snap/diff` 防行尾注释吞代码；只重渲变动合成并抽原寸帧复核。

**路径与缓存（冷热分层，详 `shi-team-common`）**：工具路径从本机配置读，空白工程在 `ae_blank`；活跃期在 `${LOCAL_WORK_ROOT}/active/<期号>/` 建工程与 `aerender` 出片，终审归档仅同步精简 AEP+JSX 底稿至 `${MEDIA_ROOT}`。**清理 AE 磁盘缓存严禁删除缓存根目录外壳本身**，仅清其内部内容（`rm -rf "${ADOBE_CACHE_DIR}/AfterEffects"/*`），否则 AE 检测不到目标子目录会静默回退写爆系统内置盘；渲染后顺检内置盘 `~/Library/Caches/Adobe/` 无异常膨胀。

## 做到什么算好

- 每个图形都由 aerender 渲出、抽帧拼图及关键原寸帧看过，没有元素消失、裁字、压字、穿帮，且**质感与已过审 AE 样片一致（无退化成光滑矢量 JS 味）**。
- 宣纸底高光控制在温润区间，不与暗场裸切刺眼。
- 交互 AE 建完即退出；读回源码参数核对过数据；`video_cadence.py` 帧率正常。

## 为什么成立

AE 质感远胜网页/JS 的核心在于 3D 灯光受光、投影、景深、运动模糊与 `Roughen Edges`/`Turbulent Displace` 手工水墨肌理；同时把“建”和“渲”分开、建完就退，是目前 0 崩溃的做法（008 实测验证）。

## 什么现象说明它可能错了

- 用户说“效果像 JS 做的、比样片差”：批产脚本偷省了 3D 灯光或水墨肌理滤镜，立刻对照过审样片源码补齐四件套。
- 按规矩做仍崩：检查是否残留 `app.newProject()` 或未退出交互 AE 就调 `aerender`。

## 来源与继承

- 2.0 `cards-and-charts`/`AE-PR-LOCAL`/`DCC-SCRIPTING`；v3–v5 固化电影水墨工艺四件套、优雅退出与缓存根目录外壳保护；v6（`DAO-067`）切跨平台 `render_gfx.py` 并清私有 TTS 引擎名。

## 原则

具体画面优先，图形不悄悄替换设计；批产锁死过审 AE 样片的电影水墨工艺底线，严禁退化为平面 JS 动画；交互 AE 只建工程、出片走 aerender，严禁 `pkill -KILL`/`kill -9` 强杀 AE，重型软件启前 `pgrep = 0` 错峰独占。

## AI 做不到的

质感是否高级、水墨笔触是否自然以用户看样片为准，测量和截图只能报警；新画风、新模板第一次先出样片交用户认；崩溃窗口在用户在场时可交用户处理。
