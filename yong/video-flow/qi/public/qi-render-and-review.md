---
id: qi-render-and-review
layer: 器
mode: 固定
title: 渲染、交付与审片：母版 → 交付 mp4 → 本地纯白像素+帧框选审片台（原地换片、自动落盘）→ 归档清场
parent: [shu-cutting]
uses: [qi-timeline-assembly, qi-qa, fa-review-revision]
use_when: 出成片交付、建或更新离线审片工程、把自审问题和修订结论写进审片台、准备发布目录或归档清场时
not_when: 中间素材渲染（AE 用 aerender，见 qi-cards-and-charts）；发布上传（归用户）
problem_types: ["交付", "审片工程", "换版", "修订连续性", "发布目录", "进程回收"]
preconditions:
  - 时间线已在达芬奇装好（dv_build.py 能渲母版），跨平台封装脚本 post.py 与离线审片工具可用
  - 频道交付清单已定（具体审片软件、端口与本机连接配置见私有频道包与本机私配）
lifecycle: 在用
version: 14
derived_from: qi-render-and-review v13；v14 补 mode: 固定、升级对接本地纯白像素+帧框选审片台（review_desk/）、将终局归档下沉做法·三消除 high_na，并折入内置盘零写入硬红线
---
# qi-render-and-review 渲染、交付与审片

## 原则

- **内置盘零写入硬红线**：全部活跃工程、临时文件、缓存、媒体、审片缩略图/裁切图与渲染产物**必须严格落盘外置工作区 `${LOCAL_WORK_ROOT}`**（如 `${LOCAL_WORK_ROOT}/active/<期号>/`），**严禁向系统内置盘（`/`、`~`、`~/Library/Caches`、`/tmp`）写入任何非必要文件**，避 SMB 抖动与系统盘爆盘。
- **交付与双确认底线**：出成片即接入本地纯白审片台（或兼容离线审片工程，只给路径不算交付）；交付 H.264 MP4 强制 `-g 60 -keyint_min 60`（2s GOP）+ `-movflags +faststart` + BT.709 `nclx 1/1/1`；发布目录只放用户亲眼验收版本，**一切对外发布（成片/封面/文案含小改版 + 平台/日期/时段排期）须用户双确认，AI 质检通过≠对外放行**。
- **谁起谁收与 0B 归档清场**：优雅退出自起重软件（禁 `kill -9` 杀 AE），仅获终局 `S8 PASS` 喊「归档」后按做法·三整包落 `${MEDIA_ROOT}`（文件级只读 `0444`/`+R`、`exit 0`+精确字节数免批量 SHA-256）并清零外置热区与审片缓存至实测 `0B`；严禁触碰退役旧实例与其他在审工程。

## 执行清单

1. 在外置热区 `${LOCAL_WORK_ROOT}/active/<期号>/` 渲染并封装交付 H.264 MP4（`-g 60 -keyint_min 60 -movflags +faststart`、BT.709 `nclx 1/1/1`）后跑 QA，核查无任何临时文件/缓存/媒体写入内置盘（`/`、`~`、`~/Library/Caches`、`/tmp`）
2. 出成片即接入本地纯白像素+帧框选审片台（`qi/public/tools/review_desk/`，或兼容既有离线审片工程）：单整片建档复用、换版原地换片 `revision++` 保历史批注、自审与修订结论自动落盘 `review_annotations.json`/`state.json` 并读回核对（按需导出 `fix_manifest_v<N>.json`）
3. 将成片路径与审片台入口写入交付报告；严禁触碰退役旧实例与其他在审工程；发布目录只放用户亲眼验收版，一切对外上传/定时须经双确认
4. 优雅退出自起重型工具与审片临时实例（禁 `kill -9` 杀 AE）；仅获终局 `S8 PASS` 后按做法·三执行冷热归档与审片缓存清零至 `0B`

## AI 做不到的

成片验收及一切对外发布授权（成片/封面/文案含小改版 + 平台/日期/时段排期双确认，AI 质检通过≠对外放行）归用户；删除非缓存/非可重算正式原件由用户决定；不在自己登记里的进程挡路时列出来问用户。

## 做法

### 一、工具选择

| 工具 | 入口 | 什么时候选 |
| --- | --- | --- |
| 本地纯白像素+帧框选审片台 | `qi/public/tools/review_desk/server.py`（纯 stdlib + 纯白 HTML5） | 默认全题材审片（16:9 / 9:16 自适应，0 构建依赖） |
| 达芬奇交付 | 官方 Python 接口（`dv_build.py` 渲 ProRes 母版） | Track 1 复杂片默认 |
| 既有离线审片/装配台导出 | 本机桌面审片工具（具体选型见私有频道包） | 兼容既有离线审片工程 |
| `aerender` | 命令行 | 特效中间素材，非成片 |

### 二、交付产出与本地纯白审片台契约

1. **成片文件与 BT.709 流畅度编码**：`dv_build.py` 在外置热区 `${LOCAL_WORK_ROOT}/active/<期号>/tmp/` 渲母版 → `python3 post.py` 或 `${RUNTIME_ROOT}/tools/vtools_v1/deliver_encode.py` 转 `deliver/<交付名>.mp4` 并跑 QA（见 `qi-qa`）。
   - **H.264 MP4 硬契约**：`libx264`、`yuv420p`、`crf 16–17`、`preset medium`、`-g 60 -keyint_min 60`（2s GOP，禁默认 250 帧）、可配 `--threads`（默认 `2`，闲时按低载红线可至 `4–6`）、`aac_at 320k`（macOS）/ `aac 320k`（其他平台）、`-movflags +faststart`、`-map_metadata -1`，显式写死 **BT.709 limited (`nclx 1/1/1`)**（`colorprim=bt709:transfer=bt709:colormatrix=bt709:fullrange=off`）并由 `ffprobe` 回读验真。
   - **纯声音/时序返修快道**：若底片已调色且仅改旁白或局部时序，直接复用已调色 ProRes 母片做时序对齐与重封装（**零重启 Resolve、零云端消耗**）。
2. **本地纯白像素+帧框选审片台（`qi/public/tools/review_desk/`，兼容既有离线审片工程）**：
   - **启动与外置落盘**：`python3 review_desk/server.py --video <成片.mp4> --state-dir ${LOCAL_WORK_ROOT}/active/<期号>/review/desk/ [--media-root <目录>] [--fps 30] [--lan]`，默认仅监听 `127.0.0.1`（`--lan` 须验每会话一次性随机 Token，审完即关），所有缩略图/裁切图严格落 `--state-dir` 外置热区；
   - **单整片原地换片保批注**：审片台仅播当期一条音画合成整片；修订出新版走 `POST /api/swap-video` 或 `--swap <新成片.mp4>` 原地替换并记 `video_history[]`，`revision++`，**100% 保留历史批注**；
   - **自动落盘与 AI 批改包**：支持 `±1f/±10f` 步进、画面点标/矩形 `bbox`/区间标注、`1x/2x/4x` 像素化缩放+平移及音频波形峰值条；任意增删改原子写盘至 `review_annotations.json` 与 `state.json`（**0 复制弹窗**，标准 `category` 限 `content/visual/editing/text/audio/sync/technical`）；经 `GET /api/export-manifest` 或 `export_manifest.py` 导出带 1:1 框选裁切 PNG 的 `fix_manifest_v<N>.json` 供 AI 批量回修；
   - **实例隔离与静音规范**：正式实例与临时测试实例物理隔离，绝不碰退役旧版实例与其他在审工程；数据目录残留锁文件挪至 `_to_delete` 不手删；测试与预览一律静音；截屏只截目标窗口不截主屏；兼容既有离线审片软件时其专属路径与端口仅落私有频道包。

### 三、修订连续性与发布目录

- **修订连续性（可选引擎）**：记输入/参数/输出 SHA256；`python3 engine_root/framework/revision.py verify <assets.json> --root <工程>`、`compare <新> --root … --previous <旧>` 出受影响范围；`engine_root/tools/planning/review_bundle.py` 出关联审片说明（默认 `acceptance: pending`）；认可单个配音候选≠认可整片或授权发布。
- **发布目录与双确认**：发布目录仅放经用户**亲眼审片验收**的成片、封面与文案（验收绑版本；AI 质检通过≠对外放行），任何上传/定时（含小改版与排期）须用户双确认。
- **冷热归档清场（仅终局 `S8 PASS` 喊「归档」后四步，流通态 O(1) 操作）**：
  1. 成品包（最终 MP4 + 封面 + 文案，**整包绑定同一 `R*` 回执，改任一配套文件即退回生产态**）落盘严格位于任何 Git worktree 之外的 `${MEDIA_ROOT}/发布/<栏目>/<期号>/`（按 `<ver>_<R号>` 版本目录隔离），设文件级只读（POSIX `chmod 0444` / Win11 `attrib +R`，禁目录 `chmod a-w`/`chflags uchg`/`chattr +i`），退役清理先 `chmod -R u+w` / `attrib -R /S /D`；
  2. 2–4 GB 精简底稿落盘 `${MEDIA_ROOT}/视频制作库/<栏目>/各期工程/<期号>/`（禁拷几十 GB 可重算 `clips_v*` / `*_ungraded_master.mov` / `resolve_graded_master*.mov`，禁建野生目录）；
  3. 凭 `exit 0` + 精确字节数 + 版本号核验无误（**免批量 SHA-256 与重解码**，`dao finish outputs[]` 仅列 1–4 终交付），整目录清零外置热区 `${LOCAL_WORK_ROOT}/active/<期号>/`；
  4. **同步执行 `server.py --cleanup-cache --state-dir <review/desk/>` 清零 `thumbs/` 与 `crops/` 至实测 `0B`（仅随精简底稿留 `<50 KB` 的 `review_annotations.json`），若启用既有离线审片软件亦同步删除本期项目及本地媒体池/波形缓存并实测 `0B` 残留**（严禁碰退役旧实例与其他在审工程）；跨队移交走 1s `stat` + `wake=true` 非阻塞两步异步交接（`shi-team-common`）。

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

- 挂 `shu-cutting` 下；v5–v12（`DAO-067/069` 等）固化单整片原地换片、2s GOP+faststart、BT.709 `nclx 1/1/1` 与 0B 清场；v13（`DAO-143`）去归档批量 SHA-256；v14 升级对接本地纯白像素+帧框选审片台（`review_desk/`）、收敛清单并折入内置盘零写入硬红线。
