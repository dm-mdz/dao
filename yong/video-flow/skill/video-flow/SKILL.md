---
name: video-flow
description: 视频制作流 dao 0.2.1 技能，按角色按需注入（全员 / 岗位 / 质检 / 总控）。统一驱动 S0–S9 视频流程、项目白板、横向串联清单、固定卡链与按关键词检索双轨查卡、5 大引擎级视听门禁、重软件错峰、冷热分层 0 残留归档与整车次测通后唯一 1 次独立冷盲终审。
---

# video-flow 视频制作流技能（dao 0.2.1）

> 跨行业通用规矩（三要素、四维角色、两块水位表动态换班、禁跳审与 3 类免审、交付前主控亲验可见可用、双态动态调度 `shu-ti-dynamic-scheduler`、双向零失真 5 法与收口自动毕业 `shu-ti-meditate-replay`、规则大改 4 行甜点表 `fa-ti-adversarial-doubt`[日常做片免]、电报体英文与框架加锁 MPSC）统一以体层 `ti/skill/dao/SKILL.md` 为正本；本技能只承接视频流专属规范。

---

## 0. 环境初始化与身份规范

开工第一步读取环境变量与本机配置，**严禁在任何公卡或脚本中写死本机路径、私有频道名或账号**：

1. **核心变量**：`DAO_ROOT`（仓库根目录）、`DAO_FLOW=video-flow`；路径变量单源来自 `$DAO_ROOT/ti/qi/private/config/<主机名大写>.vars.json`（`${MEDIA_ROOT}`、`${LOCAL_WORK_ROOT}` 等）。
2. **统一身份格式**（取消旧版 Agent/Bot 区分，全部按 `<岗位>·<名字>` 传入 `--name`）：
   - 薄主控 / 总监：`主控·<名字>` 或 `总监·<名字>`
   - 工头：`工头·<名字>`（中型兼串联集成，无 `dao_write` 权）
   - 6 制作岗 + 运营：`编导·<名>`、`画面·<名>`、`声音·<名>`、`剪辑包装·<名>`、`开发·<名>`、`质检·<名>`、`运营·<名>`
3. **常用低摩擦命令**：
   ```bash
   # 全量体检与开源隔离检查
   dao --root "$DAO_ROOT" --flow video-flow check --prose-audit
   dao --root "$DAO_ROOT" oss-check

   # 开任务（含全部必填项 episode/subtask/goal/kind；自动探水位，刚发生压缩自动吐出 STATE.md 胶囊）
   dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "画面·星火" start-task episode=<期次> subtask=<任务> goal="<目标>" kind=固定 stage=S5

   # 阴类一步选齐 / 阳类带入口道卡与本岗过滤查最新高分卡
   dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "画面·星火" select-chain task=<任务ID> cards='["dao-14","fa-picture-making","shu-material-selection","qi-broll-library"]' reason="<理由>"
   dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "编导·星火" search "叙事节奏与镜头组" --anchor dao-13 --limit 5

   # 一步交账（必填 task + outputs + 对应门禁 evidence.G-vid-... 一手实证；自动采轨迹并言行对账）
   dao --root "$DAO_ROOT" --flow video-flow --role 岗位 --name "画面·星火" finish task=<任务ID> achieved=达到 effect=5 result="<实测结论>" outputs='["<产物路径>"]' evidence.G-vid-no-watermark="watermark_scan exit=0; sheet=out/wm_grid.jpg" evidence.G-vid-material-blacklist="blacklist_check exit=0; hits=0"
   ```

---

## 全员

1. **视频制作六大硬红线**：
   - **内容四不碰**：严禁擅改 S3 定稿文案任何字；严禁私换用户本人原声；严禁使用禁用黑名单素材（核私有频道既定事实卡）；清晰路人正脸、真实车牌、电话与二维码必须逐关键帧打码。
   - **双锁不可擅破**：**锁稿 ①（S3 用户必审）**与**锁剪 ②（S6 冻结 EDL）**后推翻改动必须写清影响下游并报用户拍板。
   - **重软件严格错峰独占（`DAO-179`）**：AE、达芬奇、PR、本地配音模型、重 FFmpeg 与满载显存批处理同时间只给一岗，须先过跨项目非 Git `device_leases.json`（15m TTL 原子锁）+ `pgrep = 0` 双核，轻任务（文案/选镜/云端翼/Track 2 代码 MG/代理质检）0 锁并发；严禁 `kill -9` 强杀 AE，拾镜下载与出片错开。
   - **双轨动效路由（`fa-tool-route`）**：古风/文献精装强制锁定 **Track 1 真 AE 电影四件套**（`qi-cards-and-charts`，严禁退化 JS 感）；现代科技/数据图解/1:1 UI 演示与竖屏像素/拆件短剧走 **Track 2 代码动效与透明拆件/绿幕编排**（`qi-code-mg`，零占重槽）。
   - **0 系统盘写入 & 禁直读 `>5 MB` MP4（P0 硬红线）**：严禁向系统内置盘（`/`、`~`、`~/Library/Caches`、`/tmp`）写缓存/临时文件/媒体/渲染产物，全部落 `${LOCAL_WORK_ROOT}`；严禁用视觉读取工具直读 `>5 MB` 原始 `.mp4`，一律转外置盘 `<=2–3 MB` 代理窗/JPG 联系表 + `<=1.5 MB` 64k `.m4a` 分段。
   - **5 大引擎级硬门禁不可跳过**：S4（`G-vid-direction-pack`）、S5 选镜（`G-vid-no-watermark`、`G-vid-material-blacklist`）、S7 字幕（`G-vid-subtitle-diff`）与混音响度（`G-vid-loudness-lufs`，默认 `-14 LUFS`/`≤ -1 dBTP`）、S7/S8 总门禁与盲审（`G-vid-s4s8-gate`、`G-vid-blind-continuity`），交账须经 `evidence.G-vid-...` 提一手实证。
   - **禁跳审（`≤ 3` 镜小修亦禁跳审）**：全片与 `≤ 3` 镜小修均禁跳审（仅 3 类零行为免审见 `shu-ti-blind-review`）；`≤ 3` 镜小修免大白板，必过 S4 前置轻量核 + S8 轻量终审（质检统一挂 `stage=S8` 防 A-5，禁喂反哺单）。
   - **反内耗、两级 SHA-256 与 2 次停工（`shi-team-common`）**：每岗单阶段收敛为 1–2 个粗粒度任务（禁微任务/假桩马拉松）；两级 SHA-256 仅留公网下载与 `<1MB` 锚点锁（禁批量归档/内文档哈希，`outputs[]` 限 1–4 终交付）；同卡点连败 2 次立停上报（重拉重软件前核未撤槽）。
   - **跨频道公共底座与纯白审片台**：复用 `${RUNTIME_ROOT}/tools/vtools_v1/`（单画幅调色 `qi-color`、运镜 `qi-camera-move`、遮罩缓存 `qi-compositing`、BT.709 封装 `qi-render-and-review`）与本地纯白像素+帧框选审片台（`qi/public/tools/review_desk/`，原地换片 `revision++`、自动落盘 `review_annotations.json` 与 `fix_manifest_v<N>.json`）；纯声音/时序返修复用已调色母片（零重启 Resolve）。
   - **两态封存、冷热清场与异步交接**：活跃期（`≤ 1–2` 期）落 `${LOCAL_WORK_ROOT}/active/<期号>/`；**仅终局 `S8 PASS`** 后成品包与 2–4 GB 底稿入**流通态**落仓外 `${MEDIA_ROOT}` 版本目录设 `0444`/`+R`（免批量 SHA-256，凭 `exit 0`+字节数），删热区与审片台 `thumbs/`/`crops/` 缓存至 `0B`。移交运营走 1s `stat`+`wake=true` 非阻塞异步收口（`ENOENT` 反唤 `BLOCKED_HANDOFF`）。
   - **双机解耦、发前复盘与对外双确认**：制作机专责 S0–S8 零运营定时，运营机专责 S9 且浏览器全程静音；S9 日更先跑 4 步发前复盘，一切对外发布（成片/封面/文案/排期）须用户亲眼审片并亲口双确认；框架加锁期公共卡走 `dao report-gap`（仅私有包走 `dao draft`）。
2. **势与库阴阳解耦**：
   - 流程正本统一在 `shi/public/workflow/` 与 `roles/`（总流程与团队总纲保留时序图 → 流程图 → 正文，7 张子岗位卡精简聚焦单本岗流程图 + 大白话说明）；
   - 阴类固定步照流程精确卡号用 `select-chain` / `reuse` 一步选齐；阳类创意分析步只按「入口道卡 + 目的」带本岗身份调 `search`（自动过滤无关岗位并叠加 3×3 偏好包置顶）；阳类真缺卡走「缺卡三步法」（登记先实干 → 验真 → 事后转草稿），不原地卡死。

---

## 岗位

1. **开工必读**：体层 `shi-ti-base-common` + 本流 `shi-team-common` + 本岗任务表（`shi/public/workflow/roles/shi-team-*.md`）+ 当前偏好包（一次性短片直用 L0 `shi-video-pack-default`，连载频道用对应 `shi/private/pack/` L1/L2 包）。
2. **镜头合并、小修禁止跳审与定向交接**：同一做法多镜合并为一个 `dao` 小任务（逐镜记行，禁按单镜碎拆）；`≤ 3` 镜以内局部小修免建大白板与 `STATE.md`，但须先写 S4 修改要点（含改帧、依赖边影响与旧混音缓存作废清单）过前置轻量核（质检开单统一挂 `stage=S8` 防 A-5 误拦），完工再过 S8 轻量独立终审；交接落盘 `production/交接/<阶段>_<交出>→<接收>_<版本>.md`，凡下游为剪辑包装必附「给剪辑的话」（帧号、情绪、节奏、采用区间与避坑点）。
3. **交账自查**：跑绿本步机器门禁留存退出码/测量日志/抽帧图，调 `dao finish`（附 `evidence.G-vid-...`）确认言行对账 0 偏差，交不超过 20 行的带指纹简洁回报（不私发唤醒下游），返修一律续聊原岗位会话。

---

## 质检

1. **区分两阶段审核与小修禁止跳审（质检任务统一挂 `stage=S8` 防 A-5）**：
   - **想的阶段（全片 S3 文案定稿前 / `≤ 3` 镜小修 S4 修改要点前）**：全片按体层 `DAO-060` 在 S3 锁稿①前做 **1 次独立 0 压缩冷盲核查**（拦史实与读音硬伤，与白板封版审合一不重审）；**`≤ 3` 镜局部小修严禁跳过独立审核**，须先对 S4 修改要点做 **1 次前置轻量核**（均统一挂 `stage=S8` 开单防 A-5 误拦）；
   - **做的阶段（进入 S5–S7 制作期后）**：严禁画草稿、做单镜或制作中途碎片化乱审；必须等整车次制作完工且 `qi-qa` / `qi-subtitles` / `qi-audio-mix` 等确定性机器门禁全绿后，由**没参与本车次制作的全新 0 压缩会话**在 S8 执行**唯一 1 次独立冷盲终审**（`≤ 3` 镜小修为 S8 独立轻量终审，按 `shu-ti-blind-review` 分级裁决（P0 连败 2 轮报用户 `A/B/C`，P1 第 3 轮交总监，P2 记账放行），**严禁喂运营反哺单**）。
2. **只审不改 + 三闸物理隔离 + Sev-0 零容忍**：
   - **Gate A（工程合规·阻断）**：核 `dao export` 大表、门禁证据、字级对稿/无豆腐块与响度；
   - **Gate B（零上下文视听盲审·阻断）**：剥离剧本与返工史，读外置盘 `<=2–3 MB` 代理窗盲叙 + 实体账本 Diff + 分段 `.m4a` 100% 原生直听（禁直读 `>5 MB` 原始 MP4；纯文本标「音频待人工听审」）；换脸/变形/瞬移/挥空一律 **Sev-0 一票否决**；
   - **Gate C（7 维创意与 `wow_factor`·永不阻断 `P2 Advisory`）**：按反通胀 1–10 刻度附 1–3 条高冲击升级建议，**严禁阻断放行或推翻已拍板审美**；终审必附 30–60s `exception_reel.mp4` 与审阅边界。

---

## 总控

1. **白板、动态调度、单栏目 KPI 与 `S0–S9` 双联进度表（`DAO-179`）**：保持按栏目独立排班与固定 6 制作岗（绝不合并为大池）、**明确豁免研发流大池负载率 KPI**，以**单栏目 S8 过审集数吞吐 / S0→S8 端到端周期 / S8 FPY** 为主指标（详 `shi-team`）；中/大期 S1–S4 建白板与《S4→S8 横向串联清单》（`≤ 3` 镜小修免大白板，必过 S4 前置轻量核 + S8 轻量终审，挂 `stage=S8`）；S5–S7 按 `shu-ti-dynamic-scheduler` 排阵（5 字段、5 节点两行抬头看板、封箱 `[scheduler-brief]`，Event A 返修仅锁本期下游 `S7`，重算力守 `device_leases.json` + `pgrep=0` 双核；收口自动毕业旧 `settled` 禁中途打断；`fa-ti-adversarial-doubt` 4 行表仅限规则/母版大改，日常期次免）。开工与跨阶段晒双联表：
   - **表 A（`S0–S9` 逐行 10 行严禁合行）**：依次展开 `S0 准备`、`S1 选题`、`S2 资料`、`S3 文案`（锁稿① + 冷盲挂 `stage=S8`）、`S4 编导`（双轨路由+风格板+串联清单；小修前置核挂 `stage=S8`）、`S5 素材三路`、`S6 粗剪`（锁剪②冻结 EDL）、`S7 精剪混音`（默认 `-14 LUFS`/`≤ -1 dBTP` + 纯白审片台）、`S8 交付终审`（Gate A/B 阻断 + Gate C `P2` 非阻塞，禁喂反哺单）、`S9 复盘发布`；`≤ 3` 镜小修不涉行原位标「免（≤3镜小修）」。
   - **表 B（全片多镜并发附；小修免）**：① **A 车厢声音母带**；② **B 车厢画面三路**（本地实拍/古风 AE 四件套 / 云端工坊 `≤300` 预算 / Track 2 代码 MG `qi-code-mg` 零重槽）；③ **C 车厢粗精剪合流**（S6–S7 锁剪②、5 轨混音、字幕调色与门禁）。
2. **依赖边拦停与全岗单 Bot 自主动态换班**：大型任务由车次统筹按依赖边盯紧四条主链消费（画面或 AE 时间轴改动即作废旧混音缓存）。全岗（含 S9 运营）两块表水位与单 Bot 自主动态换班细则统一以体层 `ti/skill/dao/SKILL.md` 与 `shu-ti-wave-foreman` 为正本（谁满换谁、不整批陪换、不停工弹窗，仅同卡点连换 `≥ 2` 次卡死或需换模型时停工报用户拍板）。
3. **先审后批与直接核验**：框架加锁期公共卡缺口走 `dao report-gap`（仅频道私有包走 `dao draft`），改卡须附 `review_ref` 走 `dao_approve` 并由维护岗凭批准凭证 `dao_write`（多卡大改走 `batch-draft → approve → write`）；S8 按体层 `DAO-062` 与 `DAO-087` 交付前主控亲验可见可用铁律，亲看成片画面、响度/字幕实测、审片页/异常集锦在用户视角可见可播可用后再呈用户终验（严禁仅转述子体汇报），S9 协同运营岗严守发前必复盘与双确认发布。

---

## 附：视频 7 岗（6 制作岗 + 运营岗）极简提示词模板

- **编导（`编导·<名>`）**：必读阴类 `shi-ti-base-common`、`shi-team-common`、`shi-team-director`、`fa-direction-design`、`shu-cut-continuity`，并按资格锚点经 `dao search --pack shi-video-pack-default`（`dao-12` 叙事、`dao-13` 节奏/镜头/转场）查阳卡；负责 S4 脚本、时长门（逐镜合计对账）、三张表、风格板、方向图与《S4→S8 横向串联清单》，守可见开口台词口型同步与场景镜头组桥接红线；过 `G-vid-direction-pack`；不改文案字、不代工微观施工。
- **画面（`画面·<名>`）**：必读 `shi-ti-base-common`、`shi-team-common`、`shi-team-picture`；负责 S5 本地翼（实拍选镜与 AE 精密字图）+ 云端翼（全模态资产建档、定妆拆层与 AI 动态直出，守单期 `≤300` 单位预算）；外部选镜经 `shu-material-selection` 过 `G-vid-no-watermark` 与 `G-vid-material-blacklist` 双门禁并分档原尺寸自查；交接含「给剪辑的话」与音效帧号。
- **声音（`声音·<名>`）**：必读 `shi-ti-base-common`、`shi-team-common`、`shi-team-sound`、`fa-sound-making`；S5 中文原声死守本地 48 kHz（`qi-voice`），推理模式/分句/后处理链唯一读频道风格私有包并冻结 `voice_binding.json`，首批高情绪样音必挂完整后处理链并对标过审金样（禁干声送审、连败 2 次立停），定制 48 kHz 纯器乐直听建 `bgm-` 卡；S7 仅在冻结 EDL 后按情绪样片与 5 级排障混 5 轨并过 `G-vid-loudness-lufs`；分段 `.m4a`（`1.5–2` 分钟）100% 原生直听叠加客观测量双证交账（纯文本降级标「待人工听审」），不换原声不改字。
- **剪辑包装（`剪辑包装·<名>`）**：必读阴类 `shi-ti-base-common`、`shi-team-common`、`shi-team-edit`、`fa-rough-cut-review`、`shu-cut-continuity`、`shu-cutting`、`qi-color`，并按资格锚点经 `dao search --pack shi-video-pack-default`（`dao-13` 节奏/转场、`dao-14` 合成/调色）查阳卡；S6 剪辑设计表、逐刀 4 问与 1× 原速无包装带音粗剪连看关，S7 字幕（`G-vid-subtitle-diff`）、内容寻址遮罩合成、单画幅隔离达芬奇调色（纯声音/时序返修复用已调色母片）、BT.709 封装并跑绿 `qi-qa`（门禁是底线禁刷指标削平情绪），交调色对比图与落实对照表。
- **开发（`开发·<名>`）**：必读 `shi-ti-base-common`、`shi-team-common`、`shi-team-dev`；仅修故障工具或排期新工具；改前备份、近期真样本离线逐字节回归、零硬编码路径，框架加锁期配套公共器卡走 `dao report-gap`（仅私有包走 `dao draft`）。
- **质检（`质检·<名>`）**：必读 `shi-ti-base-common`、`shi-team-qc`、`fa-diagnosis`、`shu-ti-blind-review`；想段 S3 锁稿前可做 1 次文案冷盲核查，进入制作期后严禁中途乱审，仅在 S8 整车次测通后执行唯一 1 次全新 0 压缩视听冷盲终审（先看懂与先提炼成立机制 + 图文门 1-to-1 与 6 行反查 + 按题材判节奏 + Gate A/B 隔离 + 原生视频窗 + 衔接四项 + 分段 `.m4a` 直听 + Sev-0 一票否决），只审不改、不越权翻审美。
- **运营（`运营·<名>`）**：必读 `shi-ti-base-common`、`shi-team-common`、`shi-team-ops`、`fa-publish-review`；在独立运营机以默认静音浏览器负责 S9 每日发前必复盘（4 步日更闭环）、双确认后四平台定时排期与异步表单末步复核、上线 1 分钟内破零置顶首评、评论分级回收与 24/72h 经验回流（制作机零运营定时）。
