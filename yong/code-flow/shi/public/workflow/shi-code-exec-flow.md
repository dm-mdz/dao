---
id: shi-code-exec-flow
layer: 势
mode: 固定
title: 软件研发「执行环节」流程卡（E1–E6：4 层分轮测试、S5a 车次合入与 S5b 封箱终审）
parent: [shi-code-workflow]
uses: [fa-code-wbs-concurrency, fa-code-batch-train, fa-code-bug-diagnosis, fa-code-verify, fa-code-redteam, shu-code-floor-guard-ratchet, shu-code-e2e-penetration, shu-code-cli-multidevice-qa]
use_when: 三道开工锁点签收后，统筹推进 S4–S7 建账修轨、L1 单测、L2a 产后一致性与联调、S5a 车次合入（L2b+冷盲QA）、S5b 封箱全端 L3 与发版前整机终审及收官回流时
not_when: 需求、详设或用例尚未锁定的 S0–S3 阶段（先走 shi-code-think-flow）；或 30 分钟单点紧急热修（走 shi-code-hotfix）
problem_types: ["脱道裸跑失控", "多模块单测通过但联调拼不通", "缺二轮回归导致修A坏B", "写码半截乱拉审计或出版本流程漏发版前整机终审", "跳过OS冷启4项空载CPU与10分钟探索放过低级Bug"]
preconditions:
  - 已完成 shi-code-think-flow 拿到三道锁点与《业务链路装配表》，且已在 dao 开任务
  - 目标仓库支持固定 Worktree 定额、静态门禁与原生打包工具链
  - 已明确本车次阵型与测试裁剪档位（小/轻/中/大；≥3 域大型任务按需启 shi-code-team-integrate）
lifecycle: 在用
version: 25
derived_from: shi-code-workflow；v22–v25（DAO-130/142/148/151）共享区5/7、三档版本1:1与Mermaid 10秒自检/2跳快核同步
---
# shi-code-exec-flow 软件研发「执行环节」流程卡（E1–E6）

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控（老板助理）
    participant DL as 领域架构师（本域想+做）
    participant Dev as 各端开发池（L1单测·常态5/7/明批≤9）
    participant Int as 串联集成岗（≥3域按需L2a）
    participant Test as 测试岗（QC：L2b集成+L3验收）
    participant QA as 审计岗（QA：常驻Clean优先）
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: E1 开任务并校验《业务链路装配表》与 W0 门禁基线
    L->>DL: 冻结跨域契约后下发域目标与白名单（极小单修走独立小修，E2）
    DL->>Dev: 派发固定 Worktree 车厢（同单返修续聊，写码半截禁拉审计）
    Dev->>DAO: 跑 L1 单测/0 警告/0 泄漏/floor-guard，一步 dao finish
    DAO-->>DL: 自动采集实时对话量、压缩次数、真实轨迹与言行对账
    Dev-->>Int: L1 全绿交零件 commit 与指纹（架构师先做产后设计一致性把关）
    Int->>Int: E3 L2a 联调（单/双域由架构师兼；≥3 域按需串联）：0 孤儿贯通
    Int-->>L: 整机贯通送测
    L->>Test: E4 S5a 车次合入：目标栈冒烟 + L2b 一/二轮清零 P0/P1
    Test-->>DL: 域内缺陷第 1 轮直通对应架构师闭环（小型任务直打原开发）
    Test-->>L: 车次测试全绿 → QA 车次冷盲审 PASS 合入目标主干
    L->>Test: E5 S5b 封箱出包（满 3/5 车次在 proj/<name> 封箱）：全端 L3 一/二轮零替身
    Test-->>L: 列车验收二轮 doubles=none 100% 全绿
    L->>QA: S5b 发版前整机终审（常驻 QA Clean 重建，分级裁决）
    QA->>DAO: 核真实轨迹与 diff，按 shu-ti-blind-review 落 dao review
    QA-->>L: 签发 PASS
    L->>DAO: E6 四账清零、dao oss-check 与 model-stats 收官回流
```

## 执行流程图

```mermaid
flowchart TD
    E1["E1 建账修轨：开 dao 任务 + 核装配表 + W0 契约桩与 floor-guard【阴】"] --> E2["E2 L1 单测（开发）：固定 Worktree 车厢并行 + 0警告/单测/0泄漏/floor-guard + 交卷前10秒防打回5项硬自检【阴】"]
    E2 --> E3["E3 L2a 联调（架构师产后一致性把关 + 按需串联）：协议对账/0孤儿贯通送测【阴】"]
    E3 --> E4["E4 S5a 车次合入（QC+QA）：目标栈冒烟 + L2b 一/二轮 + 车次冷盲审 → 合目标主干【阴】"]
    E4 --> E4G{"S5a 车次双关全绿？"}
    E4G -->|"未过（返修或熔断）"| E2
    E4G -->|"合目标主干（累计满3/5车次）"| E5T["E5 S5b 封箱 L3（QC）：proj/<name> 封箱内测非 rc（过终审反合 trunk 打 vX.Y.Z-rc.N），全端冷启/六必测/故障注入/OS 4项/空载/10m探索【阴】"]
    E5T --> E5G{"列车二轮 doubles=none 全绿？"}
    E5G -->|"有缺陷"| E2
    E5G -->|"全绿"| E5Q["E5 S5b 发版前整机终审：常驻 QA Clean 1 次冷盲终审（分级裁决）+ 列车棘轮【阴】"]
    E5Q --> EQG{"审计 PASS？"}
    EQG -->|"大返修/涉设计"| E2
    EQG -->|"终审<=3f/50L零漂移"| E2F["2跳定点微修→抄送二级架构师 git diff 产后快核（HOLD一票否决）"]
    E2F -->|"HOLD/超界"| E2
    E2F -->|"快核放行→定向QC复测"| E5T
    EQG -->|"PASS"| E6["E6 清账回流：dao oss-check + 四账齐平 + model-stats + 清弹性槽+prune【阴】"]
```

## 原则

1. **严禁脱道裸跑 + 轻量通道 + 双联进度表（E1）**：跨文件改版必先 `dao start-task`；大改前落 `W0` 共享契约桩与 `shu-code-floor-guard-ratchet`（不依赖未冻契约的 独立车厢按 `fa-code-batch-train` 增量放行），对齐 S0–S7 逐行不合并**表 A**（并行轻/中/大型多车次配**表 B 第 X 车次与 A/B/C 车厢明细**，跨大阶段更新禁刷屏）；**日常 2–8 文件走轻量通道**（禁引擎/顶层契约/跨端状态机，须派独立架构）：10–30 行简设 → S3 前置合审 → 续聊开发单测直验 → S5 唯一冷盲代码审。
2. **甜点并发 + 按车次共享工作区（`5/7`）5 步双关 + 遇红停线（E2）**：车厢控 3–6 文件、≤1200 行、独占白名单，守 `fa-code-wbs-concurrency` 甜点并发（常态 `5/7`、冲刺 `≤ 9`、重构建 `≤ 2`）；**1 项目 1 共享开发支，1 车次 1 共享 worktree（短命本地 ref/detached HEAD 过关直合共享支，无依赖车次并行直合；节拍上限 `1+3/5+1` = 常态 `5`/明批 `7`，不硬死 `<=5`，禁按人/单/返修/SHA；互斥白名单共享编译、按白名单 `git add/commit` 防 `index.lock`、0 车内微支）**，5 步双关与命名 `stash`（禁裸 `wip:`）见 **`shu-code-worktree-merge`** 与 **`fa-code-batch-train`**；`dao select-chain` 选卡、一步 `dao finish`；遇红走 `fa-code-bug-diagnosis`。
3. **4 层阶梯测试、产后设计一致性把关与 `S5a`/`S5b` 分层（E2–E5）**：
   - **L1 单测（开发）**：0 警告、单测、0 泄漏、`floor-guard`，**不绿不交零件**；
   - **L2a 联调与产后设计一致性把关（领域架构师 + 按需串联）**：下属交付后，架构师对照冻结详设/契约/装配表完成**产后设计一致性把关**防漂移与重复造轮子（**不替独立 QC/QA**）；单/双域由架构师兼 L2a、**`≥ 3` 纵线按需启 `shi-code-team-integrate`**，协议对账、0 孤儿贯通送测；
   - **`S5a` 车次合入（`stage=S5a` · L2b 一/二轮 + 车次冷盲 QA）**：目标栈编译冒烟 + 一轮全链路/重连/打包/CLI 炸缺陷（**域内第 1 轮直通对应架构师，小型任务直打原开发**）→ 二轮复测防「修 A 坏 B」→ 车次常驻 QA Clean 审 PASS 合入 `proj/<name>`（日常小修合目标主干）；
   - **`S5b` 封箱出包（`stage=S5b` · 全端 L3 一/二轮 + 发版前整机终审）**：满 3/5 车次在 `proj/<name>` 封箱内测（标 `-dev`/7位SHA，非 `rc`），一轮全端真包冷启、批量 GUI 脚本+`cua_batch_runner.py` 拼图审图、六必测、故障注入 4 项、OS 4 项、10s 空载 `< 1.0% CPU`、10m 探索 → 二轮 `doubles=none` 全绿 → 列车级**发版前整机终审**与 `floor-guard` 棘轮收口后反合 `trunk` 由 `trunk` 打 `vX.Y.Z-rc.N`；**`stage=S5a` 与 `stage=S5b` 在 `dao` 引擎内独立按 `shu-ti-blind-review` 分级裁决，互不误触熔断**；四档裁剪禁跳审见 `fa-code-wbs-concurrency`。
4. **先测后审 + 常驻 QA Clean 重建优先（E5 末）**：写码半截禁审；`S5a` 车次审与 `S5b` 发版前整机终审均按 `shu-ti-blind-review` 分级裁决（P0 连败 2 轮报老板、P1 第 3 轮交总监裁决/第 4 轮报老板、P2 记账放行）、禁改无基准审美——**首选复用常驻独立 QA 执行 `Clean Fresh Session`（0 上下文/0 压缩/留全局红线，同单 R1→R2 续聊禁二次 Clean）；仅常驻 QA 忙且零交集纵线/独立小修按需弹性派生 0 压缩 QA 分身审完即退**。
5. **自主换班 + 换模必报 + 收官清场（E6）**：两块水位表、1M 边界换新会话与自主换班正本见 **`shu-ti-wave-foreman`** 与 `ti/skill/dao/SKILL.md`（仅连换 `≥ 2` 次熔断或换模报人）。收官验 `dao oss-check`（0 findings）、`dao model-stats`，清已合车次 worktree（`remove --force && prune`），仅保留干净主仓与复用 `wt-qc` 槽。

## 执行清单

1. **E1 建账**：开 `dao` 任务核装配表与 S0–S7 表 A/B，落 `W0` 契约桩与 `floor-guard`，定四档裁剪
2. **E2 L1**：按 `shu-code-worktree-merge` 车次共享 worktree（`5/7`）与 `origin/<integration_branch>` 5 步双关跑绿 L1/`floor-guard`，提 `<commit_sha>` 导快照后切下一车厢（返修用命名 `stash`）
3. **E3 L2a**：领域架构师完成**产后设计一致性把关**（防漂移，不替独立测审），再与 `≥ 3` 域按需 `shi-code-team-integrate` 完成跨端对接与 0 孤儿送测
4. **E4 `S5a` 车次合入**：`shi-code-team-test` 过 `require-ancestor` 接包跑目标栈冒烟 + L2b 一/二轮清 P0/P1 → `shi-code-team-qa` 常驻 Clean 批审 PASS 合目标主干（`stage=S5a`）
5. **E5 `S5b` 封箱出包**：满 3/5 车次在 `proj/<name>` 封箱内测（非 `rc`），过全端 L3 一/二轮（空载 `<1% CPU`、`doubles=none`）→ 发版前整机终审 PASS + 列车棘轮（`stage=S5b`）后反合 `trunk` 由 `trunk` 打 `vX.Y.Z-rc.N`
6. **E6 回流**：四账清零、`dao oss-check` 0 findings、`dao model-stats`、合后 `git worktree remove --force && git worktree prune` 清槽（`5/7`）；有债务/信号切 `shi-code-de-entropy` 或 `shi-code-maint-loop`

## AI 做不到的

批准变更已锁契约/底座、裁决 2 轮审计分歧、连换 `≥ 2` 次熔断与换模型、物理真机与 10m 探索签收、批推主干/开源仓，须用户完成。

## 做法

### E1–E6 环节与 4 层阶梯测试速查表

| 环节 | 核心动作与测试层 | 必用卡与工具 | 放行硬门禁 |
| --- | --- | --- | --- |
| **E1 建账修轨** | `dao start-task` + 表 A/B + W0 桩 + `floor-guard` | `qi-code-build-gates`、`fa-code-batch-train` | 门禁验真、装配表与四档齐全 |
| **E2 L1 单测** | 固定 Worktree 车厢并行、0 警告/单测/0 泄漏 | `fa-code-wbs-concurrency`、`shu-code-worktree-merge` | diff 落白名单、0 删断言、`floor-guard` 绿 |
| **E3 L2a 联调** | 架构师产后设计一致性把关、跨端对接与孤儿检 | `shi-code-team-arch`、`shi-code-team-integrate` | 0 设计漂移、0 降标、0 孤儿贯通 |
| **E4 `S5a` 车次合入** | 目标栈冒烟 + L2b 一/二轮 + 车次冷盲审 → 合目标主干 | `shu-code-cli-multidevice-qa`、`fa-code-verify` | 二轮无修 A 坏 B、P0/P1 清零、`S5a` PASS |
| **E5 `S5b` 封箱出包** | `proj/<name>` 封箱内测非 `rc` + 全端 L3 → 终审后反合 `trunk` 打 `vX.Y.Z-rc.N` | `shu-code-e2e-penetration`、`shu-ti-blind-review` | `doubles=none`、空载 `<1% CPU`、列车终审 PASS |
| **E6 清账回流** | 四账清零、开源检、清弹性槽+`prune`、进化 | `dao oss-check`、`fa-ti-revise` | 0 findings、账实一致 |

## 做到什么算好

- 零脱道裸跑、零「零件绿拼不通」、零写码半截乱审、零 跳审直交；`S5a` 车次审与 `S5b` 发版前整机终审分明，清胶水死码与漂移。

## 为什么成立

L1/L2a/`S5a`(L2b)/`S5b`(L3) 逐层排开并隔离返修计数，叠加全档禁跳审与列车终审，根治接缝断链、修 A 坏 B 与跨车次残留债。

## 什么现象说明它可能错了

- 未开 `dao` 任务大改、跳 L2a 直接送测或跳 L2b 二轮直接验收：立停补齐。
- 写码半截拉审、跳 L3 零替身复测、小型任务 跳审直交或出版本流程漏发版前整机终审：立即熔断上报用户。

## 来源与继承

- 继承自 `shi-code-workflow`，衔接上游 `shi-code-think-flow` 与 `fa-code-batch-train`，落位 `yong/code-flow/shi/public/workflow/`。
