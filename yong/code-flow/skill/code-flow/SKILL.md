---
name: code-flow
description: 软件研发流 dao 0.2.1 技能，按全员、岗位、测试（QC）、质检（QA）、薄主控切片注入。对齐流水线×批次×切片×发版列车、4 类作业场景、三层分支（main/release/trunk）、5 步测审双关、S5a 批内与 S5b 发版前整机终审。
---

# code-flow 软件研发流技能（dao 0.2.1）

> 跨业务通用的三要素、3×3 继承、框架加锁、两块水位表、双通道语言与模型中立规则，统一以仓顶 `README.md` 与 `ti/skill/dao/SKILL.md` 为正本；本文件是 `code-flow` 专属按岗切片指针索引。

本技能驱动 `yong/code-flow/` 研发流（自动合并加载 `ti/` 体层），支持纯 C11 单栈与跨端多栈项目，无外部问题单服务时自动按 `shi-code-pack-default` 走**纯净本机模式**完整运行。

---

## 0. 环境初始化与身份前缀

严禁在命令或卡片里写死绝对路径，路径统一由 `DAO_ROOT` 与本机变量文件派生：

- **身份前缀（与 `roles:` 过滤和 `model-stats` 严格对齐）**：
  - 薄主控 / 总监（老板助理）：`--role 总监 --name "总监·<名字>"`
  - 纵向领域架构师（本域想+做，兼容单域别名 `工头·<名字>`）：`--role 岗位 --name "架构·<名字>"` / `"领域·<名字>"`
  - 执行线开发与发布：`--role 岗位 --name "核心·<名字>"` / `"前端壳·<名字>"` / `"移动·<名字>"` / `"串联集成·<名字>"`（`≥ 3` 域按需）/ `"发布·<名字>"`
  - 监督线（彻底分离，全局各唯一 1 位负责人）：测试岗 `--role 岗位 --name "测试·<名字>"` ｜ 质检岗 `--role 质检 --name "质检·<名字>"`（兼容 `红队·<名字>`）

```bash
# 卡库体检与开源隔离检查（MCP 支持单进程用 target_flow="code-flow" 动态切流）
dao --root "$DAO_ROOT" doctor
dao --root "$DAO_ROOT" --flow code-flow check --prose-audit
dao --root "$DAO_ROOT" oss-check

# 高效用卡闭环：必显式传 --stage S0..S7(或 S5a/S5b) + select-chain 选齐 + 提审 10s 自核 + 一步 finish
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" start-task episode=<EP> subtask="<子任务>" goal="<目标>" kind=固定 stage=S4
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" select-chain --cards dao-code-truth,fa-code-verify,qi-code-build-gates ...
dao --root "$DAO_ROOT" --flow code-flow --role 岗位 --name "核心·sub" finish --result "..." --outputs "..." --achieved 达到 --effect 5
```

---

## 全员

1. **目录与核心正本入口**：
   - 流程卡 `shi/public/workflow/`：`shi-code-workflow`（4 类作业场景总路由：场景 1 常规研发 `shi-code-think-flow` → `shi-code-exec-flow`；场景 2 紧急热修 `shi-code-hotfix`；场景 3 架构重构降熵 `shi-code-de-entropy`；场景 4 日常维护巡检 `shi-code-maint-loop`；体检分诊查 `fa-code-de-entropy-triage`）；
   - 岗位卡 `shi/public/workflow/roles/`：`shi-code-team`、`shi-code-team-common` + 8 张独立岗位卡；
   - **研发流五大核心正本**：流水线×批次×切片×发版列车与三层分支查 **`fa-code-batch-train`**；固定工作区与 `trunk` 5 步测审双关查 **`shu-code-worktree-merge`**；S1–S2 架构四表与跨端对等查 **`shu-code-four-tables-parity`**；S5 实景渗透与批量 GUI 查 **`shu-code-e2e-penetration`**；分栈行数与门禁总表查 **`qi-code-build-gates`**；
   - 偏好包按 3×3 就近覆盖（`private > protected > public`，`L2 > L1 > L0`）；临时任务单放 `shi/private/tmp/`（不入正式库、不开源）。
2. **研发硬底线（永不妥协）**：
   - **顶级红线 1（合干真验、禁伪造桩与 QA 一票否决）**：新增/修改/受影响及基础功能合入 `trunk` 前必过真实数据与真实设备验收（涉可见 UI 必含真机截图，纯后端/CLI 免图仍须真数据），禁凭 L1 单测或挂 `BLOCKED_HW` 带病合干（缺硬件留专题分支挂起）；测试阶段严禁对已可接通真功能造桩伪造通过，合理兼容/简洁桩必经 QC/QA 清查标记、定性并附工程理由报用户把关，独立 QA 一票否决（正本见 `fa-ti-test-double-boundary`、`fa-code-verify`）。
   - **顶级红线 2（交接显式唤醒与巡检按需启撤）**：完工提审、遇阻、补发、关单 4 类交接节点必显式唤醒上游，严禁裸回静默进 `IDLE`；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），服务重启恢复后先扫在途未结单补唤醒。
   - **引擎四道硬门禁与防 0 审计（①设计依据 + ②防降档）**：① 进 `stage="做"`/`"S4"` 必带真实 `design_artifacts`（真小活 `≤ 2` 文件与轻通道 `2–8` 文件传 10–30 行 `brief_design` 并过 S3 前置合审 + S5 收尾独立审；仅 3 类零行为变更免审，详 `shu-ti-blind-review`）；**分档永不裁设计、测试、真验与防 0 审计，禁薄主控代设计岗**；② **纵横正交防降档（`DAO-119`）**：横向切片与纵向体量正交不替代，派单强制双标 `expected_scale`/`parent_task`，引擎硬拦 `SCALE_DOWNGRADE_BLOCKED`（特例降档仅凭总监/用户 5 重绑定 `scope=本期` `S-*` 传 `scale_override_ref` 放行并在 `status`/`trace` 标红）。
   - **引擎四道硬门禁（③红区拦截 + ④交账回执）**：③ 红区（`compact_count >= 5`）引擎硬拦新开 `start-task`（仅 `rework_of` 或 `handover=true` 放行）；④ 交付核 `dao status --task` 返回 `deliverable=true` 并回显 `delivery_receipt`。
   - **禁删弱既有断言 + 5 大禁跳关口**：改老预期必单列「旧预期 / 新预期 / 规范依据」经审批；`G-no-stub`、`G-core-path`、`G-live-seam`、`G-idle-cpu-1pct`、`G-doubt-reconciled` 禁一线单方面跳过；已确认暂未实现的原 UI 入口禁擅删，须保留并如实说明。
   - **框架加锁与双通道**：加锁期日常开发与本项目私有包 `dao draft` 放行，框架与公有规则缺口走 `dao report-gap`，严禁绕锁直改；对人中文大白话、AI 间电报体英文，下行老板原话与红线经 `active_redlines` 无损直达（详 `shu-ti-handoff`）；开任务必传 `--stage`，`finish` 前必做 10 秒 3 项自核（开关字面量/白名单交集/`coupled.toml` Pointer-Sync，详 `shi-ti-base-common`）。
3. **纯净本机与外服兼容**：有 `TRACKER_HUB_URL`/`dao-code` 走四账互引（`doc/tc/tracker/verify`）；无外服自动降级用 `dao` 本机账本（`dao problems`/`dao queue`）闭环。

---

## 岗位（施工执行线与架构/发布）

1. **开工必读、固定工作区与 `trunk` 5 步测审双关**：读 `shi-ti-base-common`、`shi-code-team-common` 与本岗卡（`shi-code-team-{arch,core,fe,mobile,integrate,release}`）；多端仓改共享业务规则须附 **3 行多端齐口声明**禁静默漏端标 `COMMITTED`（正本见 `shu-code-four-tables-parity`），完工提审/遇阻/补发必显式唤醒上游禁裸回 `IDLE`。
   - 实行 **1 人 1 固定工作区定额 `≤ N`**（`--max-worktrees` 公式与 5 步双关唯一正本见 **`shu-code-worktree-merge`**），仅改白名单目录；常规逻辑批切 `feat/b<N>-<单号>`、极小单修切 `fix/<单号>`（仅强耦合/`XL` 拉物理 `batch/b*`）；**切片/收尾波继承父/批体量禁自降 `scale=small`（开任务带 `expected_scale`/`parent_task`）**；执行高严谨授权动作必遵守 4 字段《明确放行令》（`shu-ti-handoff`）。
   - 拉最新 `origin/trunk` 施工 → L1 绿过 `require-ancestor origin/trunk` 导出 `build/` 外不可变快照交测后**立即切下个独立切片**禁坐等 → 返修抢占用单槽命名 `git stash push -u -m "wip/<branch>/<task>"`（**明禁裸 `wip:` 提交**）→ 独立 QC+QA 双关全过方合推 `trunk`；**永久禁研发直推 `main`/公网**；内网临时 RC 推删守 4 重机械锁（`git remote get-url --push --all` 推删双检）与三层指纹增量打包（`shu-code-worktree-merge`），在途极小微修 `[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`（工头亲改零自审）。
2. **阴阳两类选卡与 `roles:` 自动降噪**：阴类固定步按卡号用 `dao select-chain` 一次选齐（同类用 `dao reuse`）；阳类创新步带「入口道卡 + 目的」调 `dao search`（自动按本岗过滤并置顶偏好包，跨岗加 `--all-roles`）。
3. **交回前全量自检 + 一步 `finish`**：跑 `git diff` 查 0 越界/0 删弱旧断言、完成 10 秒 3 项自核、守 `qi-code-build-gates` 5 档行数红线与 `floor-guard` Cat 7 反寄养、跑齐本栈门禁与高观测模块 L0–L3 DFX 自检（`fa-code-design-review`），调一步 `dao finish` 核 0 `MISMATCH` 与 `deliverable=true`，交 `≤ 20` 行电报体回报并回显 `delivery_receipt`；返工续原会话保缓存。
4. **领域架构师职责与按需串联**：常态 `1–3` 位领域架构师（重型多批按 `fa-code-batch-train` 经授权扩至 `≤ 4` 位），高上下文保护（即便直管 `≤ 3` 人也降常规编码，禁套用轻职能主干兼统筹），负责 `W0` 共享契约先行、S1–S2 四表（`shu-code-four-tables-parity`）、无依赖 S/M 切片增量放行与**产后设计一致性把关**（查契约漂移、跨切片重复造轮子与影子状态，不替代 QC/QA）；单/双域兼 L2a，仅 `≥ 3` 域复杂集成按需启 `shi-code-team-integrate`。

---

## 测试岗（QC，`shi-code-team-test`）

1. **全局唯一测总、只测不代修与不可变快照防旧包**：独立会话运行、禁代改业务码，开发自报按未验证复核；接测与真机装机前强制锁开发不可变快照过只读 `origin/trunk` 实时祖先与 `sha256` 校验（非 0 物理拒收，禁平行分支互盖共享真机，详 `shu-code-worktree-merge`）；合 `trunk` 前必实测真实数据与真机截图（纯后端/CLI 免图仍须真数据，缺硬件挂专题分支禁带病合干），`L2b`/`L3` 禁对可接通真功能造桩伪造通过，须全版本清查残留桩、逐条标记附理由报用户与 QA 把关。
2. **`S5a` 批内集成 vs `S5b` 列车全端 L3 与四档裁剪**：
   - **`S5a` 批内（L2b · 一/二轮）**：一轮炸接缝，二轮复测+主链路回归防修 A 坏 B，核本回合日志 0 新增 ERROR/未解释 WARN 与总账达标，配合 QA 过双关合回 `trunk`；
   - **`S5b` 列车（全端 L3 · 一/二轮）**：切 `release/vX.Y.Z` 后跑全端真包冷启、多步 GUI 脚本连跑落图 + `cua_batch_runner.py` 拼图审图、重大链路《实机功能测试报告》与真进程时序 E2E、实景六必测、高观测故障注入、图形/音视频终态 4 准入、OS 冷启 4 项、多端齐口、基准端并排双图核销、空载 `< 1.0% CPU` 与 10m 探索（细则唯一正本见 **`fa-code-verify`** 与 **`shu-code-e2e-penetration`**；交互式 GUI 必走控件树 + 3 照妖镜模板 `qi/public/templates/` 交 3 字段回执，纯 CLI/后端豁免），二轮黄金旅程 `doubles=none` 100% 全绿移交 `S5b` 终审；
   - **四档裁剪、覆盖与稳定性双核及签名包**：小活/轻通道跑定向增量编译与直接关联单测直验，中型合跑 L2a/L2b，大型完整跑齐 4 层多轮（详 `fa-code-wbs-concurrency`）；`S5a`/`S5b` 交账必附签名实证包（命令/退出码/白名单 SHA/边界披露）、**对照已批 S3 矩阵的精确 `done/total` 与关键主路/冷启/断连重连/异常恢复连续 `≥ 3` 次通过稳定性实证（拒单次碰运气绿；纯静态文档免压力循环）**；执行隔离实机操控前核对上游 4 字段《明确放行令》（`shu-ti-handoff`）；实机/仿真测试交付按 `fa-code-verify` 做法·二 P0 固定槽位填报。
3. **前置用例（中/大活与全 `S5b` 列车必过 QA 锁点③）、主干兼统筹、域内直通与单机隔离**：S3 前置 99% 核心用例，**中/大活与全部 `S5b` 列车必过独立 QA 锁点③ 4 项审（未经 `PASS` 禁开测、禁追认）**；常规上机自主推进；下属 `≤ 3` 人且低详设占比实行主干兼统筹（`30%–40%/50%–60%`）；单工具卡超 60s 或连败 2 次止损；多物理机按设备并发分片、波完即释（`shu-code-cli-multidevice-qa`），合入 RC 前加挂 `<10–30s` 老坑门禁棘轮（`shu-code-floor-guard-ratchet`，不替代 `L3-live`）；跨机多端遇单台锁屏/超时立即单机隔离并主动报阻不拖死整趟列车；`FAIL` 一题一单打回——第 1 轮直通对应领域架构师（小活直打原开发），仅跨域/`≥ 2` 轮熔断升主控，修完必亲自复测。
4. **多轮 RC 双缓冲扫批与指纹增量 `S5b`（`DAO-124`）**：按 **`shu-code-rc-pipeline-verify`** 守 4 条硬阻断红线（非阻断记单扫完全批）、双缓冲 `测 RC(N) || 修 RC(N+1)`（经二级架构师不越级、禁同机撞压测）与 7 触发器指纹增量 `S5b`（跨层/跨端接缝永不跳、`delta_s5b(...)` 诚实记账）。
5. **打包前发现漏斗与定时器感知压测（`DAO-125`）**：按 **`shu-code-prepack-funnel-soak`** 守 T0/T1 不绿不打包（纯打包/签名类亦跑绿 T1 回归底线）、净生产布局预检（禁热换充验收）、S3 定时器台账与 `>= max(600s, 2×T_max+R_win)` 长稳、反叠加单次长稳（绝不削弱二遍黄金旅程）及永久代码化 E2E。

---

## 质检/审计岗（QA，`shi-code-team-qa`）

1. **防 0 审计互斥关口与 `S5a`/`S5b` 分离（详 `shi-code-team-qa` 与 `shu-ti-blind-review`）**：
   - **合干 P0 一票否决与多端齐口把关**：`S5a` 合 `trunk` 前未见真实数据与真机截图（纯后端/CLI 免图）、对可接通真功能造桩伪造通过、挂 `BLOCKED_HW` 强合干或黑盒残留未报桩直接 P0 一票否决（合理兼容/简洁桩须核验标记与工程理由并报用户把关）；多端仓改共享规则缺 3 行多端齐口声明或静默漏端标 `COMMITTED` 判 P1 打回；
   - 严禁草稿/原型半截/写码半截乱审，亦严禁 0 审计裸奔（仅 3 类零行为变更免审）；
   - **想阶段**：**中/大活与全部 `S5b` 列车开测前全部必过独立 QA 锁点③ 4 项矩阵审（禁跳过、禁事后追认，核全矩阵无漏/`N/A`硬因/正反异常边界恢复/存量可达桩清查范围，并审 T2 矩阵、定时器台账与单次长稳反叠加边界，详 **`shu-code-prepack-funnel-soak`**）**；大活锁点①②③互斥审不重审前序，中型合①②+必过锁点③，小活/轻通道走 S3 前置合审 + S5 收尾独立审；
   - **执行阶段**：**`S5a` 单批代码审**（批测全绿后合 `trunk` 前）与 **`S5b` 发版前整机终审**（列车联调全绿后合 `main` 前，专查跨批胶水、死码、配置漂移、打包与开源泄密；`S5a`/`S5b` 独立计 `max_rework_rounds=2`），**必核测试交付双核（覆盖完整性 `done/total` + 运行态关键主路/冷启/重连/恢复 `≥ 3` 次稳定实证，拒单次碰运气绿）与 `dao trace` `scale_downgrade` 标红**；其余 3 类作业场景对齐详见 `shi-code-team-qa` 原则 1。
2. **冷盲 Clean 优先、双侧护栏与唯一质总主干兼统筹**：
   - 首选复用常驻独立 QA 执行 `Clean Fresh Session`（留全局红线、同单 R2 禁二次 Clean；仅忙时零交集纵线/独立小修弹性派生分身，模型中立动态定档）；
   - 按 `shu-ti-blind-review` 抽验 QC 签名包（SHA 一致禁重跑整套 CTest），核 `dao trace`、`require-ancestor origin/trunk`、`git diff` 与增量 `S5b` 4 列对照表（握一票退回全量否决权，详 **`shu-code-rc-pipeline-verify`**）；必拦主路真 P0/P1、安全/内存/并发、DFX 黑盒刷屏（P1）、反浅表缺设计（P1/P0）及相对基准端/定稿原型的客观视觉/配置缩水（P1）；单轮 `≤ 5` 条、P2 必放行、禁评无基准口味、`≤ 2` 轮封口落 `dao review`；守两段式冷盲，Stage 2 定级裁决前对齐薄主控核验的 1 号槽 `boss_context_and_intent`（`<=30L`，0 辩解，`shu-ti-handoff`）。
   - 全局唯一质总下属 `≤ 3` 人时实行主干兼统筹，每次下场必守 `Clean Fresh Session` 与 A-5 零自审。

---

## 薄主控 / 总监

1. **4 类作业场景、白板封版、双执行模式与表 A/B**：按 `shi-code-workflow` 分流 4 类作业场景（常规研发 / 紧急热修 / 架构重构 / 日常维护）；多轮探讨建白板**经用户确认封版后才进详设排批**，禁薄主控代设计岗；主控唯一低频兜底巡检有在途任务才启用、全清即撤（空闲 0 Token），重启恢复后先扫在途未结单补唤醒，合 `trunk` 放行前核双顶级红线。
   - **开工透明进度表与三节点播报**：常规研发开工与跨大阶段晒**表 A（严格 `S0..S7` 8 行禁合行，`S5` 格内编号 `1. S5a / 2. S5b`，豁免行原位标「免：原因」禁删行）**，多批/切片附**表 B（批次与切片明细）**；按 `shi-ti-lead` 落实播报①（全盘批次与列车表）、播报②（批级错峰切换合并 1 条）、播报③（批次与列车收口），支持汇报确认 / 单班自动双模式（满趟回落，遇不可逆红线必停手）。
2. **四锚点闭环、流水线调度与水位换班**：
   - 守薄主控四锚点闭环（盯二级防僵死、开头无损交接、关键节点把关、终局预期核对与亲验）与四禁止；派单强制纵横双标（`expected_scale`/`parent_task` 禁降档；特例降档签 5 重绑定 `scope=本期` `S-*` 传 `scale_override_ref`），对高严谨型测试/QA 下发 4 字段《明确放行令》（`shu-ti-handoff`），派 QA 提审前必核验并随附 1 号槽 `boss_context_and_intent`（`<=30L`，0 开发辩解，`shu-ti-handoff`）；切片微扩、`[tiny-hotfix]` 与单轮解锁（互斥不叠加+同血缘 `escalation_ref`）守 `shu-ti-boundary-whitelist`。
   - 双池编制（连 `≥ 2` 批晋升）、组织弹性（常态 `1–3`、重型 `≤ 4` 域架构师，唯一测/质总，直管建议 `≤ 7` 硬顶 `≤ 9`）、甜点双模式（Mode A `5/7`、明批 `≤ 9` 回落）与 `70%–80%` 负载及三类合法 `< 40%` 豁免详 `shi-ti-base-roles`、`fa-ti-orchestrate`、`shu-ti-wave-foreman` 与 `fa-code-batch-train`；两块水位表与 1M `≥ 40–45 万` 热切（`200K–300K`/返修禁切、仅连换 `≥ 2` 次熔断或换模报人、模型中立禁私切）详 `shu-ti-wave-foreman`。
3. **交付前主控亲验可见可用与先审后批**：测审通过后交付任何面向用户的产物前，薄主控必先核对原商定预期并按 **`shu-ti-acceptance-terms`** 亲自核验「用户视角可见、可打开、可交互、真能用」；改卡先审后批交开发凭批 `dao write`；收官核 `dao check`、`dao oss-check` 与 `dao model-stats`（模型弱只汇报数据请用户拍板）。
