---
id: shi-code-maint-loop
layer: 势
mode: 固定
title: 上线后稳态持续巡检清扫流（真信号触发、轻升重阀门、回流 S0 与汇总勾选）
parent: [shi-code-workflow]
uses: [dao-code-truth, dao-code-hygiene, dao-code-lifecycle, fa-code-de-entropy-triage, shu-code-project-health-audit, fa-code-batch-train, fa-code-bug-diagnosis, fa-code-verify, fa-code-branch-issue-merge, shu-code-worktree-merge, qi-code-build-gates, fa-ti-revise]
use_when: 项目上线进入稳态维护期（由定时巡检或真信号驱动单点清扫）或在活跃多车开发期将巡检产出回流 S0 待排池定级时
not_when: 开发期需大重构或正骨架（走 shi-code-de-entropy）；30 分钟线上阻断热修（走 shi-code-hotfix）；常规新功能研发（走 shi-code-think-flow 与 shi-code-exec-flow）
problem_types: ["无真实信号瞎改代码刷提交", "活跃多车期将巡检小修偷塞在途车", "借日常清扫擅改架构或对外契约", "修一个小告警就弹窗打断架构师", "多处小修塞进同一次提交无法单条回滚", "同类小病反复复发不补门禁和规则卡"]
preconditions:
  - 项目具备自动化回归测试与静态/内存门禁，并区分活跃多车期与上线稳态期
  - 已接入真实信号源（定时巡检、崩溃/报错日志、漏洞扫描、新告警、空载监控）
  - 支持独立 git worktree 隔离修复并生成纯白底可勾选汇总表
lifecycle: 在用
version: 9
derived_from: 继承 shi-code-workflow；v8（DAO-105）；v9（DAO-191/192）齐口车次术语、活跃多车回流 S0 禁塞在途车，并接入 M1 dao-code project-audit 与 4 桶分流
---
# shi-code-maint-loop 上线后稳态持续巡检清扫流

## 交互时序图

```mermaid
sequenceDiagram
    participant Sig as 定时巡检/真实信号
    participant Patrol as 巡检清扫员
    participant Dev as 清扫开发（隔离区）
    participant L as 薄主控
    participant U as 架构师（用户）
    participant DAO as 体层 dao 工具与规则库

    Sig->>Patrol: M1 触发真信号（报错/漏洞/新告警/100%死码/空载退化）
    Patrol->>DAO: M2 按 fa-code-de-entropy-triage 过 5 条轻升重红线
    alt 踩中任一红线
        Patrol-->>L: 立停绝不擅改，入重型降熵待讨论清单（转 shi-code-de-entropy）
    else 活跃多车开发期
        Patrol-->>L: 产出全回流 S0 待排池定级（严禁偷塞 ACTIVE 在途车）
    else 上线稳态期零争议客观小病
        Patrol->>Dev: M3 隔离 Worktree 1 问题 = 1 独立提交修绿
        Dev->>DAO: select-chain 选卡，过定向/受影响回归测试与静态/内存门禁，一步 finish
        Dev-->>L: 交单点提交与硬证据（失败/超时单点直接丢弃）
    end
    L->>U: M4 攒 1 张纯白底汇总勾选表（唯一1次介入，点合/丢/转重型降熵）
    U-->>L: 2 分钟点选（禁修 1 个弹 1 次窗）
    L->>DAO: 合入项合记 1 张周期维护清扫总单下挂明细，单点提交合入
    Patrol->>Sig: M5 下轮回看报错/指标（未消写短接力棒续跑）
    Patrol->>DAO: 同类≥2次补门禁并走 dao report-gap（仅私有包走 dao draft）
```

## 执行流程图

```mermaid
flowchart TD
    M1["M1 真实信号触发：定时巡检/崩溃报错/安全扫描/新告警/100%无引用死码/空载退化【阴】"] --> M2{"M2 依 fa-code-de-entropy-triage 过 5 条轻升重红线？"}
    M2 -->|"踩中任一红线"| UP["立即停手绝不擅改：入重型降熵待讨论清单 → 转 shi-code-de-entropy【阴】"]
    M2 -->|"零争议客观小病"| M3["M3 隔离区修复：活跃多车期回流S0禁塞在途车；稳态期1问题=1提交+定向测与门禁【阴】"]
    M3 --> OK{"测绿且未超时？"}
    OK -->|"失败/超时"| DROP["单点丢弃记原因，绝不连累同车"]
    OK -->|"全绿"| M4["M4 汇总勾选（唯一1次介入）：1 张纯白底汇总表点「合 / 丢 / 转重型降熵」【阴】"]
    M4 --> ACT{"逐行点选"}
    ACT -->|"丢弃"| DROP
    ACT -->|"转重型降熵"| UP
    ACT -->|"合入"| MERGE["合记 1 张「第X周/轮维护清扫总单」下挂明细 + 保持单点独立提交合入【阴】"]
    MERGE --> M5["M5 回看与反哺：下轮核指标真消（未消写短接力棒）；同类≥2次补门禁并走 dao report-gap（私有包走 dao draft）【阴】"]
```

## 原则

1. **真信号触发 + 只读体检接入 + 双阶段分流**：
   - 仅由定时巡检或真实运行信号启动——M1 跑 **`dao-code project-audit`**（`shu-code-project-health-audit`，`WT_DIRTY=0`）并拉取高观测维护日志、安全扫描、新告警、零引用死码、空载退化及达退出条件的导入期临时探针（留常驻最小只读运维集 `display`/`status`/`dump`）；无真信号禁瞎改。
   - **4 桶分流与活跃/稳态分轨（对齐 `fa-code-batch-train`）**：仅 **`Act on`** 桶进入修复流（`Consider` 记白板、`Noted` 仅留报告、`Dismissed` 消噪）；活跃多车开发期 `Act on` 全回流 **`S0` 待排池**排入下车次，**严禁偷塞 `ACTIVE` 在途车**；上线稳态期进 M3/M4 单点自治修复，触 5 红线转 `shi-code-de-entropy`。
2. **「轻升重」5 条硬红线阀门（触线即停）**：按 `fa-code-de-entropy-triage` 守死 5 条红线（不改架构/边界、不改接口/协议/底座、不改主界面/交互、不碰无单测硬件底层、无主观风格争议），踩中任一条**立停绝不擅改**，转 `shi-code-de-entropy`。
3. **隔离「1 问题 = 1 独立提交」+ 定向快验 + 防 0 审计阀门**：
   - 动刀前先查篱笆，隔离 Worktree 最小修复按定向测试与静态/内存门禁留证（小点改动增量编译+关联单测+直验，禁盲跑无关全量重构建）；单个失败或超时直接丢弃记因，绝不连累同车。
   - **防 0 审计**：凡实质代码改动（触及业务逻辑、分支控制、资源生命周期、安全校验或运行行为），测通后必补 1 次 `shi-code-team-qa` 轻量独立终审（`≤ 2` 轮封口）；仅三类零行为变更（纯只读巡检、纯注释/格式、单行错别字折叠）免审直入汇总表。
4. **架构师唯一 1 次介入 + 周期总单记账**：跳事前会、**禁修 1 个弹 1 次窗**；按周期攒成 **1 张纯白底汇总勾选表**，2 分钟点「合 / 丢 / 转重型降熵」。合入项合记 **1 张「第 X 周/轮维护清扫总单」下挂明细**，代码保持单点提交随时可 `git revert`。
5. **合后回看 + 复现 ≥ 2 次规则反哺**：下轮核实报错/指标清零（未消写短接力棒续跑）；同类复现 **≥ 2 次**补门禁并经 **`dao report-gap` 提框架/公有规则缺口（仅本项目私有包走 `dao draft`，守框架锁与先审后批）**。

## 执行清单

1. **M1 采真信号**：跑 `dao-code project-audit`（`WT_DIRTY=0`）并拉取维护日志、漏洞、新告警、零引用死码、空载退化及待退坡临时探针；无真信号结束
2. **M2 4 桶与阀门分流**：按 4 桶过滤出 `Act on` 并依 `fa-code-de-entropy-triage` 核 5 红线（触线转 `shi-code-de-entropy`）；活跃多车期回流 `S0` 禁塞在途车，稳态期进 M3
3. **M3 隔离修绿**：独立 Worktree `1 问题 = 1 独立提交`（留常驻只读运维集），过定向/受影响回归测试与静态/内存门禁留证（实质改动必补 1 次轻量终审；仅三类零行为变更免审）；失败/超时丢弃记因
4. **M4 一次勾选（唯一 1 次介入）**：将日志聚类暗病、单点修复与临时探针退坡项汇入 1 张纯白底汇总表点「合 / 丢 / 转重型降熵」；合入项记周期总单下挂明细，单点提交合入并过 `dao oss-check`
5. **M5 回看反哺**：下轮核指标清零（未清写短接力棒）；同类 `≥ 2` 次补门禁并走 `dao report-gap` 报通用规则缺口（仅私有包走 `dao draft`）

## AI 做不到的

在纯白底周期表点「合 / 丢 / 转重型降熵」、批准重型重构、批准推远端/发版、以及批准 `dao` 改卡提案与框架解锁，须架构师本人决定。

## 做法

| 环节 | 负责岗 | 核心依据卡 | 放行关口 |
| --- | --- | --- | --- |
| **M1–M2 信号与分诊** | `巡检清扫员` | `fa-code-de-entropy-triage`、`dao-code-truth` | 高观测模块日志/总账聚类与探针退坡清单 + 5 条红线 0 触碰 |
| **M3 隔离单点修绿** | `清扫开发` | `shu-code-worktree-merge`、`qi-code-build-gates` | 1 问题 1 提交 + 定向/回归测绿 + 前后证据 |
| **M4 周期汇总勾选** | `薄主控` + `架构师` | `fa-code-branch-issue-merge` | 唯一 1 次勾选 + 周期总单 + 单点合入 |
| **M5 回看与反哺** | `巡检` + `dao` 引擎 | `fa-code-de-entropy-triage`、`fa-ti-revise` | 下轮指标清零；复现 `≥ 2` 次补门禁并报 `report-gap` |

## 做到什么算好

- 架构师每周期只看 1 张纯白表花 2 分钟点选 1 次，零反复打扰、零越权、零碎单刷屏。
- 合入点单点可回滚、证据齐全，合后报错与日志暗病清零、临时探针按期退坡（常驻只读运维集完好），同类复发被门禁和规则卡源头止血。

## 为什么成立

稳态上线系统既怕小病积重难返，也怕清扫越界或天天弹窗；把分诊红线与量化标尺收敛到 `fa-code-de-entropy-triage`，本流专注低打扰周期自治与复现反哺，才能长久跑稳。

## 什么现象说明它可能错了

- 无真实信号却频改风格刷提交：立刻叫停。
- 稳态巡检混入改架构/多题大杂烩，或同类告警连扫 3 轮仍复发未补门禁：立转重型降熵或补门禁。

## 来源与继承

- 继承 `shi-code-workflow`（场景 4），与 `shi-code-de-entropy` 形成轻升重联动，调用 `fa-code-de-entropy-triage`、`fa-code-batch-train`、`qi-code-build-gates`、`shu-code-worktree-merge`、`fa-ti-revise`，落位 `yong/code-flow/shi/public/workflow/`。
