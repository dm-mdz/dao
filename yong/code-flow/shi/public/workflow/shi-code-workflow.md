---
id: shi-code-workflow
layer: 势
mode: 固定
title: 软件研发通用工作流（4 条车道、S0–S7、互斥审计、4 层分轮测试与跨波终审）
parent: []
uses: [shi-ti-lead, shi-ti-base-roles, dao-code-truth, dao-code-lifecycle, dao-code-hygiene, dao-code-arch]
use_when: 任何软件项目的立项、分期研发、紧急热修、开发期重轨降熵与上线后轻轨巡检清扫
not_when: 视频制作（video-flow）；长篇小说（novel-flow）
problem_types: ["跳步漏原型盲写返工", "小活拉重管理层或大活缺横向串联", "单测绿充真机完工", "草稿写码半截乱审或锁点前漏审", "重轨重构与轻轨清扫混跑或挤占常规开发"]
preconditions:
  - 已明确项目目标、分期与阶段（研发/维护），选定偏好包（无私有包自动走 shi-code-pack-default）
  - 已加载 yong/code-flow/skill/code-flow/SKILL.md 与体层通用规则
lifecycle: 在用
version: 19
derived_from: dao 0.2.1 研发总流程势；v10–v18（DAO-098/099/100）定 4 车道、互斥审、4 层测、双池晋升、常驻 QA Clean 与固定工作区 5 步双关；v19（DAO-101）补 70%–80% 健康负载（<40% 预警/池空不造活）、模块边界准入、不可变快照交接即释放与架构师反倒挂红线
---
# shi-code-workflow 软件研发通用工作流（4 车道 · S0–S7）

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
    L->>DAO: 查 shi-ti-base-roles 分 4 车道四档，晒 S0–S7 表 A/B
    L->>Arch: 车道 1 S1–S2 走 shi-code-think-flow（草稿禁审）
    Arch->>DAO: fa-code-design-review + fa-ti-adversarial-doubt 锁契约
    Arch->>QA: 锁点①②前互斥审（小活/轻通道归 S3 前置合审）
    QA-->>L: 设计审 PASS（≤2 轮，禁无基准审美）
    L->>U: 呈白底原型/详设/装配表签收（锁点①②）
    U-->>L: 签收锁点①②
    L->>Test: S3 前置用例（fa-code-testcase-issue）
    Test->>QA: 锁点③审（大活独立审/中型自核）
    L->>Exec: S4 按 shi-code-exec-flow 跑 L1+L2a
    Exec->>DAO: select-chain 选卡，按 dao-code-arch 交实证
    Exec-->>L: 0 孤儿贯通整机送测
    L->>Test: S5 跑 L2b（一/二轮）→ L3（一/二轮零替身）
    Test-->>Exec: 域内缺陷直通对应架构师亲复测
    Test-->>L: 本波测试 100% 全绿
    L->>QA: 全绿后 1 次 0 压缩审（多波补跨波终审）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review（≤2 轮）
    QA-->>L: 签发 PASS
    L->>U: S6 shi-code-team-release 打包+oss-check 封板
    L->>DAO: S7 四账齐平、model-stats 与 queue
```

## 执行流程图

```mermaid
flowchart TD
    S0["S0：开 dao 任务+偏好包+分 4 车道+晒 S0–S7 表 A【阴】"] --> LANE{"选车道"}
    LANE -->|"车道 2：30m 止血"| L2["shi-code-hotfix：仅延后前置审，强保 H5 核对（非 0 审）【阴】"]
    LANE -->|"车道 3：重轨降熵"| L3["shi-code-de-entropy：新骨架前补设计审+全绿终审【阴】"]
    LANE -->|"车道 4：轻轨巡检"| L4["shi-code-maint-loop：真信号、涉逻辑测通补轻审【阴】"]
    LANE -->|"车道 1：常规研发"| SZ{"判四档"}
    SZ -->|"小活≤2文件"| SH["10–30 行简设 → S3 前置三合一轻审 → L1+真验 → S5 收尾 1 轮审"]
    SZ -->|"轻通道 2–8 文件"| SL["禁引擎/顶层契约/跨端状态机：简设 → S3 前置合审 → 续聊单测直验 → S5 代码审"]
    SZ -->|"中/大活"| S1["S1–S2：shi-code-think-flow 锁点①②前互斥审【阳】"]
    S1 --> S3["S3：shi-code-team-test 立用例+锁点③（大活审/中型自核）【阴】"]
    S3 --> S4["S4：shi-code-exec-flow 跑 L1+L2a 联调【阴】"]
    S4 --> S5T["S5：L2b 一/二轮 → L3 一/二轮零替身【阴】"]
    S5T --> TG{"全绿？"}
    TG -->|"否"| S4
    TG -->|"是"| S5Q["S5 代码审：全绿 1 次 0 压缩审（≤2 轮）；多波补跨波终审【阴】"]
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

1. **四车道分流与审计对齐**：按场景分 4 车道（详做法一与 `shi-code-team`）：车道 1 常规研发、车道 2 热修（`shi-code-hotfix` **仅 30m P0 止血延后前置审，强制保留 H5 收尾核对，严格非 0 审**）、车道 3 重轨降熵、车道 4 轻轨巡检（3/4 平时零加载）。
2. **双池与纵向直管、固定工作区定额、甜点双模式与防 0 审计**：薄主控作老板助理，实行**双池编制**（核心/前端/移动/领域架构/QC/QA 常驻复用，峰值/一次专项弹性用完即退，同职能弹性分身连 `≥ 2` 波或同周期跨 `≥ 2` 次提议晋升常驻），中/大活设 **1–3 位纵向领域架构师直管本域想+做**（废纯传话工头，跨域先冻契约），QC/QA 独立监督；**常态并发 `≤ 5/7`（明批冲刺 `≤ 9` 回落，重构建 `≤ 2`，反碎拆 `< 3` 文件/`< 200` 行/`< 8` 轮），实行 1 人 1 固定工作区定额复用（`≤ N`）与获项目授权绿 `<dev-branch>` 5 步测审双关合推（**独立 QC 实测 PASS + 独立 QA 审核 PASS 双关未全过严禁提前合 `<dev-branch>`**；Step 3 导出不可变快照清单即刻切下一独立模块不坐等测审，有待办靠 Lookahead 稳 `70%–80%` 负载、`< 40%` 气泡预警、池空不造活，领域架构师守反倒挂红线；`main` 门禁零降标）**，返修续聊。**全档禁 0 审计**：小活（`≤ 2` 文件）与轻通道（`2–8` 文件，**禁引擎/顶层契约/跨端状态机，须派独立架构**）落 10–30 行简设 → **S3 前置三合一/轻量合审** → 单测+真验 → **S5 收尾 1 轮 0 压缩审**（仅纯只读/注释格式/单行错别字免审）；中型合锁点①②审、S3 自核、领域架构师兼 L2a + QC + 唯一 QA 审；大活走三锁点①②③、`≥ 3` 域按需 `shi-code-team-integrate`、4 层一/二轮回归与**首选常驻 QA Clean 重建冷盲审（留全局红线、R2 禁二次 Clean；仅忙时零交集纵线弹性 QA 分身**，同单终审 `N=1`、总封版补跨波终审）。**分档永不裁设计、测试、真验与防 0 审计，禁薄主控代设计岗。**
3. **想阶段三锁点互斥审**：中/大活守 **锁点 ①（T1–T3 与白底 `.html` 原型）→ 锁点 ②（T4 详设/装配表）→ 锁点 ③（T5 分工/T6 用例）**。草稿/原型半截**禁拉审**；锁点定稿前各 1 次互斥审（不重审前序、禁评无基准审美，相对基准端/定稿原型缩水属客观偏离 P1，详 `shi-code-think-flow`）。
4. **4 层分轮测 + 防旧包门禁 + 先测后审与跨波终审**：**L1（开发）→ L2a（开发+串联）→ L2b（QC 一轮炸缺陷/二轮回归防修 A 坏 B）→ L3（QC 一轮实景六必测（4 基础+2 条件必测：涉持久化/桌面驱动输入法）+ 故障注入 4 项 + OS 4 项 + 空载 + 10m 探索 / 二轮零替身复测）**，测试接包/装机/提审前强制过 `dao-code verify --require-ancestor origin/<dev-branch>` 防旧包回滚。写码半截禁拉审；每波全绿后由 `shi-code-team-qa` 做 1 次冷盲代码审（首选常驻 QA Clean 重建，忙时零交集纵线弹性分身），多波总封版前补跨波终审（均 `≤ 2` 轮、只拦真 P0/P1、P2 放行）。
5. **开工双联进度表 + 阴阳双轨 + 纯净本机**：车道 1 多步任务开工与跨大阶段晒**表 A（严格逐行 `S0..S7` 8 行禁合行，格内 `1. 2. 3.` 编号写清动作与审位，豁免行原位标「免（原因）」禁删行）**，轻通道并行/中/大多波配**表 B（`W0..Wn` 互斥白名单与审位；小活 `N=1` 免表 B）**，禁刷屏。阴类用 `dao select-chain` 一次选齐，阳类入口道卡+目的查库；无外服按 `shi-code-pack-default` 走本机闭环。

## 执行清单

1. **S0 立项**：开 `dao` 任务选偏好包，分 4 车道四档，建白板并晒 S0–S7 表 A（多波配表 B）
2. **S1–S2 想清楚**：`shi-code-think-flow` 产原型/详设/装配表，中/大活过锁点①②审签收（小活/轻通道简设归 S3）
3. **S3 前置用例与锁点③**：`shi-code-team-test` 立用例与白名单；大活锁点③审、中型自核、小活/轻通道过前置轻量合审
4. **S4 施工联调**：`shi-code-exec-flow` 固定命名工作区定额（`≤ N`）开干前拉 `origin/<dev-branch>`（非 `main`）编过禁提前合，二次拉最新解冲突跑绿 L1 与 `require-ancestor` 从工作区出测包（须待 S5 QC+QA 双关全过才合推 `<dev-branch>`），领域架构师或 `≥ 3` 域按需启用的 `shi-code-team-integrate` 过 L2a 0 孤儿送测
5. **S5 测审终审**：`shi-code-team-test` 先过 `require-ancestor` 接包/装机，跑原则 4 L2b/L3 一/二轮（空载 `< 1.0% CPU`、`doubles=none`）→ `shi-code-team-qa` 单波/收尾冷盲审（首选常驻 QA Clean 重建，`≤ 2` 轮）；多波补跨波终审
6. **S6–S7 封板进化**：`shi-code-team-release` 打包过 `dao oss-check` 封板；四账齐平并跑 `dao queue` 与 `dao model-stats`

## AI 做不到的

拍板原型与架构、裁决 2 轮审计分歧、批推 `main`/公网仓、真机物理解锁/系统权限弹窗、以及决定切 AI 模型，须用户本人完成。

## 做法

### 一、四车道分流速查表

| 车道 | 场景 | 子流程卡 | 推进与审计节奏 |
| --- | --- | --- | --- |
| **车道 1：常规研发** | 新需求/分期/跨端（含小活/轻通道） | `shi-code-think-flow` → `shi-code-exec-flow` | 小活/轻通道 S3 前置合审+S5 收尾审；中/大锁点审+4 层测+单波/跨波审 |
| **车道 2：紧急热修** | 线上阻断/单点回归，30m 止血 | `shi-code-hotfix` | **仅 30m 止血延后前置审**，实证后强制 **H5 1 轮轻量独立核对（非 0 审）** |
| **车道 3：重轨降熵** | 开发期/拼装后/封版前清债 | `shi-code-de-entropy` | 先正骨后细节；动骨架/协议/主界面定稿前补设计审+全绿终审 |
| **车道 4：轻轨巡检** | 上线稳态期，真信号清小病 | `shi-code-maint-loop` | 1 题 1 提交、汇总勾选；涉逻辑/分支/资源/安全测通补轻审（纯死码/格式免） |

### 二、车道 1 原生 8 阶段（S0–S7，表 A 禁合行）与硬门禁

| 阶段 | 阴/阳 | 卡号或入口 | 硬门禁与固定审计位 |
| --- | --- | --- | --- |
| **S0 立项** | 阴 | `dao-code-lifecycle`、`shi-code-pack-default` | 开账、选车道四档、晒 S0–S7 表 A（多波表 B） |
| **S1 方案原型** | 阳 | `dao-code-arch` + `shi-code-think-flow` | 盘家底/白板/原型；大活锁点①审（中合 S2/小轻归 S3） |
| **S2 详设装配** | 阳+阴 | `shi-code-think-flow`、`fa-ti-adversarial-doubt` | 反浅表 4 锚点+装配表；大活锁点②/中①②合审+签收 |
| **S3 分工用例** | 阴 | `fa-code-testcase-issue`、`qi-code-testcases` | 白名单与用例；大活锁点③审/中自核/小轻前置合审+`APPROVED` |
| **S4 编码联调** | 阴+阳 | `shi-code-exec-flow`、`dao-code-arch` | L1/`floor-guard` 全绿 + L2a 0 孤儿（写码半截禁审） |
| **S5 测审终审** | 阴 | `shi-code-team-test`、`shi-code-team-qa`、`shu-ti-blind-review` | L2b/L3 一/二轮（小轻真验）→ 单波/收尾审 + 跨波终审 |
| **S6 打包防泄** | 阴 | `fa-code-release-clean`、`qi-code-build-gates`、`qi-ti-oss-gate` | 签发包 + `dao oss-check` 0 findings + 指纹封板 |
| **S7 收官进化** | 阴 | `fa-ti-revise`、`dao queue`、`dao model-stats` | 四账齐平、一步 `finish` 回执、清废弃 Worktree |

## 做到什么算好

- 四车道审计不重不漏：草稿/半截 0 乱审，全档 0 审计裸奔清零，S0–S7 表 A/B 无合行，4 层测透再审，四账齐平。

## 为什么成立

四车道半径不同；全档前置+收尾防 0 审计、4 层回归消「修 A 坏 B」、跨波终审清残留，稳且不内耗。

## 什么现象说明它可能错了

- 草稿/半截拉审、锁点重审或翻无基准口味；表 A 合行藏关口；跳 L2b/L3 二轮或漏跨波终审；借小活/轻通道 0 审计或砍设计/测验，或核心契约走轻通道：立停补齐。

## 来源与继承

- 研发流根势（`parent: []`），下挂 6 子卡（`think/exec/hotfix/de-entropy/maint-loop/pack-default`）；编制见 `shi-code-team`，落位 `yong/code-flow/shi/public/workflow/`。
