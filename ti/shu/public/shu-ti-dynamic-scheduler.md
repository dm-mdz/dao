---
id: shu-ti-dynamic-scheduler
layer: 术
mode: 固定
title: 双态动态调度与薄主控实时观测者闭环术
parent: [fa-ti-orchestrate]
uses: [dao-ti-01, fa-ti-orchestrate, shu-ti-meditate-replay]
use_when: 中大型多车厢（scale=medium|large、>=2厢）排班、动态调节、主控三眼自愈或封箱出调度体征时
not_when: 小型/单车厢（scale=small、[tiny-hotfix]、N=1或Pool<=1，100%豁免）及纯问答时
problem_types: ["静态排班空转", "主控或静默终审入分母", "无回滞炸窝", "急单破封", "主控不观测堵点"]
preconditions:
  - 属中大型多车厢协作（小单跳过）
  - 可只读查全队与队列并锁 3/5 车窗口及 5 字段排班单
  - 明确两档 WT 帽（规划<=5/冲刺<=7、临时<=3含主仓）与重编帽（<=2）
lifecycle: 在用
version: 1
derived_from: 继承 fa-ti-orchestrate；DAO-150（S1228-220843）立三层调度、实证分档均值、4事件、1秒三眼自愈与可核[scheduler-brief]，联动 shu-ti-meditate-replay（S1228-200013）校准
---
# shu-ti-dynamic-scheduler 双态动态调度与实时观测者闭环术

## 原则

1. **三层因果、唯一正本取代口径与 30 秒 4 步开跑**：
   - **Phase-1 唯一正本与取代口径**：本卡为中大型多车厢动态调度、负载均衡、合法 `pre-S5a` 跨车前移与 5 节点看板播报的现行唯一正本，显式**取代**旧卡（`fa-ti-orchestrate`、`shu-ti-wave-foreman`、`fa-code-batch-train`、`shi-ti-lead` 等）中的「`70%–80%` 统一负载目标」「仅 P0 可插队、其余封车只出不进」与「旧三节点播报」旧口径（旧卡历史字样暂免同步时一律以本卡为准；例：中型池 50% 已在 `40%–55%` 带内，严禁按旧 `70%` 强行硬灌）。
   - **三层分工与 30 秒 4 步**：列车=耦合隔离墙（`1->2->3车`）；车厢=同车 0 重叠并发单元；跨车补位=分档均值阀门（1 车中后段空出在 3/5 车窗口抽无耦合小厢/只读头）。① 锁 `train_window`（`3-train`/`5-train`）填 5 字段；② 唤醒进空闲前跑 1 秒三眼扫描（0 活单/小单/单厢/纯问答/10 秒静态查询跳过）；③ 按 Event A–D 处置；④ 封箱附 `[scheduler-brief]`（小单免）。
2. **唯一负载公式、实证分档均值与校准（`S1228-220843`/`S1228-200013`）**：
   - **可复现公式**：`U = |ActiveExecBots| / |ActiveExecPool| * 100%`。分母 `ActiveExecPool` 为常驻可执行岗（架构/工头+研发+QC+日常 QA）剔除 3 类非产能节点（薄主控、常驻静默波尾终审员、`quota_cooldown`/`BLOCKED_HW`，摘要单列 `excluded_cooldown=<n>`）；**分子 `ActiveExecBots`** 为 `ActiveExecPool` 中实时处于活跃执行态（`THINKING`/`TOOL_CALLING`/`STREAMING`/`STARTING`，或独立 CLI 下持有活跃未交卷且未超时任务）的成员交集数，**`IDLE`/`ERROR`/`WAITING_USER` 一律计 `0`**。
   - **实证分档均值（非瞬时死线，容短峰 80%–100%）**：小单（`scale=small`/`[tiny-hotfix]`/单厢/`N=1`/`Pool<=1`）**100% 豁免**（禁造假活）；小池（`2<=Pool<=5`）目标 **`Pool-1`**；大池中型（`Pool>=6`，1–2 车）**`40%–55%`** 均值（峰 70%–80%）；大池大型（`Pool>=6`，3–5 车）**`55%–70%`** 均值（短峰 80%–100%）。每 1–2 期经 `shu-ti-meditate-replay`（`S1228-200013`）按账本校准。
3. **4 类运行时事件（Event A–D）**：
   - **Event A（返修 · 共享工作树安全隔离）**：缺陷域置 `DOMAIN_PREFETCH_HOLD`（无耦合兄弟车厢不停）；原会话优先续修，若已切车厢 `B` 且剩 `<=5m` 先收完，否则 `<=5–10m` 安全点隔离暂存——**严禁在多人共享工作树跑不带路径白名单的裸 `git stash push -u` 或裸 `git stash pop`**（会卷走兄弟车厢修改或弹出他人 stash）；
     - 须按本车厢独占路径执行 `git stash push -m "wip/<branch>/<task>" -- <独占白名单路径>` 并在修净后经 `git stash list` 匹配精确引用执行 `git stash pop 'stash@{n}'`（如 `git stash pop 'stash@{2}'`，PowerShell 等 shell 必用单引号包裹防花括号解析为代码块；共享树兄弟车厢正在编辑且含未跟踪文件时，改将独占路径改动导出至仓外临时 patch 并在恢复后立即清零，禁 `wip:` commit/`--no-verify`）；**仅当 `B` 为 `> 15 min` 不可中断重活、原会话进红区、或单人积压 `>= 2` 笔返修时，工头才派 1 名弹性分身接手其中 1 笔（完即退）**。
   - **Event B（跨车前移 2->1 车，4 硬准入）**：① 严锁 **`pre-S5a`**（T1 进 S5a/合入/S5b 禁注入）；② **老板当轮明示**或**总监窗口内等价置换**（换出未开工等体量 P2 至 T2，`<=25` 文件）；③ 0 文件重叠；④ 更新 Manifest/双标并记 `PROMOTED(id=<X>, T2->T1, auth=boss|swap, swapped_out=<Y|none>, reason=<...>)`。
   - **Event C（空闲补位）**：低载无刹车且 `ready_backlog>0` 时在 3/5 车窗口抽调（近上限每次 `+1`）：**P1** `deps=none`+`touch_scope=readonly` 只读 U0/U1/S3；**P2（3 检）** `deps=none`/契约已冻且 0 重叠 + 目标 `IDLE`/WT 未满（规划 `<=5`/冲刺 `<=7`/临时 `<=3` 含主仓）/重编 `<2` + `certainty=high`（同级 `light`>P1>小车次）；**P3（禁）** `speculative` 禁写码、脏依赖禁抽、`ready_backlog==0` 禁造假活。
   - **Event D（刹车与回滞，禁单次瞬峰误刹）**：仅命中**物理硬闸**（WT 满/重编 `>=2`/QC 或 QA 积压 `>=2`/活跃 P0 或同域返修 `>=2`）或**持续拥堵**（大池 `U>=80%–85%` 持续 `>=2` 扫、小池 `active==Pool` 持续 `>=2` 扫）锁 `PREFETCH_PAUSED=true` 并泄洪；**全硬闸归绿且回落至大池大 `<=65%`/中 `<=55%`/小池 `<=Pool-2` 才解锁**。
4. **1 秒三眼可执行观测 SOP 与可核 `[scheduler-brief]`**：
   - **探针定义与跳过闸**：主控唤醒进空闲前调用两类只读探针（仅新开 WT 或查满槽跑 `git worktree list`；命中 **`0` 活跃任务 / `scale=small` / `[tiny-hotfix]` / 单车厢 / 纯只读问答 / 10 秒静态查询** 直接跳过）：
     - **`roster_probe`**：宿主名册只读探针，返回全队角色与实时运行态；纯 CLI 无编排器时改读**项目花名册 + `dao --json status` 完整状态**（含岗位/空闲信息）；**`queue_probe`**：宿主任务队列只读探针，返回各车厢状态、执行者与待办池；纯 CLI 改读**项目车厢排期白板/Manifest**（`dao queue` 仅看治理缺口，不代表车厢待办）；若纯 CLI 缺少编排花名册或排期白板，显式标注 **`N/A（无编排花名册）`**，严禁拿 `dao status --brief`/`dao queue` 充数。
   - **三眼固定动作**：① **第一眼（负载与刹车）**：按原则 2 交集公式算 `U`，低于档位下沿走 Event C，命中物理硬闸或 2 扫拥堵走 Event D；② **第二眼（堵点与失联）**：查 `IN_PROGRESS` 任务但执行者 `IDLE` 超 1 轮（掉唤醒）/`ERROR`/`WAITING_USER`、单岗积压 `>=2` 与 P0b 幽灵日程；③ **第三眼（返修/前移/重编）**：查未接手 QC/QA 打回返修（Event A）、待审批/待置换 `pre-S5a` 紧急前移（Event B）及同 OS 同 git HEAD/SHA 重复编译未复用 `-PrebuiltBin`，命中做法·二 6 类阈值当场自愈。
   - **封箱体征与 QA 门槛**：封箱附 1 行 100% 账本/WT 可核 `[scheduler-brief]`（含 `excluded_cooldown=<n>`，小单免，禁人工估报平均百分比）；QA 仅凭账本/WT 造假判 **P0 `REPORT_MISREPRESENTATION`**，实证挂死未救或有待办 0 预派无刹车/豁免判 **P1**。

## 执行清单

1. 中大开工锁 `train_window` 填做法·一 5 字段（缺 `deps`/`touch_scope` 禁入池；小单免）
2. 唤醒进空闲前过跳过闸，1 秒 `roster_probe`+`queue_probe` 算 `U` 按 Event A–D 与做法·二自愈，并按做法·四 5 节点发两行抬头看板播报
3. 封箱附做法·三 `[scheduler-brief]` 交 QA，每 1–2 期随 `shu-ti-meditate-replay` 校准

## AI 做不到的

拍板 `5-train`、冲刺扩容（WT `<=7`/厢 `<=9`）、老板明示 Event B、连换 2 次熔断及晋升，用户拍板。

## 做法

### 一、5 核心字段 Schema

| 字段 | 允许值 | 用途 |
| --- | --- | --- |
| `carriage_id` | 如 `T1-A`/`T2-B` | 编号与车次 |
| `deps` | `none` \| `blocking:<id>` \| `contract:<W0>` | 阻塞判定 |
| `touch_scope` | `readonly` \| 精确写白名单 | 0 重叠校验 |
| `est_scale` | `light`(`<=2f`/单逻辑) \| `medium`(3–8f) \| `heavy`(9–15f/重编) | 舒适区与编译槽 |
| `certainty` | `high` \| `speculative` | `speculative` 禁写码 |

### 二、6 类异常阈值与自愈表

| # | 阈值 | 自愈动作 | 报人 |
| :-: | --- | --- | --- |
| 1 | 低于下沿（大 `<55%`/中 `<40%`/小池 `<=Pool-2`）有待办无刹车 | Event C（P1->P2 三检）每次 `+1` 经工头补位 | 免打扰 |
| 2 | `U<40%` 连 2 扫且有待办（非 3 白名单） | 查 4 凶（详设/测审/包办/依赖）发纠偏 | 仍 `<40%` 报人 |
| 3 | `IN_PROGRESS` 执行者 `IDLE` 超 1 轮/`ERROR` | 查日志->补唤 1 次->配额满冷却换槽 | 连换 `>=2`/耗尽 |
| 4 | 单岗（QC/QA/工头）积压 `>=2` | `<=3` 人轻组长 `35%/60%` 亲干；零重叠拉分身+Event D | 连 `>=2` 车晋升 |
| 5 | WT 满（`5/7`/临时 `3`）/重编 `>=2`/同 SHA 重编 | 启 Event D；清僵尸 WT；`-PrebuiltBin` 复用 | 冲刺扩容报批 |
| 6 | 幽灵日程或连 2 轮同错 | P0b 溯源提单（禁 `[no-wake]`）；同错 `report-gap` | 无法止血立报 |

### 三、Phase 1 封箱可核体征（小单免）

```text
[scheduler-brief] window=3-train pool_size=10 excluded_roles=director:1,final_qa:1 excluded_cooldown=0 | events: rework=1 promoted=1 prefetched=3 brake_trips=1 wake_heals=1 | wt_now=1/5 stalls_open=0 | alerts=none
```

### 四、5 节点老板看板播报与两行抬头模板

1. **5 节点自动播报甜点（不刷屏、不黑盒）**：薄主控仅在以下 5 类节点自动向用户发 1 条精简看板播报（严禁因内部子工具调用或琐碎中间态刷屏）：
   - ① **列车发车**；
   - ② **大阶段切换**（如设计→开发、开发→测审/S5b、质检→合入）；
   - ③ **动态调度事件或异常**（返修回流、跨车紧急前移、跨车补位，或预计剩余耗时漂移 `>5` 分）；
   - ④ **需用户拍板**；
   - ⑤ **列车封箱收口**。
2. **标准两行看板抬头 + 4 列表 + 1 行动态状态**（严禁单行巨长折行抬头；统一术语：`第 X 列车` = 耦合隔离墙，`A/B/C 车厢` = 并发单元）：

```text
【任务名 · 第 X 列车 · 步序 done/N（当前阶段）】
进度：已耗时 X 分 · 本步剩约 A 分 / 总剩约 B 分｜实时负载 M/P（%）｜工作区 W/上限｜插队/返修 K
| 车厢/步序 | 任务内容 | 状态 | 预计剩余耗时 |
动态调度：<补位/前移/返修/刹车实况或无>
```

## 做到什么算好

- 中大稳控分档均值（中 40%–55%/大 55%–70%/小池 `Pool-1`）0 炸窝；小单 0 假活；主控自愈交 `[scheduler-brief]`。

## 为什么成立

单卡收束三层调度、分档均值、4 事件与三眼自愈，根治空转、过载与盲主控且 0 常驻膨胀。

## 什么现象说明它可能错了

- 对 80%–95% 单次瞬峰急刹：违 Event D；逼小单凑负载或估填百分比：违小单豁免与硬事实。

## 来源与继承

- 挂 `fa-ti-orchestrate`，联动 `dao-ti-01`、`shu-ti-meditate-replay`；由 `shi-ti-lead`、`ti/skill/dao/SKILL.md`、`shi-ti-update-roles`/`qa` 接入。
