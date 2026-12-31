---
id: shi-code-workflow
layer: 势
mode: 固定
title: 软件研发通用工作流（4 类作业场景、S0–S7、互斥审计、4 层分轮测试与发版前整机终审）
parent: []
uses: [shi-ti-lead, shi-ti-base-roles, dao-code-truth, dao-code-lifecycle, dao-code-hygiene, dao-code-arch, fa-code-batch-train]
use_when: 任何软件项目的立项、多车次持续交付、紧急热修、开发期重型降熵与上线后稳态巡检清扫
not_when: 视频制作（video-flow）；长篇小说（novel-flow）
problem_types: ["跳步漏原型盲写返工", "小型任务拉重管理层或大型任务缺横向串联", "用单元测试通过冒充真机完工", "草稿写码半截乱审或锁点前漏审", "重型重构与稳态清扫混跑或挤占在途车次"]
preconditions:
  - 已明确项目目标、分期与阶段（研发/维护），选定偏好包（无私有包自动走 shi-code-pack-default）
  - 已加载 yong/code-flow/skill/code-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 33
derived_from: dao 0.2.1 研发总流程势；v25–32（DAO-130–181）；v33（DAO-181 P0）同步全栈6类共享高爆面4层防线与UNAPPROVED_BLAST_RADIUS
---
# shi-code-workflow 软件研发通用工作流（4 类作业场景 · S0–S7）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant Arch as 架构
    participant Exec as 执行线（领域架构师/开发/按需串联）
    participant Test as 测试（QC：L2b+L3）
    participant QA as 审计（QA：只读）
    participant DAO as dao 工具与规则库

    U->>L: 提需求/热修/降熵/巡检（S0）
    L->>DAO: 查 shi-ti-base-roles 分 4 类作业场景四档，晒 S0–S7 表 A/B
    L->>Arch: 场景 1 S1–S2 走 shi-code-think-flow（草稿禁审）
    Arch->>DAO: fa-code-design-review + fa-ti-adversarial-doubt 锁契约
    Arch->>QA: 锁点①②前互斥审（小型/轻通道归 S3 前置合审）
    QA-->>L: 设计审 PASS（分级裁决，禁无基准审美）
    L->>U: 呈白底原型/详设/装配表签收（锁点①②）
    U-->>L: 签收锁点①②
    L->>Test: S3 前置用例（fa-code-testcase-issue）
    Test->>QA: 锁点③审（中大型与全S5b封箱必过QA审，禁追认）
    L->>Exec: S4 按 shi-code-exec-flow 跑 L1+L2a
    Exec->>DAO: select-chain 选卡，按 dao-code-arch 交实证
    Exec-->>L: 0 孤儿贯通整机送测
    L->>Test: S5 跑 S5a 车次合入 L2b → S5b 列车全端 L3（零替身）
    Test-->>Exec: 域内缺陷直通对应架构师亲复测
    Test-->>L: 本车次/封箱测试 100% 全绿
    L->>QA: 全绿后 1 次常驻 Clean 审（列车补发版前整机终审）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review（分级裁决）
    QA-->>L: 签发 PASS
    L->>U: S6 shi-code-team-release 打包+oss-check 封板
    L->>DAO: S7 四账齐平、model-stats 与 queue
```

## 执行流程图

```mermaid
flowchart TD
    S0["S0：开 dao 任务+偏好包+分 4 类作业场景+晒 S0–S7 表 A【阴】"] --> LANE{"选作业场景"}
    LANE -->|"场景 2：紧急热修"| L2["shi-code-hotfix：仅30m止血延后前置审，强保 H5 核对（非 0 审）【阴】"]
    LANE -->|"场景 3：重型降熵"| L3["shi-code-de-entropy：新骨架前补设计审+全绿终审【阴】"]
    LANE -->|"场景 4：稳态巡检"| L4["shi-code-maint-loop：真信号、涉逻辑测通补轻审【阴】"]
    LANE -->|"场景 1：常规研发"| SZ{"判四档体量"}
    SZ -->|"微型 Micro：1-2f且<=50L"| SH["简设 → 锁SHA后测总∥质总并行 → 合干前阶段B测试完备性终核"]
    SZ -->|"小型 Small：3-8f或>50L"| SL["单域0核心：简设 → S3前审 → 锁SHA后测试蜂∥QA蜂并行 → 阶段B终核"]
    SZ -->|"中大型任务"| S1["S1–S2：shi-code-think-flow 锁点①②前互斥审【阳】"]
    S1 --> S3["S3：shi-code-team-test 立用例+中大型与全S5b封箱必过QA锁点③审(禁追认)【阴】"]
    S3 --> S4["S4：shi-code-exec-flow 跑 L1+L2a（按 shu-ti-dynamic-scheduler 动态调度）【阴】"]
    S4 --> S5T["S5：S5a 车次定向 L2b 合目标主干 → S5b 列车全端 L3 零替身【阴】"]
    S5T --> TG{"全绿？"}
    TG -->|"否"| S4
    TG -->|"是"| S5Q["S5 代码审：车次常驻 Clean 审（分级裁决）；列车发车补发版前整机终审【阴】"]
    S5Q --> QG{"PASS？"}
    QG -->|"大返修/涉设计"| S4
    QG -->|"终审<=3f/50L零漂移"| S4F["2跳直派原开发→抄送二级架构师 git diff 快核（HOLD一票否决）"]
    S4F -->|"HOLD/超界"| S4
    S4F -->|"快核放行→定向QC复测"| S5T
    QG -->|"PASS"| S6["S6：fa-code-release-clean + oss-check 封板【阴】"]
    L2 --> S7["S7：四账齐平 + dao queue / model-stats【阴】"]
    L3 --> S7
    L4 --> S7
    SH --> S7
    SL --> S7
    S6 --> S7
```

## 原则

1. **4 类作业场景分流与审计对齐**：按场景分 4 类（详做法一、`fa-code-batch-train` 与 `shi-code-team`）：场景 1 常规研发、场景 2 紧急热修（`shi-code-hotfix` **仅 30m P0 止血延后前置审，强制保留 H5 收尾核对，严格非 0 审**）、场景 3 重型降熵、场景 4 稳态巡检（3/4 平时零加载）。
2. **三层治理、三池独立边界、吞吐主指标与四档禁跳审（`DAO-176`）**：
   - **三层与三池边界**：薄主控四锚点闭环（`shi-ti-lead`）；高上下文架构师控常规编码做**产后设计一致性把关**（含 2 跳 `HOLD` 否决，仅微型 5 重例外除外），轻职能 `≤ 3` 人 QC/QA 组长 `35%/60%` 主干兼统筹；**第三层严分开发/测试/只读 QA 三池清晰边界（开发只改码、测试只验证、QA 0 写工具物理只读，天然零自测零自审，绝不混池）**。
   - **吞吐为主、0 百分比占用目标与审研并发跨车接力（`DAO-176`/`191`/`S1230-175605`）**：以**单位时间过 QC+QA 双关有效吞吐 + 有效任务并发 + 交付周期/FPY** 为唯一导向，按队列准入与物理硬闸调度（0 百分比占用目标、绝不造假活；仅无就绪下车活才入排空，QC/QA 饱和 `>=3` 刹车不拦下车编码/设计；交不可变 SHA 进只读 QC/QA 即冻结第 N 车区只读并开第 N+1 车 WT 让空闲开发发车，正本 `shu-ti-dynamic-scheduler`）。
   - **调度、分支与设备租借指针**：三层分支、车次（`≤ 25f`）/满 3/5 车与防降档（`expected_scale`/`parent_task` 禁降 `small`）见 `fa-code-batch-train`；四档/《6 槽包》见 `fa-code-wbs-concurrency`；设备租借与 A/B 轨见 `shu-code-device-lease`；3 问分流见 `shu-code-rc-pipeline-verify`；5 步双关见 `shu-code-worktree-merge`；硬拦见 `qi-code-build-gates`；`[tiny-hotfix]` 守 `shu-ti-boundary-whitelist`；棘轮见 `shu-code-floor-guard-ratchet`。
   - **原话、小快轨、审研并发与高爆面（`DAO-180`/`DAO-181`）**：原话守三包 1 号槽（缺停）、P0 禁画蛇添足与 QA 双向核销（`GOLD_PLATING_SCOPE_CREEP`/`MISSING_VERBATIM_INTENT`）；项目内小快轨（Entry 1/2 归 `proj`）、审研并发（交 SHA 不干等、R1 折 R2）与重启自检（`fa-code-batch-train`/`shu-ti-dynamic-scheduler`）；**6 类高爆面守 4 层防线（双零重叠、禁入小快轨、二级 3 行自检、全栈静态门禁+QA `UNAPPROVED_BLAST_RADIUS`）**。
   - **四档禁 0 审计与微/小锁 SHA 并行**：**微型（Micro，`1–2f && <=50L` 单域 0 核心，`scale=small lane=standard`）与小型（Small，`3–8f` 或 `1–2f && >50L` 单域 0 核心，`scale=small lane=light`）**均须 10–30 行简设，在**开发自验绿 + 锁定 `<commit_sha>` 之后**开启阶段 A QC ∥ QA 并行（写码半截禁拉审；返修 QA 原会话 R2 增量禁二次 Clean），合干前必过 QA **阶段 B 测试完备性终核**（核 `qc_tested_sha == qa_reviewed_sha`，测不全打回 QC，双清零才签唯一 `dao review PASS`）；中大型仍严守先 QC 后 QA、锁点审与常驻 QA Clean 终审。**分档永不裁设计、测试、真验与禁跳审，禁主控代设计。**
3. **想阶段三锁点互斥审**：中大型守 **锁点①（T1–T3/白底`.html`原型）→锁点②（T4详设/装配表）→锁点③（T5分工/T6用例）**；草稿半截**禁拉审**，锁点定稿前各1次互斥审（不重审、禁无基准审美，相对基准端/原型缩水判P1，详`shi-code-think-flow`）。
4. **4 层分轮测 + 防旧包门禁 + `S5a/S5b` 分层终审**：
   - **L1（开发）→ L2a（架构师产后一致性+按需串联）→ L2b（`S5a` 车次 QC 一轮炸缺陷/二轮回归防修 A 坏 B）→ L3（`S5b` 封箱全端实景六必测 + 故障注入 4 项 + OS 4 项 + 空载 + 10m 探索 / 二轮零替身复测）**，接包/装机/提审前过 `dao-code verify --require-ancestor origin/<integration_branch>`（`proj/<name>` 或小修 `trunk`）防旧包回滚。
   - 写码半截禁拉审；`S5a` 全绿由 `shi-code-team-qa` 做1次冷盲审，`S5b` 发车前补1次**发版前整机终审**（分级裁决、拦P0/P1、放P2），**必核覆盖完整性与运行态 `≥ 3` 次稳定实证（拒单次碰运气绿，详`shi-code-team-qa`）**。
5. **表 A 固定 8 行禁合行 + 阴阳两类选卡 + 纯净本机**：场景 1 多步任务开工与跨大阶段晒**表 A**（严格逐行 `S0..S7` 8 行禁合行，`S5` 格内编号 `1. S5a 车次合入 / 2. S5b 封箱出包`，豁免行原位标「免：原因」禁删行），多车次/多车厢配**表 B**（第 X 车次与 A/B/C 车厢明细，小型 `N=1` 免），禁刷屏。阴类用 `dao select-chain` 一次选齐，阳类入口道卡+目的查库；无外服按 `shi-code-pack-default` 走本机闭环。

## 执行清单

1. **S0 立项**：开 `dao` 任务选偏好包，分 4 类作业场景四档，按 `fa-code-batch-train` 排车次与出版本边界，建白板并晒 S0–S7 表 A（多车次配表 B）
2. **S1–S2 想清楚**：`shi-code-think-flow` 产原型/详设/装配表，中大型过锁点①②审签收（小型/轻通道简设归 S3）
3. **S3 前置用例与锁点③**：`shi-code-team-test` 立用例与白名单；**中大型与全 `S5b` 封箱必过独立 QA 锁点③审（禁追认）**；小型/轻通道走 S3 前置合审
4. **S4 施工联调**：`shi-code-exec-flow` 按工作区定额与 `origin/<integration_branch>`（`proj/<name>` 或小修 `trunk`）5 步双关导快照领下车厢，架构师完成**产后设计一致性把关**（防漂移，不替测审）并由本岗或 `≥ 3` 域按需 `shi-code-team-integrate` 过 L2a 0 孤儿送测
5. **S5 测审终审**：`shi-code-team-test` 先过 `require-ancestor` 接包，跑 `S5a` 车次定向 L2b + 常驻 QA Clean 审合入 `proj/<name>`（`trunk` 日常小修合 `trunk`）；满 3 车次（明批超长 5 车次）在 `proj/<name>` 跑 `S5b` 全端 L3（空载 `< 1.0%`、`doubles=none`）+ **发版前整机终审**，确认无误反合 `trunk`；薄主控亲验可见可用
6. **S6–S7 封板**：`shi-code-team-release` 核三档版本 1:1 与 0 未授权升版（`proj/*` 内测非 `rc`、`trunk` 才打 `vX.Y.Z-rc.N`、仅老板拍板 `trunk->main` 升源码打 `vX.Y.Z`）过 `oss-check` 封板；四账齐平、`≤5` 常态 WT 槽切最新主线+`git clean -fd`+删已合临时分支原地复用（仅冲刺 `7->5` 缩容或退废弃分支才 `remove --force && prune`，`S1230-180343`）并跑 `dao queue`/`self-audit`/`model-stats`

## AI 做不到的

拍板原型与架构、裁决 2 轮审计分歧、批推 `main`/开源仓、真机物理解锁/系统权限弹窗、以及决定切 AI 模型，须用户本人完成。

## 做法

### 一、4 类作业场景分流速查表

| 作业场景 | 适用范围 | 子流程卡 | 推进与审计节奏 |
| --- | --- | --- | --- |
| **场景 1：常规研发** | 新需求/多车次列车/跨端（含小型/轻） | `shi-code-think-flow` → `shi-code-exec-flow` | 小型任务/轻量 S3 前置合审+S5 收尾审；中大型锁点审+`S5a` 车次审+`S5b` 发版前整机终审 |
| **场景 2：紧急热修** | 线上 P0 阻断/单点回归（`WIP ≤ 1`） | `shi-code-hotfix` | `≤ 2` 文件 30m 延后前置审强保 H5 核对；`> 2` 文件升格架构师+定向 `S5a` |
| **场景 3：重型降熵** | 开发期/拼装后/封版前清债（`proj/cleanup-*`） | `shi-code-de-entropy` | 独占 `XL` 写栅栏（不冻无冲突测试）；动骨架前补设计审+全绿终审 |
| **场景 4：稳态巡检** | 上线稳态期，真信号清小病 | `shi-code-maint-loop` | 活跃多车次期回流 S0 禁塞在途车次；稳态期 1 题 1 提交、涉逻辑补轻审 |

### 二、场景 1 原生 8 阶段（S0–S7，表 A 禁合行）与硬门禁

| 阶段 | 阴/阳 | 卡号或入口 | 硬门禁与固定审计位 |
| --- | --- | --- | --- |
| **S0 立项** | 阴 | `dao-code-lifecycle`、`fa-code-batch-train` | 开账、选场景四档、排车次定版本、晒 S0–S7 表 A（多车次表 B） |
| **S1 方案原型** | 阳 | `dao-code-arch` + `shi-code-think-flow` | 盘家底/白板/原型；大型锁点①审（中合 S2/小轻归 S3） |
| **S2 详设装配** | 阳+阴 | `shi-code-think-flow`、`fa-ti-adversarial-doubt` | 反浅表 4 锚点+装配表；大型锁点②/中①②合审+签收 |
| **S3 分工用例** | 阴 | `fa-code-testcase-issue`、`qi-code-testcases` | 白名单与用例；**中大型与全 `S5b` 封箱必过独立 QA 锁点③审（禁追认）**；小轻前置合审+`APPROVED` |
| **S4 编码联调** | 阴+阳 | `shi-code-exec-flow`、`dao-code-arch` | L1/`floor-guard` 全绿 + 产后一致性 + L2a 0 孤儿（半截禁审） |
| **S5 测审终审** | 阴 | `shi-code-team-test`、`shi-code-team-qa`、`shu-ti-blind-review` | 1. `S5a` 车次 L2b+审合目标主干；2. `S5b` 封箱 L3+整机终审 |
| **S6 打包防泄** | 阴 | `fa-code-release-clean`、`qi-code-build-gates`、`qi-ti-oss-gate` | 签发包 + `dao oss-check` 0 findings + 指纹封板 |
| **S7 收官进化** | 阴 | `fa-ti-revise`、`dao queue`、`dao self-audit`、`dao model-stats` | 四账齐平、`finish` 回执、`≤5` WT 槽原地复用（缩容/废弃才 `remove && prune`） |

## 做到什么算好

- 4 类作业场景审计不重不漏：草稿/半截 0 乱审，全档 跳审直交清零，S0–S7 表 A 8 行无合行，4 层测透再审，四账齐平。

## 为什么成立

4 类场景半径不同；全档前置+收尾禁跳审、4 层回归消「修 A 坏 B」、`S5a/S5b` 分层终审清残留，稳且不内耗。

## 什么现象说明它可能错了

- 草稿/半截拉审、锁点重审或翻无基准口味；表 A 合行藏关口；跳 L2b/L3 二轮或漏发版前整机终审；借小型/轻通道跳审或核心契约走轻量通道：立停补齐。

## 来源与继承

- 研发流根势（`parent: []`），下挂 6 子卡（`think/exec/hotfix/de-entropy/maint-loop/pack-default`），调度正本 `fa-code-batch-train`，编制见 `shi-code-team`。
