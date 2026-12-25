---
id: shi-ti-update-roles
layer: 势
mode: 固定
title: 体层自升级岗位总表：复用 code-flow 分工基线，聚焦批写分离与小改折叠
parent: [shi-ti-update-flow]
uses: [shi-ti-base-roles, dao-ti-01, dao-ti-02, fa-ti-orchestrate]
use_when: 排布体层框架升级的岗位职责、决定小改折叠或大型升级 U1 质检、或核对框架审批与写盘权限边界时
not_when: 执行具体岗位实操（见 shi-ti-update-design / dev / test / qa）或日常业务流排阵
problem_types: ["体层升级与 code-flow 重复定义两套团队规矩", "同一人自批自写或薄主控越界写盘", "改一处错别字拉起五人重阵型", "并行改引擎与体卡互踩文件"]
preconditions:
  - 已按 shi-ti-update-flow 完成 U0 独立工作树隔离与 --flow ti 指定
  - 已明确本次升级属于小改折叠、常规升级还是大型架构/道法升级
  - 已复用 shi-ti-base-roles 与 fa-ti-orchestrate 并发矩阵（常态 ≤5/7、用户明批冲刺 ≤9 自动回落）及互斥分工基线
lifecycle: 在用
version: 14
derived_from: 继承自 shi-ti-update-flow（v13 DAO-130；v14 DAO-134 区分产线 U1/U4 与只读主控治理受审）
---
# shi-ti-update-roles 体层自升级岗位总表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Des as 体·设计
    participant Dev as 体·开发
    participant T as 体·测试
    participant Q as 体·质检
    participant DAO as 体层 dao 工具与规则库

    L->>Des: 派需求与白板（shi-ti-update-design）
    Des-->>L: 交详设、文件互斥表与验收矩阵
    alt 实质框架升级 U1 前置审（禁跳审，合一不重审）
        L->>Q: 大型/封版白板完整审；中小实质升级前置三合一轻量审（shi-ti-update-qa）
        Q-->>L: 返回 U1 审签结论
    end
    L->>Dev: 按互斥白名单并行派工（shi-ti-update-dev，常态≤5/7、明批冲刺≤9）
    Dev->>DAO: 改码/体卡并起草 draft 或 batch-draft（--flow ti）
    Dev-->>L: 自测通过交回产物指纹
    L->>T: 移交分支跑框架专属实测（shi-ti-update-test）
    T-->>L: 实测全绿
    L->>Q: 全绿后唯一 1 次 0 压缩独立终审（shi-ti-update-qa）
    Q->>DAO: 落 dao review 输出 review_ref
    L->>DAO: 呈用户批后调 dao approve（不亲自 write）
    L->>Dev: 交批准凭证，由体·开发调 dao write 同步落盘
```

## 执行流程图

```mermaid
flowchart TD
    UR0["收到体层升级任务（--flow ti）"] --> UR1{"改动体量分档？"}
    UR1 -->|"纯注释/格式/单行错别字折叠（≤2文件，零语义变更）"| UR2["小改折叠豁免：体·开发出 3 行改点与验证法（--scale small --brief-design）+check → 主控核 diff 报用户 approve → write"]
    UR1 -->|"中小实质升级（未达大型门槛，动逻辑/引擎/配置/语义）"| UR3["四维全展：体·设计详设 + U1 前置三合一轻量审 → 开发 → 测试 → U4 唯一终审"]
    UR1 -->|"大型升级（≥5文件/新模块接口/改道法/跨流）或多轮封版白板"| UR4["四维全展 + U1 完整只读审（合一不重审） → 开发 → 测试 → U4 唯一终审"]
    UR3 --> UR5["薄主控/用户 approve → 体·开发凭批 write → resolve-gap 销账 → 必重锁 dao lock"]
    UR4 --> UR5
    UR2 --> UR5
```

## 原则

1. **通用团队规矩直接复用 `code-flow`**：四维结构、并发矩阵（常态 `≤ 5/7`、用户明批冲刺 `≤ 9` 自动回落、单机重构建 `≤ 2`，详 `fa-ti-orchestrate`）、目录物理互斥、同岗续聊与水位换班全按 `shi-ti-base-roles` 与 `code-flow`（`shi-code-team`）执行，本卡不复读。
2. **体层升级权责硬隔离（起草 / 实测 / 终审 / 拍板 / 落盘分清）**：
   - **薄主控**：统筹、呈用户拍板、向质检提供并核验 1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 开发辩解，`shu-ti-handoff`）、落账 `dao approve`（绝不亲自 `dao write`，**严禁在对话内自写浅表大纲代独立 `体·设计` 岗**）；
   - **体·设计**：只读摸底、承接 U0/U1 事前对抗质疑补漏（`fa-ti-adversarial-doubt`）、机械转门禁、出详设与互斥表；
   - **体·开发**：改引擎/体卡/文档、起草 `draft`/`batch-draft`、**凭非本人批准凭证执行 `dao write`**（按引擎路/体卡路互斥并行，禁私自 `git commit`/`push`）；
   - **体·测试**：专跑框架实测（只测不代修，打回原开发亲自复测）；
   - **体·质检**：守禁跳审——严守 U1 三件套合一审（大型/封版白板完整审，中小实质升级前置三合一轻量审，**严禁提前沾手 U0 草稿**）+ U4 全绿后唯一终审（按 `shu-ti-blind-review` 执行两段式冷盲：先核客观物证、定级裁决前对齐 1 号槽；0 压缩只读、不改源码、退回必走 P0 槽位① 结构化填表，P2 放行、P0 守 `≤ 2` 轮报人、P1 R3 交总监裁决、R4 报人）。
3. **两类升级通道与 3 类免审边界**：动引擎/配置/顶层道法/跨层多卡（`> 2` 文件）必派独立只读 `体·设计` 落盘详设并过 U1 审 + U4 终审（`require_artifacts_stages=["U2","做"]` 硬拦）；纯 `≤ 2` 卡改文档走 `shi-ti-update-flow` 轻量通道（1 页简设、免重 worktree 与无关 CTest、定向校验后 1 次 0 压缩只读质检）；仅 `shu-ti-blind-review` 三类零行为变更走 `--scale small --brief-design` 免审。
4. **全员入场先读 `shi-ti-update-common`**：四个执行/监督升级岗进场先过框架专属公共红线。

## 执行清单

1. 判定本次升级档位：零行为小改折叠 / 中小实质升级（U1 前置三合一轻量审 + U4 终审）/ 大型升级（U1 完整审 + U4 终审）
2. 为每个活跃岗位指定 `--flow ti` 与专属 `--name` 身份前缀（如 `体·开发-引擎`、`体·开发-体层`）
3. 并行派工前落盘物理文件白名单与禁碰区，确认零重叠且守并发矩阵（常态 `≤ 5/7`、用户明批冲刺 `≤ 9` 自动回落，详 `fa-ti-orchestrate`）
4. 终审通过后严守「用户/主控 `approve` → 体·开发凭批 `write` → `dao resolve-gap` 销账」双签名落盘，**落盘后必重锁 `dao lock`**（仅用户明示连续多车次可暂缓）

## AI 做不到的

批准体层卡片与引擎落盘、开关 `dao lock` 框架锁、授权越界修改，以及拍板 P0 2 轮 / P1 4 轮质检后未决架构分歧，必须由用户决定。

## 做法

### 一、体层自升级岗位权限速查表

| 岗位 | 必读岗位卡 | 允许写盘范围 | 体层专属 `dao` 动作 |
| --- | --- | --- | --- |
| **薄主控** | `shi-ti-lead` | 仅白板与台账（禁代写 U1 设计） | `queue`（U0 核 `user_quotes`，缺原话先查源）/ 呈用户批后 `approve`（禁亲 `write`） |
| **体·设计** | `shi-ti-update-design` | 仅设计文档 | 只读查库 + 机械转门禁 + 反浅表 4 锚点与验收矩阵 |
| **体·开发** | `shi-ti-update-dev` | 独占白名单内源码/卡/文档 | `check` / `couple-check --diff-fidelity` / `draft` / `batch-draft` / 凭批 `write` |
| **体·测试** | `shi-ti-update-test` | 仅临时测试目录 | 0 泄漏单测 / 同步守卫 / 全流 `check` / `oss-export` / `install.{sh,ps1}` |
| **体·质检** | `shi-ti-update-qa` | 严格只读 | `trace` / `review` / `report kind=交付体征`（产线仍守 U1/U4 唯二关口；薄主控 3 节点治理受审与 3 类异常只读直通另见 `shu-ti-director-audit`） |

## 做到什么算好

- 岗位边界清晰，0 例自批自写、0 例主控越界写盘、0 例小错别字走重阵型、0 例并行互踩文件。

## 为什么成立

体层是全仓共同地基，把通用协作直接交给默认必装 `code-flow`，这里只钉死「批写分离 + 小改折叠 + 大改 U1 质检」三把锁，既安全又轻快。

## 什么现象说明它可能错了

- 并行开发撞改同一文件或抢占 Git 锁：白名单未互斥或私自跑了 `git commit`。
- 质检在替测试跑单测或帮开发改文案：岗位边界混用，立刻打回对应岗位。

## 来源与继承

- 挂在 `shi-ti-update-flow` 下，引用 `shi-ti-base-roles`、`dao-ti-01`、`dao-ti-02`、`fa-ti-orchestrate`，协作基线复用默认必装 `code-flow`（`shi-code-team`）。
- 下挂 `shi-ti-update-common`、`shi-ti-update-design`、`shi-ti-update-dev`、`shi-ti-update-test`、`shi-ti-update-qa`；v8–v14（DAO-105–134）。
