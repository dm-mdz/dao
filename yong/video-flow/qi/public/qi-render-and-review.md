---
id: qi-render-and-review
layer: 器
title: 渲染、交付与审片：母版 → 交付 mp4 → 离线可视化审片工程（原地换片、写自审与结论）→ 归档清场
parent: [shu-cutting]
uses: [qi-timeline-assembly, qi-qa, fa-review-revision]
use_when: 出成片交付、建或更新离线审片工程、把自审问题和修订结论写进审片台、准备发布目录或归档清场时
not_when: 中间素材渲染（AE 用 aerender，见 qi-cards-and-charts）；发布上传（归用户）
problem_types: ["交付", "审片工程", "换版", "修订连续性", "发布目录", "进程回收"]
preconditions:
  - 时间线已在达芬奇装好（dv_build.py 能渲母版），跨平台封装脚本 post.py 与离线审片工具可用
  - 频道交付清单已定（具体审片软件、端口与本机连接配置见私有频道包与本机私配）
lifecycle: 在用
version: 13
derived_from: qi-render-and-review v12；v13（DAO-143）归档去批量 SHA-256，改 S8 PASS 仓外整包文件级只读流通态（0444/+R）、精确字节数核验与先解锁再清理
---
# qi-render-and-review 渲染、交付与审片

## 原则

- 出成片即建离线审片工程（只给路径不算交付）；活跃制作与待审（≤ 1–2 期）全程在高速外置工作区 `${LOCAL_WORK_ROOT}/active/<期号>/` 执行（避 SMB 抖动，系统盘禁放工程）；交付 H.264 MP4 强制 `-g 60 -keyint_min 60`（2s GOP）+ `-movflags +faststart`；发布目录只放用户亲眼验收版本，**一切对外发布（成片/封面/文案含小改版 + 平台/日期/时段排期）须用户亲眼审片并亲口确认，AI 质检通过≠对外放行**。
- 谁起谁收（禁 `kill -9` 杀 AE），仅获终局 `S8 PASS` 喊「归档」后整包落盘 `${MEDIA_ROOT}`（仓外按版本目录+文件级只读 `chmod 0444`/`attrib +R`，凭 `exit 0`+精确字节数核验免批量 SHA-256；`outputs[]` 限 1–4 终交付），除清零外置热区工程外，**同步删除离线审片软件中该期项目及其本地媒体池/波形播放缓存并实测 `0B` 残留**；严禁触碰退役旧实例与用户在审的其他工程。

## 执行清单

1. 在热区 `${LOCAL_WORK_ROOT}/active/<期号>/` 用 `dv_build.py` 渲母版（避开 SMB 抖动，系统盘禁放工程），`python3 post.py` 按 `-g 60 -keyint_min 60 -movflags +faststart` 封装交付 H.264 MP4 并跑 QA
2. 出成片即按本机配置建离线可视化审片工程（仅含当期一条音画合成整片），已有则复用
3. 换版必执行原地换片，完整保留历史批注与修订号
4. 将自审问题与修订结论写入审片工程并读回 `revision` 核对
5. 将成片路径与离线审片工程入口（按需附可选共享访问链接，不强绑定局域网 HTTPS）写入交付报告
6. 发布目录只放用户已亲眼验收版本；一切对外上传/定时（成片/封面/文案含任何小改版 + 平台/日期/时段排期）须经用户双确认，AI 质检通过≠对外放行
7. 归档收口优雅退出自起重型工具（禁 `kill -9` 杀 AE）；仅获终局 `S8 PASS` 后成品包（整包文件级只读 `0444`/`+R`）与 2–4 GB 精简底稿凭 `exit 0`+字节数落盘 `${MEDIA_ROOT}`（免批量 SHA-256，禁拷几十 GB 可重算 `clips_v*`/`*_ungraded_master.mov`/`resolve_graded_master*.mov`），除清零外置热区外，**同步删除离线审片软件本期项目及本地媒体池/波形播放缓存并实测 `0B` 残留**
8. 严禁触碰退役旧实例与用户在审的其他工程

## AI 做不到的

成片验收及一切对外发布授权（成片/封面/文案含小改版 + 平台/日期/时段排期双确认，AI 质检通过≠对外放行）归用户；删除非缓存/非可重算正式原件由用户决定；不在自己登记里的进程挡路时列出来问用户。

## 做法

### 一、工具选择

| 工具 | 入口 | 什么时候选 |
| --- | --- | --- |
| 达芬奇交付 | 官方 Python 接口（`dv_build.py` 渲 ProRes 母版） | 复杂片默认 |
| 轻量离线审片/装配台导出 | 本机桌面审片工具（具体选型见私有频道包） | 简单片与单整片审片 |
| `aerender` | 命令行 | 特效中间素材，非成片 |

### 二、交付产出与通用离线可视化审片契约

1. **成片文件与 BT.709 流畅度编码**：`dv_build.py` 在热区渲 `tmp/<渲染名>.mov` → `python3 post.py` 或 `${RUNTIME_ROOT}/tools/vtools_v1/deliver_encode.py` 转 `deliver/<交付名>.mp4` 并跑 QA（见 `qi-qa`）。**交付 H.264 MP4 硬契约**：`libx264`、`yuv420p`、`crf 16–17`、`preset medium`、`-g 60 -keyint_min 60`（2s GOP，禁默认 250 帧 8.33s 超大 GOP）、可配 `--threads`（默认 `2`，闲时制作机按低载红线可至 `4–6`）、`aac_at 320k`（macOS）/ `aac 320k`（其他平台）、`-movflags +faststart`、`-map_metadata -1`，显式写死 **BT.709 limited (`nclx 1/1/1`)**（`colorprim=bt709:transfer=bt709:colormatrix=bt709:fullrange=off`）并由 `ffprobe` 自动回读验真。
   - **纯声音/时序返修快道**：若底片已调色且仅改旁白或局部时序，直接复用已调色 ProRes 母片做时序对齐与重封装（**零重启 Resolve、零云端消耗**）。
2. **离线可视化审片工程通用契约**（具体审片软件命令、脚本目录、服务端口与配置文件只落私有频道包与本机私配，公卡仅守行为契约）：
   - **单整片建档与复用**：审片工程仅放一条音画合成整片，记录 `projectId`/入口/修订号 `revision`，已有工程即复用不重复新建；
   - **原地换版保批注**：修订出新版必须原地替换主成片，严禁新建空工程丢弃旧批注；
   - **结构化自审写入与读回**：写入自审问题/回复/结论后须读回 `revision` 与批注数确认落盘（标准 `category` 限 `content/visual/editing/text/audio/sync/technical`），上传素材文件名必须带扩展名防接口拒收；
   - **离线优先、去局域网 HTTPS 强依赖**：优先本地桌面离线审片台直开（不要求跨网 HTTPS 证书与局域网穿透）；仅当用户多设备审片有明确需求时，才按本机配置生成可选访问链接；
   - **实例隔离与静音规范**：正式审片实例与临时测试实例物理隔离，绝不碰退役旧版实例与其他在审工程；数据目录残留锁文件时挪至 `_to_delete` 不手删；测试与预览操作一律静音；截屏只截目标审片窗口不截用户主屏。

### 三、修订连续性与发布目录

- **修订连续性（可选引擎）**：记输入/参数/输出 SHA256；`python3 engine_root/framework/revision.py verify <assets.json> --root <工程>`、`compare <新> --root … --previous <旧>` 出受影响范围；`engine_root/tools/planning/review_bundle.py` 出关联审片说明（默认 `acceptance: pending`）；认可单个配音候选≠认可整片或授权发布。
- **发布目录与双确认**：发布目录仅放经用户**亲眼审片验收**的成片、封面与文案（验收绑版本；AI 质检通过≠对外放行），任何上传/定时（含小改版与排期）须用户双确认。
- **冷热归档清场（仅终局 `S8 PASS` 喊「归档」后四步，流通态 O(1) 操作）**：
  1. 成品包（最终 MP4 + 封面 + 文案，**整包绑定同一 `R*` 回执，改任一配套文件即退回生产态**）落盘严格位于任何 Git worktree 之外的 `${MEDIA_ROOT}/发布/<栏目>/<期号>/`（按 `<ver>_<R号>` 版本目录隔离），设文件级只读（POSIX `chmod 0444` / Win11 `attrib +R`，禁目录 `chmod a-w`/`chflags uchg`/`chattr +i`），退役清理先 `chmod -R u+w` / `attrib -R /S /D`；
  2. 2–4 GB 精简底稿落盘 `${MEDIA_ROOT}/视频制作库/<栏目>/各期工程/<期号>/`（禁拷几十 GB 可重算 `clips_v*` / `*_ungraded_master.mov` / `resolve_graded_master*.mov`，禁建野生目录）；
  3. 凭 `exit 0` + 精确字节数 + 版本号核验无误（**免批量 SHA-256 与重解码**，`dao finish outputs[]` 仅列 1–4 终交付），整目录清零外置热区 `${LOCAL_WORK_ROOT}/active/<期号>/`；
  4. **同步删除离线审片软件中该期项目及其本地媒体池/波形播放缓存并实测确认 `0B` 残留**（严禁碰退役旧实例与其他在审工程）；跨队移交走 1s `stat` + `wake=true` 非阻塞两步异步交接（`shi-team-common`）。

### 四、用完回收表（谁起谁收，经 `dao_backfill` 登记）

| 工具 | 谁拉起 | 怎么关（先用自有方式） | 关后核对 |
| --- | --- | --- | --- |
| AE | 桌面/脚本拉起 | 脚本跑完关窗；崩溃框按 `qi-cards-and-charts`「AE 避崩与安全退出红线」收 | 无带窗 `AfterFX`（0 MB 僵尸写报告） |
| 达芬奇 | `resolve_guard.py` | 接口 `SaveProject()` 后 `Quit()` | 无 `Resolve` 进程 |
| 镜头库服务 | 桌面端 `broll-desktop` | AI 自起调 `POST /api/shutdown` 再交桌面端；长期建库记任务号/进度/界面停法 | `<services.broll_api>` 端口仅剩桌面端服务 |
| 离线审片工具 | 桌面端/本机配置拉起 | AI 临时实例调自有优雅停机接口（如 `POST /api/shutdown`），不手删锁文件 | 仅留正式审片实例或退净 |
| 本地配音服务 | 本机配置启动脚本 | 核全部调用者空闲后调对应停服脚本 | 端口关闭、显存/统一内存回落 |
| 出片链后台脚本 | 跨平台 Python 后台进程 | 等跑完不中途强杀（aerender/补帧在显卡） | 无遗留 ffmpeg/python 子进程 |

- **归档前必做优雅退出与核对**：验收/归档收尾前必须优雅退出自起重型工具——AE（先 `app.project.close(DO_NOT_SAVE_CHANGES)` + `app.quit()` 或 `osascript` quit，**严禁 `pkill -KILL`/`kill -9`**，详 `qi-cards-and-charts`）、DaVinci Resolve（`SaveProject()` 后 `Quit()`）、离线审片临时实例及渲染/配音子进程，再查进程清零（Adobe 官方常驻 `AdobeIPCBroker`/`CCXProcess`/`ACCFinderSync`/`crashpad_handler` 不算主程序未退）。

## 做到什么算好

- 交付包齐全且离线审片工程播当前版；审片工程仅含当期整片、换版留原批注且逐条有结论；QA 报告全、未碰其他在审工程、重软件进程全回收，归档后热区与审片软件本期项目及媒体池/波形缓存均实测 `0B` 残留。

## 为什么成立

单整片原地换片让批注与结论连续可追；离线审片优先消除跨网证书负担；谁起谁收防显存端口占死；归档连清审片软件媒体池杜绝数十 GB 隐性本地冗余。

## 什么现象说明它可能错了

- 换版丢旧批注：未原地换片；缺分轨回听：补频道交付清单；归档后磁盘仍被审片工具占满：漏清离线审片软件本期项目与媒体池/波形缓存。

## 来源与继承

- 挂 `shu-cutting` 下；v5–v12（`DAO-067/069` 等）固化单整片原地换片、2s GOP+faststart、BT.709 `nclx 1/1/1` 与 0B 清场；v13（`DAO-143`）去归档批量 SHA-256，改 `S8 PASS` 整包文件级只读流通态与先解锁再清理。
