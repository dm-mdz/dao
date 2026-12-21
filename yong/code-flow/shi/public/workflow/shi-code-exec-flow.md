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
version: 19
derived_from: shi-code-workflow；v8–v18（DAO-098/099/100）定 4 层测、跨波终审、领域架构师直管、甜点 5/7/9、常驻 QA Clean 与固定工作区 5 步双关；v19（DAO-101）升级固定工作区不可变快照清单交接即释放（不坐等 Step 4 测审）与 Step 5 真快进判定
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
    participant QA as 审计岗（QA：全新0压缩）
    participant DAO as 体层 dao 工具与规则库

    L->>DAO: E1 开任务并校验《业务链路装配表》与 W0 门禁基线
    L->>DL: 冻结跨域契约后下发域目标与白名单（小修走绿基线快轨，E2）
    DL->>Dev: 派发独立 Worktree（同单返修续聊，写码半截禁拉审计）
    Dev->>DAO: 跑 L1 单测/0 警告/0 泄漏/floor-guard，一步 dao finish
    DAO-->>DL: 自动采集实时对话量、压缩次数、真实轨迹与言行对账
    Dev-->>Int: L1 全绿交零件 commit 与指纹（单/双域由领域架构师兼 L2a）
    Int->>Int: E3 L2a 联调（≥3 域按需）：跨端协议对接、拼成整机、0 孤儿贯通
    Int-->>L: 整机贯通送测
    L->>Test: E4 L2b 集成测试：一轮炸接缝缺陷打回修 → 二轮回归防修A坏B
    Test-->>DL: 域内缺陷第 1 轮直通对应架构师闭环（小活直打原开发）
    Test-->>L: 集成二轮清零 P0/P1，准入验收
    L->>Test: E5 L3 验收测试：一轮真包冷启/六必测/故障注入/OS 4项/空载/10m探索 → 二轮零替身复测
    Test-->>L: 验收二轮 doubles=none 100% 全绿
    L->>QA: 同单/同波 1 次 0 压缩审（无耦合纵线可按域并发 QA 分身；总封版补跨波终审）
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
2. **甜点并发 + 固定工作区不可变快照交接即释放（5 步双关）+ 遇红停线（E2）**：切片控 3–6 文件、≤1200 行、独占白名单，**常态 `≤ 5`/看板 `≤ 7`、用户明批冲刺 `≤ 9`（里程碑回落），重构建 `≤ 2`、反碎拆 `< 3` 文件/`< 200` 行/`< 8` 轮**；实行 **1 人 1 固定工作区定额（`≤ 活跃研发数 N`，禁按单无限新开）**，获项目/分期一次性授权开启 `dev_branch_ci_push` 时严守 **5 步双关+快照接力**：① 开干前拉最新 `origin/<dev-branch>`（非 `main`）进固定工作区 → ② 工作区内开发编过、**严禁提前合 `<dev-branch>`** → ③ 二次拉最新解冲突、编过+L1 绿，提交 `<commit_sha>` 并在 `<commit_sha>` 上跑 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K> --out <snapshot_artifact> --report-out <snapshot_dir>/verify.json` 导出 `build/` 外不可变快照清单交测后，**立刻原地 `git switch -C` 切入下一独立模块（不坐等 Step 4 测审）** → ④ **独立 QC（只读实时 `merge-base <commit_sha>` + 验 `sha256`）PASS + 独立 QA（审 `diff ...<commit_sha>`）PASS 双关缺一不可** → ⑤ 双关全过后真快进直推 `<commit_sha>:<dev-branch>`，非快进则 `stash→switch→rebase` 重验推再恢复新棒（未授权仅本地 commit；全量回归与终审守 `main`/封版，`fa-ti-orchestrate`/`fa-code-wbs-concurrency`/`shu-code-worktree-merge`）；`dao select-chain` 选卡、一步 `dao finish`（5 核心关口禁自跳）；遇红按 `fa-code-bug-diagnosis` 建紧红绿回路。
3. **4 层阶梯测试、域内直通与四档裁剪（E2–E5）**：
   - **L1 单测（开发）**：0 警告、单测、0 泄漏、`floor-guard`，**不绿不交零件**；
   - **L2a 联调（领域架构师 + 按需串联）**：单/双域由领域架构师兼任、**`≥ 3` 纵线复杂集成按需启 `shi-code-team-integrate`**，协议对账、0 孤儿贯通送测；
   - **L2b 集成（QC · 一/二轮）**：一轮全链路/重连/打包/CLI 炸缺陷，**域内第 1 轮直通对应架构师（小活直打原开发）**；**二轮**复测+主链路回归防「修 A 坏 B」，清 P0/P1 进验收；
   - **L3 验收（QC · 一/二轮）**：一轮真包冷启、多步 GUI 脚本批跑+`cua_batch_runner.py` 拼图审图（`shi-code-team-test`）、六必测（4 基础+2 条件：持久化/桌面驱动输入法）、故障注入 4 项、OS 冷启 4 项、10s 空载 `< 1.0% CPU`、10m 探索；**二轮**全修复复测 + `doubles=none` 100% 全绿移交审计；
   - **四档裁剪（禁 0 审计）**：小活（`≤ 2` 文件）= 简设 → S3 前置三合一轻审 → L1+真验 → S5 收尾 1 轮审（仅纯只读/注释格式/单行错别字免审；`shi-code-hotfix` 保 H5 核对）；轻通道（2–8 文件）= 前置合审+单测直验+唯一审；中型 = L1+L2a（领域架构师）+QC（L2b+L3）+唯一审；**大活禁省 L2b/L3 二轮回归**（`fa-code-wbs-concurrency`）。
4. **先测后审 + 常驻 QA Clean 重建解耦 + 跨波终审（E5 末）**：写码半截禁审；同单/同波全绿由 `shi-code-team-qa` 做 **1 次冷盲代码审**（`≤ 2` 轮、只拦 P0/P1、P2 放行、禁改无基准审美）——**首选复用常驻独立 QA 执行 `Clean Fresh Session`（0 上下文/0 压缩/留全局红线，同单 R1→R2 续聊禁二次 Clean），不强绑建删临时 Bot；仅常驻 QA 忙且零交集纵线/绿基线轨按需弹性派生 0 压缩 QA 分身审完即退（计入总并发）**；**多波总封版前**补 **1 次跨波整机终审**（查胶水、死码、漂移、打包与泄密）。
5. **自主换班 + 1M 甜点热切 + 换模必报（E6）**：水位遵 `ti/skill/dao/SKILL.md` 与 `shu-ti-wave-foreman`（70%/兜底 40 万落盘不换人；`compacts=0–2` 在途 `200K–300K` 禁切，仅自然收口转无关新模块且 `≥ 40–45 万` 才热切；累计压缩 `≥ 5` 次红区写 `≤ 2 KB` 交接单不抢写 `STATE.md`，薄主控/领域架构师自主换同模型 0 压缩新会话继 Worktree；仅连换 `≥ 2` 次熔断或换模报人）。收官验 `dao oss-check`（0 findings）与 `dao model-stats`。

## 执行清单

1. **E1 建账**：开 `dao` 任务核装配表与 S0–S7 表 A/B，落 W0 契约桩与 `floor-guard`，定四档裁剪
2. **E2 L1**：固定命名工作区定额（`≤ 活跃研发数 N`，常态 `5/7`/明批冲刺 `≤ 9`），开干前拉 `origin/<dev-branch>`（非 `main`）编过禁提前合，二次拉最新解冲突跑绿 L1/`floor-guard` 提交 `<commit_sha>` 过 `dao-code verify` 导出不可变快照清单后立刻切下一独立模块（须待 QC 实时 `merge-base` + QA `diff` 双关全过才按 Step 5 真快进/重验合推 `<dev-branch>`）
3. **E3 L2a**：领域架构师或 `≥ 3` 域按需启用的 `shi-code-team-integrate` 完成跨端对接与 0 孤儿送测
4. **E4 L2b**：`shi-code-team-test` 过 `require-ancestor` 接包，一轮炸缺陷（域内直通对应架构师）、二轮复测回归清零 P0/P1
5. **E5 L3 → 审计**：按原则 3 过 L3 一/二轮（装机前核 `require-ancestor`、空载 `<1% CPU`、`doubles=none`）全绿 → `shi-code-team-qa` 审（首选常驻 QA Clean 重建，同单 R2 续聊禁二次 Clean，仅忙时零交集纵线弹性分身，`≤ 2` 轮）；多波补跨波终审
6. **E6 回流**：四账清零、`dao oss-check` 0 findings、`dao model-stats`、仅清弹性临时 Worktree 并 `git worktree prune`（保留常驻固定工作区）；有债务/信号切 `shi-code-de-entropy` 或 `shi-code-maint-loop`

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
