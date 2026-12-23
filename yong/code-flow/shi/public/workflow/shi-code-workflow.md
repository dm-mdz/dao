---
id: shi-code-workflow
layer: 势
mode: 固定
title: 软件研发通用工作流（4 类作业场景、S0–S7、互斥审计、4 层分轮测试与发版前整机终审）
parent: []
uses: [shi-ti-lead, shi-ti-base-roles, dao-code-truth, dao-code-lifecycle, dao-code-hygiene, dao-code-arch, fa-code-batch-train]
use_when: 任何软件项目的立项、多批持续交付、紧急热修、开发期重型降熵与上线后稳态巡检清扫
not_when: 视频制作（video-flow）；长篇小说（novel-flow）
problem_types: ["跳步漏原型盲写返工", "小活拉重管理层或大活缺横向串联", "单测绿充真机完工", "草稿写码半截乱审或锁点前漏审", "重型重构与稳态清扫混跑或挤占在途批次"]
preconditions:
  - 已明确项目目标、分期与阶段（研发/维护），选定偏好包（无私有包自动走 shi-code-pack-default）
  - 已加载 yong/code-flow/skill/code-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 23
derived_from: dao 0.2.1 研发总流程势；v23（DAO-122）补设备分片并测、内网RC4锁/三层增量、[tiny-hotfix]与10s老坑棘轮指针，保真置换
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
    Arch->>QA: 锁点①②前互斥审（小活/轻量通道归 S3 前置合审）
    QA-->>L: 设计审 PASS（≤2 轮，禁无基准审美）
    L->>U: 呈白底原型/详设/装配表签收（锁点①②）
    U-->>L: 签收锁点①②
    L->>Test: S3 前置用例（fa-code-testcase-issue）
    Test->>QA: 锁点③审（中/大活与全S5b列车必过独立QA审，禁追认）
    L->>Exec: S4 按 shi-code-exec-flow 跑 L1+L2a
    Exec->>DAO: select-chain 选卡，按 dao-code-arch 交实证
    Exec-->>L: 0 孤儿贯通整机送测
    L->>Test: S5 跑 S5a 批内合干 L2b → S5b 列车全端 L3（零替身）
    Test-->>Exec: 域内缺陷直通对应架构师亲复测
    Test-->>L: 本批/列车测试 100% 全绿
    L->>QA: 全绿后 1 次常驻 Clean 审（列车补发版前整机终审）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review（≤2 轮）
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
    LANE -->|"场景 1：常规研发"| SZ{"判四档"}
    SZ -->|"小活≤2文件"| SH["10–30 行简设 → S3 前置三合一轻审 → L1+真验 → S5 收尾 1 轮审"]
    SZ -->|"轻量通道 2–8 文件"| SL["禁引擎/顶层契约/跨端状态机：简设 → S3 前置合审 → 续聊单测直验 → S5 代码审"]
    SZ -->|"中/大活"| S1["S1–S2：shi-code-think-flow 锁点①②前互斥审【阳】"]
    S1 --> S3["S3：shi-code-team-test 立用例+中/大活与全S5b列车必过独立QA锁点③审(禁追认)【阴】"]
    S3 --> S4["S4：shi-code-exec-flow 跑 L1+L2a 联调【阴】"]
    S4 --> S5T["S5：S5a 批内定向 L2b 合 trunk → S5b 列车全端 L3 零替身【阴】"]
    S5T --> TG{"全绿？"}
    TG -->|"否"| S4
    TG -->|"是"| S5Q["S5 代码审：批内常驻 Clean 审（≤2 轮）；列车发车补发版前整机终审【阴】"]
    S5Q --> QG{"PASS？"}
    QG -->|"P0/P1"| S4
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
2. **三层治理、双条件分流、流水线调度与防 0 审计**：
   - **三层与双条件指针**：薄主控四锚点闭环（`shi-ti-lead`）；双池晋升（连 `≥ 2` 批）、双条件分流（高上下文架构师控常规编码做**产后设计一致性把关**；轻职能 `≤ 3` 人 QC/QA 组长 `30%–40%/50%–60%` 主干兼统筹，QA 守 Clean 与零自审）及 `70%–80%` 负载/反倒挂见 `shi-ti-base-roles`/`shu-ti-wave-foreman`。
   - **流水线与工作区指针**：三层分支（`main`←`release/vX.Y.Z`←`trunk`）、算批（`≤ 25f`、1–3批/车）、**纵横不降档（`expected_scale`/`parent_task` 禁降 `small`）**与上限（`≤ 4` 架构/唯一测质总/直管 `≤ 7` 顶 `≤ 9`）见 **`fa-code-batch-train`**；并发与设备分片见 `fa-code-wbs-concurrency`/`shu-code-cli-multidevice-qa`；定额、5步双关、内网RC4锁与三层指纹增量见 **`shu-code-worktree-merge`**；`[tiny-hotfix]`守 `shu-ti-boundary-whitelist`；合前10s老坑棘轮见 `shu-code-floor-guard-ratchet`。
   - **全档禁 0 审计**：小活（`≤ 2` 文件）与轻通道（`2–8` 文件，禁引擎/顶层契约/跨端状态机，须独立架构）走简设→S3 前置合审→单测真验→S5 收尾审（仅 3 类零行为免）；中/大活过锁点审、`≥ 3` 域按需 `shi-code-team-integrate`、4 层一/二轮与**常驻 QA Clean 冷盲审**（留红线、R2 禁二次 Clean）。**分档永不裁设计、测试、真验与防 0 审计，禁主控代设计。**
3. **想阶段三锁点互斥审**：中/大活守 **锁点①（T1–T3/白底`.html`原型）→锁点②（T4详设/装配表）→锁点③（T5分工/T6用例）**；草稿半截**禁拉审**，锁点定稿前各1次互斥审（不重审、禁无基准审美，相对基准端/原型缩水判P1，详`shi-code-think-flow`）。
4. **4 层分轮测 + 防旧包门禁 + `S5a/S5b` 分层终审**：
   - **L1（开发）→ L2a（架构师产后一致性+按需串联）→ L2b（`S5a` 批内 QC 一轮炸缺陷/二轮回归防修 A 坏 B）→ L3（`S5b` 列车全端实景六必测 + 故障注入 4 项 + OS 4 项 + 空载 + 10m 探索 / 二轮零替身复测）**，接包/装机/提审前过 `dao-code verify --require-ancestor origin/trunk` 防旧包回滚。
   - 写码半截禁拉审；`S5a` 全绿由 `shi-code-team-qa` 做1次冷盲审，`S5b` 发车前补1次**发版前整机终审**（`≤ 2`轮、拦P0/P1、放P2），**必核覆盖完整性与运行态 `≥ 3` 次稳定实证（拒单次碰运气绿，详`shi-code-team-qa`）**。
5. **表 A 固定 8 行禁合行 + 阴阳两类选卡 + 纯净本机**：场景 1 多步任务开工与跨大阶段晒**表 A**（严格逐行 `S0..S7` 8 行禁合行，`S5` 格内编号 `1. S5a 批内合干 / 2. S5b 列车出包`，豁免行原位标「免：原因」禁删行），并行轻量/中/大多批配**表 B**（批次与切片明细，小活 `N=1` 免），禁刷屏。阴类用 `dao select-chain` 一次选齐，阳类入口道卡+目的查库；无外服按 `shi-code-pack-default` 走本机闭环。

## 执行清单

1. **S0 立项**：开 `dao` 任务选偏好包，分 4 类作业场景四档，按 `fa-code-batch-train` 算批与列车组界，建白板并晒 S0–S7 表 A（多批配表 B）
2. **S1–S2 想清楚**：`shi-code-think-flow` 产原型/详设/装配表，中/大活过锁点①②审签收（小活/轻量通道简设归 S3）
3. **S3 前置用例与锁点③**：`shi-code-team-test` 立用例与白名单；**中/大活与全部 `S5b` 列车必过独立 QA 锁点③审（禁追认）**；小活/轻量通道走 S3 前置合审
4. **S4 施工联调**：`shi-code-exec-flow` 按固定工作区定额与 `origin/trunk` 5 步双关导不可变快照切下一棒，领域架构师完成**产后设计一致性把关**（防漂移，不替测审）并由本岗或 `≥ 3` 域按需 `shi-code-team-integrate` 过 L2a 0 孤儿送测
5. **S5 测审终审**：`shi-code-team-test` 先过 `require-ancestor` 接包，跑 `S5a` 批内定向 L2b + 常驻 QA Clean 审合 `trunk`；累计 1–3 批在 `S5b` 切 `release/vX.Y.Z` 跑全端 L3（空载 `< 1.0%`、`doubles=none`）+ **发版前整机终审**；薄主控收尾核终局预期并亲验可见可用
6. **S6–S7 封板进化**：`shi-code-team-release` 打包过 `dao oss-check` 封板；四账齐平、仅清弹性临时槽+`git worktree prune` 并跑 `dao queue` 与 `dao model-stats`

## AI 做不到的

拍板原型与架构、裁决 2 轮审计分歧、批推 `main`/开源仓、真机物理解锁/系统权限弹窗、以及决定切 AI 模型，须用户本人完成。

## 做法

### 一、4 类作业场景分流速查表

| 作业场景 | 适用范围 | 子流程卡 | 推进与审计节奏 |
| --- | --- | --- | --- |
| **场景 1：常规研发** | 新需求/多批列车/跨端（含小活/轻量通道） | `shi-code-think-flow` → `shi-code-exec-flow` | 小活/轻量 S3 前置合审+S5 收尾审；中/大锁点审+`S5a` 批审+`S5b` 发版前整机终审 |
| **场景 2：紧急热修** | 线上 P0 阻断/单点回归（`WIP ≤ 1`） | `shi-code-hotfix` | `≤ 2` 文件 30m 延后前置审强保 H5 核对；`> 2` 文件升格架构师+定向 `S5a` |
| **场景 3：重型降熵** | 开发期/拼装后/封版前清债（`batch/b00-*`） | `shi-code-de-entropy` | 独占 `XL` 写栅栏（不冻无冲突测试）；动骨架前补设计审+全绿终审 |
| **场景 4：稳态巡检** | 上线稳态期，真信号清小病 | `shi-code-maint-loop` | 活跃多批期回流 S0 禁塞在途批；稳态期 1 题 1 提交、涉逻辑补轻审 |

### 二、场景 1 原生 8 阶段（S0–S7，表 A 禁合行）与硬门禁

| 阶段 | 阴/阳 | 卡号或入口 | 硬门禁与固定审计位 |
| --- | --- | --- | --- |
| **S0 立项** | 阴 | `dao-code-lifecycle`、`fa-code-batch-train` | 开账、选场景四档、算批定列车、晒 S0–S7 表 A（多批表 B） |
| **S1 方案原型** | 阳 | `dao-code-arch` + `shi-code-think-flow` | 盘家底/白板/原型；大活锁点①审（中合 S2/小轻归 S3） |
| **S2 详设装配** | 阳+阴 | `shi-code-think-flow`、`fa-ti-adversarial-doubt` | 反浅表 4 锚点+装配表；大活锁点②/中①②合审+签收 |
| **S3 分工用例** | 阴 | `fa-code-testcase-issue`、`qi-code-testcases` | 白名单与用例；**中/大活与全 `S5b` 列车必过独立 QA 锁点③审（禁追认）**；小轻前置合审+`APPROVED` |
| **S4 编码联调** | 阴+阳 | `shi-code-exec-flow`、`dao-code-arch` | L1/`floor-guard` 全绿 + 产后一致性 + L2a 0 孤儿（半截禁审） |
| **S5 测审终审** | 阴 | `shi-code-team-test`、`shi-code-team-qa`、`shu-ti-blind-review` | 1. `S5a` 批内 L2b+冷盲审合 `trunk`；2. `S5b` 列车全端 L3+发版前整机终审 |
| **S6 打包防泄** | 阴 | `fa-code-release-clean`、`qi-code-build-gates`、`qi-ti-oss-gate` | 签发包 + `dao oss-check` 0 findings + 指纹封板 |
| **S7 收官进化** | 阴 | `fa-ti-revise`、`dao queue`、`dao model-stats` | 四账齐平、一步 `finish` 回执、仅清弹性临时槽+`prune` |

## 做到什么算好

- 4 类作业场景审计不重不漏：草稿/半截 0 乱审，全档 0 审计裸奔清零，S0–S7 表 A 8 行无合行，4 层测透再审，四账齐平。

## 为什么成立

4 类场景半径不同；全档前置+收尾防 0 审计、4 层回归消「修 A 坏 B」、`S5a/S5b` 分层终审清残留，稳且不内耗。

## 什么现象说明它可能错了

- 草稿/半截拉审、锁点重审或翻无基准口味；表 A 合行藏关口；跳 L2b/L3 二轮或漏发版前整机终审；借小活/轻量通道 0 审计或核心契约走轻量通道：立停补齐。

## 来源与继承

- 研发流根势（`parent: []`），下挂 6 子卡（`think/exec/hotfix/de-entropy/maint-loop/pack-default`），调度正本 `fa-code-batch-train`，编制见 `shi-code-team`。
