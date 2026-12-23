---
id: shi-code-hotfix
layer: 势
mode: 固定
title: 轻量紧急热修工作流：小活直派单人、裁剪文档前置与守死真机实证底线
parent: [shi-code-workflow]
uses: [shi-ti-base-roles, dao-code-truth, dao-code-hygiene, fa-code-bug-diagnosis, fa-code-batch-train]
use_when: 符合 fa-ti-judge P0a/P0b/P0c 客观分级（全局 P0 WIP ≤ 1）的线上阻断故障、算力失控或用户特批紧急止血时
not_when: 非 P0 常规功能/体验优化、跨多模块架构重构、新增界面或修改公共协议/底座边界时（一律走 shi-code-workflow）
problem_types: ["紧急止血被重型SOW归档拖慢", "小活拉一堆中层管理与串联集成岗内耗", "热修跳过真机实证导致二次故障", "把大需求或普通P1伪装成P0热修绕过评审"]
preconditions:
  - 已按 fa-ti-judge 核实属真 P0（P0a/P0b/P0c）且全局 P0 WIP ≤ 1，附 1 句客观事实实证
  - ≤ 2 文件走单人 30m 极速通道；> 2 文件真 P0 留场景 2 高优但升格领域架构师 + 定向 S5a
  - 具备对应目标真实宿主或真机的最小验证路径
lifecycle: 在用
version: 5
derived_from: 继承 shi-code-workflow；v5（DAO-105）对齐 hotfix/p0-* 分支与 P0 WIP ≤ 1、区分 ≤2f/>2f、支持 cherry-pick 进 release/* 并统一四级术语与中层口径
---
# shi-code-hotfix 轻量紧急热修工作流

## 交互时序图

```mermaid
sequenceDiagram
    participant U as 用户
    participant L as 薄主控
    participant Dev as 单执行岗（≤2f直派 / >2f升架构师）
    participant V as 轻量独立核对（测试/质检）
    participant DAO as 体层 dao 工具与规则库

    U->>L: 报告线上阻断故障或单点紧急回归（真 P0）
    L->>DAO: 按 fa-ti-judge 核 P0a/b/c（WIP≤1），开 dao 任务（≤2f不拉中层）
    L->>Dev: 直派执行岗定根因并做最小修复（>2f升格领域架构师+定向S5a）
    Dev->>DAO: 调 dao select-chain 选 dao-code-truth 与 fa-code-bug-diagnosis
    Dev->>Dev: 隔离复现 → hotfix/p0-<单号>-<主题> 最小改动 → 补回归单测 + 真宿主实证
    Dev->>DAO: 一步 dao finish 附命令退出码与实证路径
    Dev-->>L: 交回最小 diff、单测与真机/真宿主实证
    L->>V: 拉 1 轮轻量独立核对（零自证、不降底线）
    V->>DAO: 复核 diff 与实证落 dao review
    V-->>L: 核对通过（合 trunk；有活跃 release/* 时 cherry-pick 同步）
    L->>U: 呈修复指纹与实证请用户拍板发布，收尾补回归用例与复发记账
```

## 执行流程图

```mermaid
flowchart TD
    H0["拿到紧急故障：先按 fa-ti-judge 验真 P0（P0a/b/c，WIP≤1）并判是否 ≤2 文件"] --> HG{"是否非P0或涉改架构/公共契约/新界面？"}
    HG -->|"是"| HBACK["立即中止热修，切回 shi-code-workflow 排入批次"]
    HG -->|"否（真 P0）"| H1["S0 开账：建问题单 + 开 dao 任务（≤2f直派单人 / >2f升格架构师+定向S5a）【阴】"]
    H1 --> H2["最小复现：走 fa-code-bug-diagnosis 锁单一根因并向上确认非架构失守【阴】"]
    H2 --> H3["最小修复：切 hotfix/p0-<单号>-<主题> 改最小必要代码 + 补自动化回归单测【阴】"]
    H3 --> H4["真宿主实证：跑受影响门禁 qi-code-build-gates + 真机/真宿主实跑留证【阴】"]
    H4 --> H5["轻量独立核对：常驻 Clean 1 轮直验 diff 与实证（最多 2 轮封口，非0审）【阴】"]
    H5 --> H6["同步与回流：合 trunk（有 release/* 则 cherry-pick 同步）+ 关单补回归用例与复发记账【阴】"]
```

## 原则

1. **真 P0 硬门槛与按规模分流（全局 `P0 WIP ≤ 1`）**：仅符合 `fa-ti-judge` P0a/P0b/P0c 且附 1 句客观实证才可走场景 2 插队；**`≤ 2` 文件单模块热修**由薄主控直派 1 个执行 AI 30m 极速止血，**不拉中层管理与串联集成岗**；**`> 2` 文件的真 P0** 保留场景 2 最高优先级，但须升格领域架构师把关并走定向 `S5a` 验证，严禁裸改。
2. **只裁剪重文档前置，绝不裁剪实证与洁净底线**：允许跳过 S1–S2 重型 SOW/HLD 归档（先修后补账），但**绝对不可跳过**真实目标宿主/真机复现验证、零宿主污染、正式签名与 `dao oss-check` 泄密扫描。
3. **一单一条根因 + 双向分支同步（`trunk` ↔ `release/vX.Y.Z`）**：热修分支统一命名 **`hotfix/p0-<单号>-<主题>`**，严禁夹带无关重构或新需求；合回 `trunk` 后若存在活跃发版分支 `release/vX.Y.Z`，通过 **`git cherry-pick`** 同步打 `rc.(N+1)`（若在 `release/*` 上直修必反向合回 `trunk`，严禁向不可变 Tag cherry-pick）。
4. **轻量独立核对 + 修完必补回归与回流**：哪怕时间紧，仍须独立只读核验 commit、退出码与真实运行实证（1 轮直验，返修仍守 `≤ 2` 轮）；止血后 24 小时内补齐回归测试与 `dao` 复发记录，绝不让同一故障热修第二次。

## 执行清单

1. **S0 建单判级**：按 `fa-ti-judge` 核实 P0a/P0b/P0c（全局 `P0 WIP ≤ 1`），建单开 `dao` 任务（`≤ 2` 文件直派单人，`> 2` 文件升格领域架构师）
2. **最小复现**：按 `fa-code-bug-diagnosis` 在隔离环境或真机稳定复现，锁死单一根因
3. **最小修复**：切 `hotfix/p0-<单号>-<主题>` 分支做最小修改，补自动化回归单测，跑通受影响 `qi-code-build-gates`
4. **真宿主实证**：在真实目标运行态或真机核验修复生效并留存一手证据
5. **轻量独立核对**：交零上下文只读测试/质检 1 轮直验 diff、退出码与实证（`> 2` 文件补定向 `S5a`），防引入回归
6. **同步与回流**：合入 `trunk`（有活跃 `release/vX.Y.Z` 时 cherry-pick 同步），关单、补录回归测试例并登记复发根因

## AI 做不到的

批准紧急热修跳过常规批次直接发版或推送 `main` 主干，批准 P0c 特批插队，以及决定带未知风险强行上线止血，必须由用户明确拍板。

## 做法

### 相对 `shi-code-workflow` 的显式裁剪覆盖表

| 阶段 ID | 相对父卡调整 | 硬约束 |
| --- | --- | --- |
| **S1–S2 设计文档** | **替换**：跳过重型 SOW/PRD/HLD 归档，问题单内写清根因与最小修法 | 涉改架构/底座/新界面**立切 `shi-code-workflow`** |
| **S3 测试例** | **替换**：先写最小复现与自动化单测，发版后补正式回归用例 | 严禁完全不补自动化回归测试 |
| **S4–S6 开发/验/发** | **保留（不可覆盖）**：独立分支 + 门禁 + 轻量独立核验 + 真机实证 + 泄密扫描 | 验证面收敛到受影响端与核心链路，不降真实性 |
| **S7 复盘进化** | **保留**：立即补账与 `dao` 反向张力记录 | 复发写满四要素，推动升级成自动门禁 |

## 做到什么算好

- 阻断故障在最小必要改动内快速恢复，真宿主实证齐全，0 次因热修引入二次故障。
- 发版后自动化回归测试已落仓，同类故障零二次热修。

## 为什么成立

紧急止血死走 8 阶段重归档会耽误恢复，不立硬底线又会沦为野蛮改代码通道。用小活直派 + 显式裁剪表守死真机实证与独立复核，既快又稳。

## 什么现象说明它可能错了

- 连续把多模块新需求伪装成热修绕过原型与架构评审：流程腐化，立刻强制切回 `shi-code-workflow`。
- 热修上线 48 小时内同根因二次热修：只在表层打补丁未向上修根因，立刻切入架构排查。

## 来源与继承

- 继承自 `shi-code-workflow`，引用 `shi-ti-base-roles`、`dao-code-truth`、`dao-code-hygiene`、`fa-code-bug-diagnosis`。
- 落位 `yong/code-flow/shi/public/workflow/`。
