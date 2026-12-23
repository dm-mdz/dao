---
id: shi-code-de-entropy
layer: 势
mode: 固定
title: 开发期重型架构降熵流（先骨后肉、XL 写栅栏、三阶施工与门禁固化）
parent: [shi-code-workflow]
uses: [dao-code-arch, dao-code-truth, dao-code-hygiene, fa-code-de-entropy-triage, fa-code-batch-train, fa-code-branch-issue-merge, fa-code-verify, shu-code-floor-guard-ratchet, shu-code-worktree-merge, shu-ti-blind-review, shu-ti-handoff, fa-ti-revise]
use_when: 开发中、大模块拼装后或封版前出现骨架漂移、平行实现堆积或复杂度失控，需先正骨架再清表层的重型架构降熵（batch/b00-cleanup）时
not_when: 上线稳态期单点小病清扫（走 shi-code-maint-loop）；30 分钟线上热修（走 shi-code-hotfix）；常规新功能研发（走 shi-code-think-flow 与 shi-code-exec-flow）
problem_types: ["按高收益低风险避重就轻在歪骨架上擦地板", "大重构没补契约测试就动刀", "新旧实现并存留僵尸代码", "降熵缺独立单据或中途乱拉质检", "清完不固化门禁很快回退"]
preconditions:
  - 已锁定基线分支、全量测试与静态门禁命令，并明确底座/主界面/对外协议等拍板红线目录
  - 已在 dao 开任务（问题单服务或本机账本就绪），支持独立 git worktree
lifecycle: 在用
version: 6
derived_from: 继承 shi-code-workflow；v6（DAO-105）对齐场景 3、领域架构师、常驻 Clean 优先、batch/b00-cleanup XL 写栅栏（不冻无冲突测试）与批次术语
---
# shi-code-de-entropy 开发期重型架构降熵流

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 架构师（用户）
    participant L as 薄主控
    participant Arch as 架构/诊断员
    participant Exec as 执行线（领域架构师/开发）
    participant Test as 测试岗
    participant QA as 独立审计/质检（常驻Clean优先）
    participant DAO as 体层 dao 工具与规则库

    U->>L: 发起开发期架构降熵批次（batch/b00-cleanup）
    L->>DAO: 开 dao 任务并锁定红线目录与 XL 写代码栅栏
    L->>Arch: D1 只读全盘体检（0 改动）
    Arch->>DAO: 按 fa-code-de-entropy-triage 五维量化扫与三阶分级
    Arch-->>L: 交分级清单与目标新骨架草案
    opt 动骨架/公共协议/主界面进白板
        L->>QA: 新骨架定稿交用户拍板前补 1 次独立设计审计（禁评无基准审美，≤2 轮）
        QA-->>L: 设计审计 PASS
    end
    L->>U: D2 纯白底《体检总表》+ 白板定骨（第1次介入）
    U-->>L: 拍板范围与新骨架
    L->>U: D3 先报单号清单，每项建独立问题单
    L->>Exec: D4 独立 Worktree 三阶施工（正骨→收中层→清表层，半截禁拉审计）
    Exec->>DAO: select-chain 选卡，1 单 1 提交，一步 finish
    Exec-->>L: 三阶清旧完毕（跨轮写独立岗位交接单自主换 0 压缩新会话）
    L->>Test: D5 全量测试、门禁与真机回归（写栅栏不冻无冲突测试）
    Test-->>Exec: 缺陷一题一单打回复测
    Test-->>L: 整批全绿
    L->>QA: 全量回归全绿后 1 次常驻 Clean 代码终审（≤2 轮）
    QA->>DAO: 按 shu-ti-blind-review 落 dao review
    QA-->>L: PASS
    L->>U: D6 交《清扫前后硬证据对照报告》总验（第2次介入）
    U-->>L: 拍板合主线，子单下行
    L->>DAO: oss-check，下沉门禁并经 dao report-gap 反哺通用规则（私有包走 dao draft）
```

## 执行流程图

```mermaid
flowchart TD
    D1["D1 只读全盘扫：按 fa-code-de-entropy-triage 五维量化体检（0 改动）【阳】"] --> D2["D2 一表对齐+白板定骨：纯白底《体检总表》（一/二/三阶）+ 大重构进白板画新骨架【阴】"]
    D2 --> D2A["若动骨架/公共协议/主界面：新骨架定稿交用户前补 shi-code-team-qa 1 次设计审计（禁评无基准审美，≤2轮）【阴】"]
    D2A --> G1{"第1次介入：架构师拍板？"}
    G1 -->|"调整"| D2
    G1 -->|"放行"| D3["D3 逐项提单：先报单号清单，每项建独立问题单挂总单下【阴】"]
    D3 --> D4A["D4 一阶正骨架：batch/b00-cleanup 立 XL 写栅栏（不冻无冲突测试），补契约测正骨删净旧实现【阴】"]
    D4A --> D4B["D4 二阶收中层：合平行实现、砍薄转发层、拆隐式耦合【阴】"]
    D4B --> D4C["D4 三阶清表层：骨架稳后清生产无引用孤儿、死码与告警【阴】"]
    D4C --> D5T["D5 全量实测：全量测试+门禁+真机回归【阴】"]
    D5T --> TG{"测试全绿？"}
    TG -->|"有缺陷"| D4A
    TG -->|"全绿"| D5Q["D5 代码终审：常驻 Clean 优先 shi-code-team-qa 冷盲审1次（≤2轮）【阴】"]
    D5Q --> QG{"终审PASS？"}
    QG -->|"真P0/P1"| D4A
    QG -->|"PASS"| D6["D6 总验收+固化（第2次介入）：交 6 项指标对照报告→合主线、子单下行、下沉门禁反哺 dao【阴】"]
```

## 原则

1. **先骨后肉 + `batch/b00-cleanup` `XL` 写代码栅栏（不冻无冲突测试）**：严禁按“高收益低风险”先擦地板，须依 `fa-code-de-entropy-triage` 按**一阶正骨架 → 二阶收中层 → 三阶清表层**推进；动刀前查篱笆并补核心契约测试，每单迁完当场**删净旧实现，禁新旧并存**；按 `fa-code-batch-train` 在物理批 `batch/b00-cleanup` 上立独占 **`XL` 写代码栅栏**（属合法 `< 40%` 豁免，但**绝不冻结无冲突真机测试**）；封版降熵同步裁剪连续稳定无故障、达退出条件的**导入期临时诊断探针**（`diagnose`/`probe`），**保留常驻最小只读运维集**（`display`/`status`/`dump`）。
2. **架构师介入 2 次（D2/D6）+ 红线进白板定稿前补设计审计**：① 只读扫完交**纯白底可勾选《体检总表》**（标一/二/三阶）；大重构若动**骨架、公共底座、主界面布局/交互或公共协议**进白板画清目标新骨架，**新骨架定稿交用户拍板前补 1 次 `shi-code-team-qa` 独立设计审计**（只查契约/边界/断链矛盾、禁评无基准审美、≤2 轮），再交架构师一次拍板；② 全测与代码终审后交 6 项硬指标《对照报告》一次总验收。
3. **先报单号独立建单 + 隔离 1 单 1 提交**：先报单号清单，确认项**各自建独立问题单**挂本批降熵总单下；独立 Worktree 内结构与业务分离，**1 单 1 干净提交**（禁擅自 push）；跨轮靠独立岗位交接单（`≤ 2 KB`，不抢写全局 `STATE.md`）由管理者自主换同模型 0 压缩新会话继承原 Worktree。
4. **施工半截禁乱审 + 全绿后常驻 Clean 优先终审（≤ 2 轮）**：三阶施工半截禁拉审计；全量回归全绿后由 **`shi-code-team-qa`（首选常驻独立 QA `Clean Fresh Session` 重建，忙时弹性分身）** 做 1 次独立代码终审（≤ 2 轮封口、只拦真 P0/P1、P2 记账放行、禁改无基准审美），高频坏味道下沉自动门禁，**框架/公有规则缺口走 `dao report-gap`，仅本项目私有包走 `dao draft`**。

## 执行清单

1. **D1 只读扫**：按 `fa-code-de-entropy-triage` 五维量化体检并盘点已达退出条件的导入期临时诊断探针（`diagnose`/`probe`），0 改动
2. **D2 定表定骨（第 1 次介入）**：交纯白底《体检总表》+ 白板新骨架；若动骨架/公共协议/主界面，新骨架定稿交用户前补 1 次独立设计审计（禁评无基准审美，≤2 轮），再请架构师拍板
3. **D3 逐项提单**：先报单号，每项建独立问题单挂总单下，按骨→中层→表层排序
4. **D4 三阶施工**：物理批 `batch/b00-cleanup` 立 `XL` 写代码栅栏（不冻无冲突测试），一阶补契约测正骨 → 二阶收中层 → 三阶清表层与达退出条件的临时探针（留常驻只读运维集）；删净旧码、1 单 1 提交；跨轮写独立交接单自主换新会话
5. **D5 全测+代码终审**：全量回归与真机全绿 → `shi-code-team-qa`（常驻 Clean 优先）1 次冷盲代码终审（≤ 2 轮）
6. **D6 总验+固化（第 2 次介入）**：交 6 项对照报告一次合主线、子单下行、过 `dao oss-check`、下沉门禁并走 `dao report-gap` 反哺通用规则（仅私有包走 `dao draft`）

## AI 做不到的

拍板《体检总表》与白板新骨架、批准改动底座/主界面/公共协议、裁决 2 轮设计或代码审计分歧、总验合主线与推远端、以及批准框架解锁与 `dao` 改卡提案，须架构师本人决定。

## 做法

| 环节 | 负责岗 | 核心依据卡 | 放行关口 |
| --- | --- | --- | --- |
| **D1–D2 体检定骨** | `架构` + `质检` + `薄主控` | `fa-code-de-entropy-triage`、`dao-code-arch` | 五维量化表 + 动骨架/协议/主界面定稿前设计审计 + 第 1 次拍板 |
| **D3–D4 提单三阶施工** | `薄主控` + `领域架构师/开发` | `fa-code-branch-issue-merge`、`shu-code-worktree-merge` | `batch/b00-cleanup` 写栅栏 + 独立单号 + 1 单 1 提交 + 旧码清零 |
| **D5 全测 + 代码终审** | `测试` → `质检` | `fa-code-verify`、`shu-ti-blind-review` | 全量回归全绿 → 常驻 Clean 优先终审 PASS（≤2 轮） |
| **D6 总验与防回归** | `薄主控` + `架构师` | `shu-code-floor-guard-ratchet`、`fa-ti-revise` | 6 项硬指标达标 + 架构师第 2 次拍板 + 门禁下沉 |

## 做到什么算好

- 骨架顺直、新旧代码零并存、达退出条件的导入期临时诊断探针已裁剪（常驻只读运维集完好）、1 项 1 独立单与 1 干净提交，架构师高效介入 2 次。
- 6 项对照指标全面改善，高频坏味道已下沉为自动门禁，动骨架/协议/主界面定稿前已过设计审计，全测全绿后代码终审 2 轮内 PASS。

## 为什么成立

歪骨架上先清表层警告，动大重构时前功尽弃；把五维体检与量化标准交给 `fa-code-de-entropy-triage`，本流锁死「正骨 → 收中层 → 清表层」、新骨架定稿前排雷与 2 次介入节奏，既敢动深水区又不返工。

## 什么现象说明它可能错了

- 未定新骨架先清表层警告致返工，或动核心骨架/协议/主界面跳过定稿前设计审计：回 D2 补齐。
- 新旧代码留开关并存，或施工半截频繁拉审计：违背删旧闭环与全绿后终审铁律，立纠。

## 来源与继承

- 继承 `shi-code-workflow`（场景 3），调用 `fa-code-de-entropy-triage`、`fa-code-batch-train`、`shu-code-worktree-merge`、`shu-code-floor-guard-ratchet`、`shu-ti-blind-review`、`fa-ti-revise`，落位 `yong/code-flow/shi/public/workflow/`。
