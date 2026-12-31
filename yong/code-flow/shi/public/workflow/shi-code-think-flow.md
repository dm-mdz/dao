---
id: shi-code-think-flow
layer: 势
mode: 创新
title: 软件研发「想的环节」流程卡（T1–T6：白板、能力发现、反浅表设计、四表与三锁点互斥审）
parent: [shi-code-workflow]
uses: [fa-code-deep-analysis, fa-code-design-review, fa-code-wbs-concurrency, fa-code-testcase-issue, shu-code-four-tables-parity, fa-ti-adversarial-doubt]
use_when: 开工前 S0–S3 统筹想阶段白板、能力发现、反浅表实证设计、4 表穿透、原型拍板、分册详设、装配表、锁点互斥审计与前置用例时
not_when: 三道锁点已签收进 S4–S7 施工验收（切 shi-code-exec-flow）；或 30 分钟单点热修（切 shi-code-hotfix）
problem_types: ["白板残留旧方案冲突", "草稿乱审或锁点漏审", "隐含假设未摊牌抢跑", "重构丢旧功能", "巨石详设缺装配表", "有参考端降级控件配置", "未盘工具模块脚本重造轮子", "未实读源码出浅表大纲"]
preconditions:
  - 已完成 S0 任务开账与偏好包选定，明确项目代号、分期与交付平台
  - 已备齐既有源码、历史问题单池（如有）与公共底座头文件
  - 薄主控已为当前议题建立持久化项目专属白板（记事本）
lifecycle: 在用
version: 16
derived_from: shi-code-workflow；v14–v15（DAO-119/130/150）；v16（DAO-151）同步 Mermaid 流程图补齐先审旧账与4行客观设计表
---
# shi-code-think-flow 软件研发「想的环节」流程卡（T1–T6）

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant WB as 项目专属白板/记事本
    participant Arch as 架构（设计线）
    participant Test as 测试岗（T6前置）
    participant QA as 审计岗（QA·互斥只读）
    participant DAO as 体层 dao 工具与规则库

    U->>L: 抛出需求想法或迭代目标（T1）
    L->>WB: 新建项目专属白板，记下目标、假设与待定项
    L->>Arch: 常规扁平直连架构（聊草稿/画原型半截严禁拉审计）
    Arch->>DAO: 阳类锚点 dao-code-arch（目的: 深析/减法/ADR）+ fa-code-deep-analysis
    Arch-->>L: 交资产清单、旧账盘存、Parity Matrix、跨端对等表、4 表与白底原型定稿（T1–T3）
    L->>WB: 每轮聊完立即去重归位共识，同步更新白板（草稿期禁审）
    L->>QA: 锁点①前审计：审封版白板(HLD)/T1–T3 定稿自洽性与漏项（合一不重审，禁翻盘方向与无基准审美，分级裁决）
    QA-->>L: 锁点①审计 PASS
    L->>U: 呈白底 HTML 原型与 A/B/C 选项，停回合等拍板（锁点①）
    U-->>L: 签收锁点①
    L->>Arch: 实读源码出分册详设、Schema 与《业务链路装配表》（T4）
    Arch->>DAO: 契约过 fa-ti-adversarial-doubt 事前质疑（G-doubt-reconciled）
    Arch-->>L: 交分册详设与装配表定稿
    L->>QA: 锁点②前审计：审接口/数据/并发/安全契约断链（绝不重审锁点①）
    QA-->>L: 锁点②审计 PASS
    L->>U: 呈详设与装配表停回合拍板（锁点②）
    U-->>L: 签收锁点②
    L->>Test: T5–T6 零重叠任务书 + fa-code-testcase-issue 前置细粒度用例
    Test-->>L: 交任务书与细粒度用例池定稿
    L->>QA: 锁点③前审计：审目录互踩/99%主路漏测/可执行性（绝不重审锁点②）
    QA-->>L: 锁点③审计 PASS，用户签收后放行 shi-code-exec-flow
```

## 执行流程图

```mermaid
flowchart TD
    T0["建项目专属白板，薄主控直连架构（草稿与画原型半截严禁拉审计）【阴】"] --> T1["T1 先审旧账+能力发现：2m盘家底(≤5行资产清单) + 先只读审旧方案 + fa-code-deep-analysis + Parity Matrix【阳】"]
    T1 --> T2["T2 分层减法与 ADR：fa-code-deep-analysis（词表/ADR/Deferred 清单）【阳】"]
    T2 --> T3["T3 总参照/封版白板(HLD)：跨端对等表 + 4 表 shu-code-four-tables-parity + 白底原型（纯架构以封版白板代原型）【阳】"]
    T3 --> A1["锁点①前互斥审计：shi-code-team-qa 审封版白板(HLD)/4行客观设计表（小单免）与 T1–T3 定稿自洽性（合一不重审，禁翻盘方向与无基准审美，分级裁决）【阴】"]
    A1 --> L1{"停回合：用户签收锁点①？"}
    L1 -->|"未签收"| T2
    L1 -->|"已签收"| T4["T4 分册详设与装配表：实读源码落反浅表4锚点 + 4行客观设计表（小单免） + Schema/DDL + 《业务链路装配表》 + fa-ti-adversarial-doubt【阴】"]
    T4 --> A2["锁点②前互斥审计：shi-code-team-qa 审契约矛盾与断链（绝不重审①，分级裁决）【阴】"]
    A2 --> L2{"停回合：用户签收锁点②？"}
    L2 -->|"有矛盾"| T4
    L2 -->|"已签收"| T5["T5–T6 编排与用例前置：fa-code-wbs-concurrency 零重叠任务书 + fa-code-testcase-issue 用例池【阴】"]
    T5 --> A3["锁点③前互斥审计：shi-code-team-qa 审目录互踩与主路漏测（绝不重审②，分级裁决）→ 锁点③放行【阴】"]
```

## 原则

1. **项目白板与封版唯一自洽审**：多轮探讨建持久化 Markdown 白板，每轮共识、修正与待定项**去重归位**。**草稿期禁拉审**；仅白板封版升格 HLD 正本交签收前做唯一 1 次 0 压缩只读自洽审（分级裁决），与锁点①前审合一不重审。
2. **三锁点互斥审（草稿禁审、不重审、禁评无基准审美）**：`shi-code-team-qa` 0 压缩只读、分级裁决、只拦 P0/P1、P2 放行——① 锁点①审 HLD/T1–T3 定稿（含无 HTML 纯架构；一致性、Parity Matrix、假设、对等表、漏项及中大型必附 `fa-ti-adversarial-doubt` 4 行客观设计表与 3D 回归排查，缺表/拍脑袋判 P1、轻活豁免，**禁翻方向与无基准审美**）；② 锁点②审 T4 详设与装配表契约断链及 4 行表兜底闭环（兼容 `fa-ti-adversarial-doubt`，不重审①）；③ 锁点③审 T5 分工互踩与 T6 主路漏测（不重审②）。
3. **三道停回合锁点**：依次签收 **锁点 ①（T3 总参照与原型）** → **锁点 ②（T4 契约与装配表）** → **锁点 ③（T5–T6 分工与用例）**，禁抢跑写码。
4. **Parity Matrix + 对等表 + 基准端 1:1 清单 + 4 表**：重构签旧功能留/删对账表（未明签删一律保留）；多端签《跨端能力对等表》（同步实现或明签延后）；**有既有参考端或定稿原型时，T5 派活前必从基准端源码/实机抽清「逐控件清单（数量、顺序、矢量或文字形态）、主色板与运行态配置/词库规格」写入派活单，禁只给口号降级**（纯后端/CLI、首创无参考端探索或纯性能重构豁免）；跨端/UI 落 `shu-code-four-tables-parity` 4 表（空载 `<1% CPU`）。
5. **分册详设 + 装配表 + 事前质疑**：详设分册；T4 必出《业务链路装配表》（缺表禁编码），T5 定链路负责人（大型任务交 `shi-code-team-integrate`）；非平凡契约过 `fa-ti-adversarial-doubt`（`G-doubt-reconciled`）。
6. **T1 能力发现（2 分钟盘家底，防重造轮子）**：T1 动笔前限 **2 分钟只读盘查 3 处**——① **本机工具链**（CLI / MCP / Skill）；② **仓内与自有底座模块**（含同工作区兄弟仓与 `DM`，衔接 `fa-code-design-review`）；③ **现有门禁与测试脚本/框架**（衔接 `fa-code-verify`）——在白板产出 **`≤ 5` 行《可复用资产清单》**（资产面｜可复用项｜复用/禁重造约定），带入 T4/T5。*豁免：小型任务（`≤ 2` 文件、文案/配色微调）与 `shi-code-hotfix` 免单列；禁借盘点重构建或盲装新工具。*
7. **反浅表设计 4 项实证硬锚点与轻量通道红线**：设计稿必基于**实读受影响全量源码与卡片原文**产出，中大型设计须同步附 `fa-ti-adversarial-doubt` 4 行客观设计表（先审旧账 / 质量底线 / 效率与成本 / 主动剪枝，轻活豁免），缺任一项视为浅表大纲（未完成 S2）、禁呈拍板禁放行施工——① 逐文件/逐卡精确改点（`file:line` 或章节）及体量边界；② 跨模块/上下游口径冲突排查与豁免边界；③ 机械转门禁清单与物理互斥白名单；④ 可实跑验收矩阵。**严禁薄主控自写浅表大纲代独立架构岗**；`2–8` 文件轻量通道遇改引擎/顶层契约/跨端状态机禁走轻量通道，须派独立 `架构`。

## 执行清单

1. **T1 建白板+能力发现**：建白板，2m 盘家底出 ≤5 行《可复用资产清单》（≤2 文件豁免），先只读审旧方案、摊假设、签 Parity Matrix、核底座，多端/复杂术语建 `GLOSSARY.md`
2. **T2 减法+ADR**：定分层红线、难点减法 `A/B/C`、记 ADR 与 `Out of Scope (Deferred)`
3. **T3+锁点①审**：拆 3 级功能、签对等表与 4 表、UI 出白底 `.html` 原型（纯架构用封版白板）→ 锁点①审（与封版审合一，分级裁决）→ 签收 锁点 ①
4. **T4+锁点②审**：实读源码落反浅表 4 锚点与 4 行客观设计表（中大型必附、轻活豁免）、分册锁 Schema/DDL/错误码与装配表，过 `fa-ti-adversarial-doubt` → 锁点②审（不重审①）→ 签收 锁点 ②
5. **T5–T6+锁点③审**：按 `fa-code-wbs-concurrency` 与 `shu-ti-dynamic-scheduler`（中大型填 5 字段排班单与 3/5 车窗口，小单豁免）划零重叠分工与链路负责人（带资产清单；有参考端附基准端逐控件/色板/词库规格），按 `fa-code-testcase-issue` 写前置用例 → 锁点③审（不重审②）→ 签收 锁点 ③

## AI 做不到的

确认假设、明签 Parity Matrix 删减与对等表延后、拍板原型视觉、裁决 2 轮审计分歧、批底座扩展与放行三道锁点，须用户决定。

## 做法

### T1–T6 环节与锁点前互斥审计速查表

| 环节 | 阴/阳 | 卡号 / 锚点 | 产出、审计重点与关口 |
| --- | --- | --- | --- |
| **T1 盘存** | 阳 | `dao-code-arch` + `fa-code-deep-analysis` | ≤5 行《可复用资产清单》、假设、Parity Matrix、白板（草稿禁审） |
| **T2 减法** | 阳 | `dao-code-arch` + `fa-code-deep-analysis` | 分层目录、ADR、`Deferred` |
| **T3 总参照** | 阳 | `fa-code-design-review`、`shu-code-four-tables-parity` | 封版白板(HLD)/白底原型 + 对等表 + 4 表 → 锁点①审（合一）→ **锁点 ①** |
| **T4 详设** | 阴 | `fa-code-design-review`、`fa-ti-adversarial-doubt` | 实读源码反浅表 4 锚点 + 分册详设 + 装配表 → 锁点②审（不重审①）→ **锁点 ②** |
| **T5 编排** | 阴 | `fa-code-wbs-concurrency` | 零重叠任务书 + 资产清单 + 链路负责人 + 有参考端逐控件/色板/配置清单 |
| **T6 用例** | 阴 | `fa-code-testcase-issue`、`qi-code-testcases` | 细粒度用例池 → 锁点③审（不重审②）→ **锁点 ③** |

- **四档裁剪与禁跳审指针**：四档完整门槛与免审边界见 `fa-code-wbs-concurrency`（中型合锁点①②审、**S3 必过独立 QA 锁点③审（禁追认）**；轻通道/小型走 10–30 行简设 + S3 前置合审；`shi-code-hotfix` 仅 30m P0 延后前置审并强保 H5 核对）；重大换代刷 L1 私有包。

## 做到什么算好

- T1 资产清单带入详设/派活零重造，设计实读源码落齐反浅表 4 锚点；共识 100% 沉淀白板、草稿 0 乱审；三锁点各 1 次互斥审，0 重审、0 翻方向与无基准审美；执行零猜字段、零互踩。

## 为什么成立

80% 返工源于假设未摊牌、浅表大纲、重造轮子、契约断链或用例漏主路；能力发现 + 反浅表 4 锚点 + 锁点互斥审拦截结构硬伤。

## 什么现象说明它可能错了

- 频追问字段、多端分叉、控件/词库缩水、互踩或凭浅表大纲开工：锁点②③、反浅表 4 锚点或基准清单漏落，立补；执行重造已有 CLI/MCP、仓内/底座模块或测试脚本：T1 漏盘，立补砍重造；草稿乱审或翻无基准审美：立叫停。

## 来源与继承

- 挂 `shi-code-workflow`，衔接 `shi-code-exec-flow`。
