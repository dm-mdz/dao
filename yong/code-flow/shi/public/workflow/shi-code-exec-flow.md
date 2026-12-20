---
id: shi-code-exec-flow
layer: 势
mode: 固定
title: 软件研发「执行环节」流程卡（E1–E6：4 层阶梯分轮测试、单波代码审计与多波跨波终审）
parent: [shi-code-workflow]
uses: [fa-code-wbs-concurrency, fa-code-bug-diagnosis, fa-code-verify, fa-code-redteam, shu-code-floor-guard-ratchet, shu-code-e2e-penetration, shu-code-cli-multidevice-qa]
use_when: 三道开工锁点签收后，统筹推进 S4–S7 建账修轨、L1 单测、L2a 联调、L2b 集成一/二轮、L3 验收一/二轮、单波代码审计、多波跨波终审与收官回流时
not_when: 需求、详设或用例尚未锁定的 S0–S3 阶段（先走 shi-code-think-flow）；或 30 分钟单点紧急热修（走 shi-code-hotfix）
problem_types: ["脱道裸跑失控", "多模块单测绿但横向拼不通", "缺二轮回归导致修A坏B", "写码半截乱拉审计或多波封版漏跨波终审", "跳过OS冷启4项空载CPU与10分钟探索放过低级Bug"]
preconditions:
  - 已完成 shi-code-think-flow 拿到三道锁点与《业务链路装配表》，且已在 dao 开任务
  - 目标仓库支持独立 Worktree、静态门禁与原生打包工具链
  - 已明确本波阵型与测试裁剪档位（小/中/大；大活启独立 shi-code-team-integrate）
lifecycle: 在用
version: 16
derived_from: shi-code-workflow；v8–v14 定 4 层测、跨波终审、二元六必测、防 0 审计与双联表；v15（DAO-088）对齐并发默认 <=5/看板跨波 <=7 与批量 GUI 指针；v16（DAO-089）对齐反洪峰分轨、同岗动态复制、反 O(T²) 上限与滚动盲审指针
---
# shi-code-exec-flow 软件研发「执行环节」流程卡（E1–E6）

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant F as 工头（执行线）
    participant Dev as 各端开发池（L1单测·分档并发5/7）
    participant Int as 串联集成岗（L2a联调）
    participant Test as 测试岗（QC：L2b集成+L3验收）
    participant QA as 审计岗（QA：全新0压缩）
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: E1 开任务并校验《业务链路装配表》与 W0 门禁基线
    L->>F: 下发波次最小卡与零重叠目录白名单（E2）
    F->>Dev: 派发独立 Worktree（同岗续聊，写码半截禁拉审计）
    Dev->>DAO: 跑 L1 单测/0 警告/0 泄漏/floor-guard，一步 dao finish
    DAO-->>F: 自动采集实时对话量、压缩次数、真实轨迹与言行对账
    Dev-->>Int: L1 全绿交零件 commit 与指纹
    Int->>Int: E3 L2a 联调：跨端协议对接、拼成整机、0 孤儿贯通
    Int-->>L: 整机贯通送测
    L->>Test: E4 L2b 集成测试：一轮炸接缝缺陷打回修 → 二轮回归防修A坏B
    Test-->>Dev: 缺陷一题一单打回原开发修完亲自复测
    Test-->>L: 集成二轮清零 P0/P1，准入验收
    L->>Test: E5 L3 验收测试：一轮真包冷启/六必测/故障注入/OS 4项/空载/10m探索 → 二轮零替身复测
    Test-->>L: 验收二轮 doubles=none 100% 全绿
    L->>QA: 每波全绿后 1 次独立代码审计（多波总封版前补 1 次跨波终审）
    QA->>DAO: 核真实轨迹与 diff，按 shu-ti-blind-review 落 dao review
    QA-->>L: 出具 PASS（≤2 轮封口，禁改无基准审美）
    L->>DAO: E6 四账清零、dao oss-check 与 model-stats 收官回流
```

## 执行流程图

```mermaid
flowchart TD
    E1["E1 建账修轨：开 dao 任务 + 核装配表 + W0 契约桩与 floor-guard【阴】"] --> E2["E2 L1 单测（开发）：Worktree 并行 + 编译0警告/单测/0泄漏/floor-guard（不绿不交零件）【阴】"]
    E2 --> E3["E3 L2a 联调（开发+串联集成）：跨端对接/协议对账/拼整机/0孤儿贯通送测【阴】"]
    E3 --> E4["E4 L2b 集成（QC）：一轮全链路/重连/打包/CLI 炸缺陷 → 二轮复测回归防修A坏B【阴】"]
    E4 --> E4G{"集成二轮清零 P0/P1？"}
    E4G -->|"未清零（加轮或熔断）"| E2
    E4G -->|"清零"| E5T["E5 L3 验收（QC）：一轮真包冷启/六必测/故障注入/OS 4项/空载<1%CPU/10m探索 → 二轮 doubles=none 全绿【阴】"]
    E5T --> E5G{"验收二轮 100% 全绿？"}
    E5G -->|"有缺陷"| E2
    E5G -->|"全绿"| E5Q["E5 代码审计：每波全绿 1 次 0 压缩审计（≤2轮）；多波总封版前补 1 次跨波整机终审【阴】"]
    E5Q --> EQG{"审计 PASS？"}
    EQG -->|"真 P0/P1"| E2
    EQG -->|"PASS"| E6["E6 清账回流：dao oss-check + 四账齐平 + model-stats + 清废弃 Worktree【阴】"]
```

## 原则

1. **严禁脱道裸跑 + 轻通道 + 双联进度表（E1）**：跨文件改版必先 `dao start-task`；大改前落 W0 唯一 Schema、头文件桩与 `shu-code-floor-guard-ratchet`，对齐 S0–S7 逐行不合并**表 A**（轻通道并行/中/大多波配**表 B** `W0..Wn` 互斥白名单与审位，跨大阶段更新禁刷屏）；**日常 2–8 文件走轻通道**（禁引擎/顶层契约/跨端状态机，须派独立架构）：10–30 行简设 → S3 前置轻量合审 → 续聊开发单测直验 → S5 唯一 0 压缩 QA 代码审。
2. **小卡并行 + 遇红停线 + 高效用卡（E2）**：波次最小卡控在 3–6 文件、≤1200 行、独占 Worktree 与零重叠白名单，并发默认 `≤ 5`（看板跨波 `≤ 7`/单机重构建 `≤ 2`，反洪峰分轨/同岗动态复制/反 O(T²) 上限/滚动盲审与 rebase 见 `fa-code-wbs-concurrency` 与 `fa-ti-orchestrate`）；用 `dao select-chain` 一次选齐卡链、一步 `dao finish` 交账（5 核心关口禁自跳）；遇红灯按 `fa-code-bug-diagnosis` 建紧红绿回路。
3. **4 层阶梯分轮测试与四档防 0 审计裁剪（E2–E5）**：
   - **L1 单元测试（开发岗）**：Worktree 编译 0 警告、单测、0 泄漏、`floor-guard`，**不绿不交零件**；
   - **L2a 联调测试（开发 + 串联集成岗）**：中型工头兼任、大活启独立 `shi-code-team-integrate`，跨端两两对接、协议对账、拼整机，0 孤儿贯通才送测；
   - **L2b 集成测试（QC · 一/二轮回归）**：一轮全链路、重启重连、打包防漏打、CLI 全量炸接缝缺陷打回修；**二轮（回归封口）**逐条复测修复单 + 受影响主链路回归防「修 A 坏 B」，清零 P0/P1 进验收（未清零加轮或熔断）；
   - **L3 验收测试（QC · 一/二轮封版）**：一轮真包冷启、多步 GUI 脚本批跑落图 + `cua_batch_runner.py` 像素机检与 Contact Sheet 终局一次审图（详见 `shi-code-team-test`）、默认实景六必测（4 基础 + 2 条件必测：涉持久化/桌面驱动输入法）、高观测故障注入 4 项、OS 冷启 4 项、静置 10s 空载 `< 1.0% CPU`、10m 探索，缺陷打回修净；**二轮（封版复测）**全修复逐条复测 + 黄金旅程零替身（`doubles=none`）100% 全绿移交审计；
   - **四档裁剪（禁 0 审计）**：小活（`≤ 2` 文件）= 简设 → S3 前置三合一轻量审 → L1 单测+真验 → S5 收尾 1 轮独立审（仅纯只读/注释格式/单行错别字免审；`shi-code-hotfix` 延后前置审强保 H5 核对）；轻通道（2–8 文件）= 前置轻量合审+单测直验+唯一代码审；中型 = L1+L2a（1 工头）+独立 QC（L2b+L3）+唯一代码审；**大活禁省 L2b/L3 二轮回归**（见 `fa-code-wbs-concurrency`）。
4. **先测后审 + 单波代码审计 + 多波跨波终审（E5 末）**：写码半截禁乱审；每波测试全绿后由全新 0 压缩 `shi-code-team-qa` 做 **1 次独立代码审计**（`≤ 2` 轮封口、只拦真 P0/P1、P2 记账放行、禁改无基准既定审美）；**多波大项目总封版前**（终验通过后）补 **1 次跨波整机终审**（专查跨波残留胶水、死代码、配置漂移、打包与开源泄密）。
5. **两块表自主换班 + 换模必报（E6）**：水位调度遵 `ti/skill/dao/SKILL.md` 与 `shu-ti-wave-foreman`（70%/兜底 40 万落盘不换人；累计压缩 `≥ 5` 次红区写 `≤ 2 KB` 交接单不抢写 `STATE.md`，管理者自主换同模型 0 压缩新 Bot 继 Worktree；仅连换 `≥ 2` 次熔断或需换模报人）。收官验 `dao oss-check`（0 findings）与 `dao model-stats`。

## 执行清单

1. **E1 建账**：开 `dao` 任务核装配表与 S0–S7 表 A/B，落 W0 契约桩与 `floor-guard`，定四档裁剪
2. **E2 L1**：独立 Worktree（分档并发 `5/7`），0 警告/单测/0 泄漏/`floor-guard` 绿交零件
3. **E3 L2a**：工头或 `shi-code-team-integrate` 完成跨端对接、协议对账与 0 孤儿送测
4. **E4 L2b**：`shi-code-team-test` 一轮炸缺陷打回、二轮复测回归清零 P0/P1
5. **E5 L3 → 审计**：按原则 3 过 L3 一/二轮（空载 `<1% CPU`、`doubles=none`）全绿 → 0 压缩 `shi-code-team-qa` 单波/收尾审（`≤ 2` 轮）；多波补跨波终审
6. **E6 回流**：四账清零、`dao oss-check` 0 findings、`dao model-stats`、清废弃 Worktree；有债务/信号切 `shi-code-de-entropy` 或 `shi-code-maint-loop`

## AI 做不到的

批准变更已锁契约/底座、裁决 2 轮审计分歧、连换 `≥ 2` 次熔断与换模型、物理真机与 10m 探索签收、批推主干/开源仓，须用户完成。

## 做法

### E1–E6 环节与 4 层阶梯测试速查表

| 环节 | 核心动作与测试层 | 必用卡与工具 | 放行硬门禁 |
| --- | --- | --- | --- |
| **E1 建账修轨** | `dao start-task` + 表 A/B + W0 桩 + `floor-guard` | `qi-code-build-gates`、`shu-code-floor-guard-ratchet` | 门禁验真、装配表与四档齐全 |
| **E2 L1 单测** | Worktree 并行、0 警告/单测/0 泄漏 | `fa-code-wbs-concurrency`、`fa-code-bug-diagnosis` | diff 落白名单、0 删断言、`floor-guard` 绿 |
| **E3 L2a 联调** | 跨端对接、协议对账、拼整机与孤儿检 | `shi-code-team-integrate`、`shu-code-floor-guard-ratchet` | 0 降标、0 新增孤儿、链路贯通 |
| **E4 L2b 集成** | 一轮全链路/重连/打包/CLI → 二轮回归 | `shu-code-cli-multidevice-qa`、`fa-code-verify` | 二轮无修 A 坏 B、P0/P1 清零 |
| **E5 L3 验+审** | 验收一/二轮全绿 → 单波/收尾+跨波审 | `shu-code-e2e-penetration`、`shu-ti-blind-review`、`fa-code-redteam` | `doubles=none`、空载 `<1% CPU`、审计 `PASS` |
| **E6 清账回流** | 四账清零、开源检、清 Worktree、进化 | `dao oss-check`、`fa-ti-revise` | 0 findings、账实一致 |

## 做到什么算好

- 零脱道裸跑、零「零件绿拼不通」、零写码半截乱审、零 0 审计裸奔；4 层多轮跑齐，跨波终审清胶水死码与漂移。

## 为什么成立

L1/L2a/L2b/L3 逐层排开，叠加全档防 0 审计与跨波终审，根治接缝断链、修 A 坏 B 与跨波残留债。

## 什么现象说明它可能错了

- 未开 `dao` 任务大改、跳 L2a 直接送测或跳 L2b 二轮直接验收：立停补齐。
- 写码半截拉审、跳 L3 零替身复测、小活 0 审计裸奔或漏跨波终审：立即熔断上报用户。

## 来源与继承

- 继承自 `shi-code-workflow`，衔接上游 `shi-code-think-flow`，落位 `yong/code-flow/shi/public/workflow/`。
