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
version: 19
derived_from: 继承自 shi-ti-update-flow（v13–v18 DAO-130–150）；v19（DAO-151/S1228-232222/233202）对齐2跳快道二级git diff HOLD把关与永久防脑裂/Mermaid扫雷指针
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
    L->>Q: 全绿后唯一 1 次 0 压缩独立终审（shi-ti-update-qa，规则取代查 STALE_CONFLICT/DIAGRAM_DRIFT）
    Q->>DAO: 落 dao review 输出 review_ref
    opt QA 终审后 <=3f/<=50L 零设计漂移定点微修（2 跳快道）
        L->>Dev: 2 跳直派原开发并抄送 Des
        Dev-->>Des: 并行/合干前交真实 git diff 做 1 眼产后设计一致性快核（Des 具立停 HOLD 否决权）
        L->>T: 改动后必经体·测试实测复绿（禁跳 QC）
        T-->>Q: 复测全绿后再交体·质检复审签发 PASS
    end
    L->>DAO: 呈用户批后调 dao approve（不亲自 write）
    L->>Dev: 交批准凭证，由体·开发调 dao write 同步落盘（机械 U5 可 2 跳并回传 SHA 抄送 Des）
```

## 执行流程图

```mermaid
flowchart TD
    UR0["收到体层升级任务（--flow ti）"] --> UR1{"改动体量分档？"}
    UR1 -->|"纯注释/格式/单行错别字折叠（≤2文件，零语义变更）"| UR2["小改折叠豁免：体·开发出 3 行改点与验证法（--scale small --brief-design）+check → 主控核 diff 报用户 approve → write"]
    UR1 -->|"中小实质升级（未达大型门槛，动逻辑/引擎/配置/语义）"| UR3["四维全展：体·设计详设 + U1 前置三合一轻量审 → 开发 → 测试 → U4 唯一终审"]
    UR1 -->|"大型升级（实质多逻辑≥5文件/新接口/改道法/跨流，单逻辑机械同步除外）或多轮封版白板"| UR4["四维全展 + U1 完整只读审（合一不重审） → 开发 → 测试 → U4 唯一终审"]
    UR3 --> UR5["薄主控/用户 approve → 体·开发凭批 write（机械 U5 可 2 跳并回传 SHA 抄送体·设计；<=3f/<=50L 2 跳微修必经体·测试复绿+合干前体·设计真实 git diff HOLD 快核+体·质检复审） → resolve-gap 销账 → 必重锁 dao lock"]
    UR4 --> UR5
    UR2 --> UR5
```

## 原则

1. **通用团队规矩与双态动态调度指针**：四维结构、并发矩阵（常态 `≤ 5/7`、用户明批冲刺 `≤ 9` 自动回落、单机重构建 `≤ 2`，详 `fa-ti-orchestrate`）、目录物理互斥、同岗续聊与水位换班全按 `shi-ti-base-roles` 与 `code-flow`（`shi-code-team`）执行；中大型多车厢排班、空闲预派三检与薄主控 1 秒三眼观测按 **`shu-ti-dynamic-scheduler`** 执行（6 字段排班 + 吞吐主指标与 3 条队列/物理闸律、0 百分比占用目标，仅无就绪下车活才入排空，QC/QA `>=3` 刹车不拦下车编码/设计）。
2. **体层升级权责硬隔离（起草 / 实测 / 终审 / 拍板 / 落盘分清）**：
   - **薄主控**：统筹、呈用户拍板、向质检提供并核验 1 号槽 `boss_context_and_intent`（`≤ 30` 行，0 开发辩解，`shu-ti-handoff`）、落账 `dao approve`（绝不亲自 `dao write`，**严禁在对话内自写浅表大纲代独立 `体·设计` 岗**）；
   - **体·设计**：只读摸底、承接 U0/U1 事前对抗质疑补漏（`fa-ti-adversarial-doubt`）、机械转门禁、出详设与互斥表；
   - **体·开发**：改引擎/体卡/文档、起草 `draft`/`batch-draft`、**凭非本人批准凭证执行 `dao write`**（同 OS 动引擎仅 U2 编译 1 次落产物+SHA-256 供 U3/U5 复用，禁私自 `git commit`/`push`）；
   - **体·测试**：专跑框架实测（复用 U2 同 SHA-256 产物 0 秒重编；只测不代修，打回原开发亲自复测）；
   - **体·质检**：守禁跳审、**反过度工程双向护栏**（既拦违规降档也拦把简单单逻辑小改强拉重仪式，`S1228-210817`）与两级 QA（日常 QA 担 U1/`S5a`，唯一待命波尾异构终审员仅发版/大波尾召 1 次、模型中立）——严守 U1 三件套合一审（**禁沾 U0 草稿**；2 轮纸面歧义仅 QA/P1 R3 总监可授不可合入 `EMPIRICAL_SPIKE_REQUIRED`）+ U4 全绿后唯一终审（`shu-ti-blind-review` 两段式冷盲、0 压缩只读、P0 槽位① 填表分轨裁决，并核 Gate 1 `ERR_MAJOR_PROMOTION_UNAPPROVED` P0 与 Gate 2 `JARGON_OR_AMBIGUOUS_REPORT` P1/`dao check-prose`）。
3. **逻辑复杂度判轻流程、0 重叠并行 WT 与 3 类免审边界**：按**核心逻辑复杂度**定档——动引擎/配置/顶层道法/实质多逻辑跨层大改（`> 2` 文件，单一规则/命名纠偏引发的机械联动同步除外）必派独立只读 `体·设计` 落盘详设并过 U1+U4（`require_artifacts_stages=["U2","做"]` 硬拦）；**单一规则/命名小改即便触发 `> 3` 个文档/模板/SHA 机械同步仍属 `small` 轻流程（免重 U1、QC+QA 合一趟，`S1228-210817`）**。
   - **两档 WT 上限与常驻槽原地复用（`S1230-180343`）**：0 文件重叠新任务直接并开工作树禁等锁——规划常态 WT `≤ 5`（明批冲刺 `≤ 7`），临时加塞 `≤ 3`（含主仓）；**`≤ 5` 帽内常态槽合完切回最新主线 + `git clean -fd` + 删已合临时分支原地复用护 SSD，仅冲刺 `7->5` 缩容或退废弃实验分支才 `git worktree remove --force && git worktree prune`**；纯 `≤ 2` 卡走轻量通道；仅 3 类零行为变更免审。命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 走三栏表确认后 `inject-agents --sync-hosts`（`S1228-211256`）。
   - **2 跳快道二级把关与永久扫雷（`DAO-151` / `S1228-232222` / `S1228-233202`）**：主 U2/`>3f/>50L`/触及 API·契约·架构边界改动 100% 由二级架构师主签；仅终审后 `<=3f/<=50L` 零设计漂移定点修（抄送二级且合干前由二级对真实 `git diff` 做 1 眼产后设计一致性快核，具立停 `HOLD` 否决权）与 0 改写机械 U5（回传终局 SHA `[no-wake]`）走 2 跳（详 `shu-ti-dynamic-scheduler`）；规则取代型升级触发 U1 2 秒 `git grep` 清账表+图文同步、U2 10 秒 5 项硬自检与 U4 `STALE_CONFLICT / DIAGRAM_DRIFT` P1（纯新增/错字/私包/修 Bug 豁免，详 `shi-ti-update-flow`）。
4. **全员入场先读 `shi-ti-update-common`**：四个执行/监督升级岗进场先过框架专属公共红线。

## 执行清单

1. 按核心逻辑复杂度判定升级档位：零行为小改折叠 / 轻流程 `small`（单逻辑机械同步，免重 U1、QC+QA 合一）/ 中小实质升级 / 大型升级
2. 为每个活跃岗位指定 `--flow ti` 与专属 `--name` 身份前缀（如 `体·开发-引擎`、`体·开发-体层`）
3. 并行派工前落盘物理文件白名单与禁碰区（中大单按 `shu-ti-dynamic-scheduler` 填 6 字段排班、守吞吐主指标与队列/物理闸律，0 百分比占用目标），0 文件重叠直接并开工作树（规划 `≤ 5`/冲刺 `≤ 7`/加塞 `≤ 3` 含主仓，**`≤ 5` 常态槽合完切最新主线+`git clean -fd`+删已合临时分支原地复用，仅冲刺 `7->5` 缩容或退废弃分支才 `remove && prune`**；车厢守常态 `≤ 5/7`、明批冲刺 `≤ 9` 回落，详 `fa-ti-orchestrate`）
4. 终审通过后严守「`approve` → 体·开发凭批 `write` → `dao resolve-gap` 销账 → 动引擎传 `-PrebuiltBin`/`-PrebuiltSha256`（`--prebuilt-bin`/`--prebuilt-sha256`）装机 → 命中 `[ACTION_REQUIRED: AGENTS_RECONCILE]` 走三栏确认+`inject-agents --sync-hosts` → 重锁 `dao lock`」；推后按 `shi-ti-update-flow` ④c 通知受影响一级主管；常态落 `trunk`，合 `main` 须过 `oss-check`/`oss-export` 与拍板

## AI 做不到的

批准体层卡片与引擎落盘、开关 `dao lock` 框架锁、授权越界修改，以及拍板 P0 同根因 2 轮 / 硬顶 4 轮 / P1 4 轮质检后未决架构分歧，必须由用户决定。

## 做法

### 一、体层自升级岗位权限速查表

| 岗位 | 必读岗位卡 | 允许写盘范围 | 体层专属 `dao` 动作 |
| --- | --- | --- | --- |
| **薄主控** | `shi-ti-lead` | 仅白板与台账（禁代写 U1 设计） | `queue`（U0 核 `user_quotes`，缺原话先查源）/ 呈用户批后 `approve`（禁亲 `write`） |
| **体·设计** | `shi-ti-update-design` | 仅设计文档 | 只读查库 + `卡库体检`/`shu-ti-meditate-replay` + 阴阳三问下沉 + 反浅表 4 锚点与验收矩阵 |
| **体·开发** | `shi-ti-update-dev` | 独占白名单内源码/卡/文档 | `check` / `couple-check --diff-fidelity` / `draft` / `batch-draft` / 凭批 `write` |
| **体·测试** | `shi-ti-update-test` | 仅临时测试目录 | 0 泄漏单测 / 同步守卫 / 全流 `check` / `oss-export` / `install.{sh,ps1}` |
| **体·质检** | `shi-ti-update-qa` | 严格只读 | `trace` / `review` / `report kind=交付体征`（产线仍守 U1/U4 唯二关口；薄主控 3 节点治理受审与 3 类异常只读直通另见 `shu-ti-director-audit`） |

## 做到什么算好

- 岗位边界清晰，0 例自批自写、0 例主控越界写盘、0 例小错别字走重阵型、0 例并行互踩文件。

## 为什么成立

体层是全仓共同地基，通用协作交必装 `code-flow`，这里只钉「批写分离+小改折叠+U1 质检」三把锁，安全轻快。

## 什么现象说明它可能错了

- 并行开发撞改同一文件或抢占 Git 锁：白名单未互斥或私自跑了 `git commit`。
- 质检在替测试跑单测或帮开发改文案：岗位边界混用，立刻打回对应岗位。

## 来源与继承

- 挂在 `shi-ti-update-flow` 下，引用 `shi-ti-base-roles`、`dao-ti-01`、`dao-ti-02`、`fa-ti-orchestrate`，协作基线复用默认必装 `code-flow`（`shi-code-team`）。
- 下挂 `shi-ti-update-common`、`shi-ti-update-design`、`shi-ti-update-dev`、`shi-ti-update-test`、`shi-ti-update-qa`；v8–v14（DAO-105–134）。
