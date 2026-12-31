---
id: fa-code-batch-train
layer: 法
mode: 固定
title: 三层分支、第X车次与A/B/C车厢并发调度及出版本法
parent: [dao-code-lifecycle]
uses: [fa-code-wbs-concurrency, shu-code-worktree-merge, fa-code-branch-issue-merge, fa-code-verify, fa-ti-orchestrate, fa-ti-judge]
roles: [薄主控, 架构, 核心, 前端壳, 移动, 串联集成, 测试, 质检, 发布]
use_when: 软件多车次持续交付、排车次/出版本、切分支、确定性拉单或处理RC联调/扩编时
not_when: 纯只读问答、单人脚本或非软件流（体层口径见 fa-ti-orchestrate/fa-ti-judge）
problem_types: ["车内随意塞需求致范围失控", "多车并发互相覆盖常绿分支", "尝试向不可变 Tag cherry-pick 失败", "抢占返修提交 wip: 触发钩子拒收", "全员等大详设导致空闲空转", "发版前积压过多未集成车次导致雪崩"]
preconditions:
  - 仓库使用 Git 并配置 .githooks/{commit-msg,pre-push}，支持固定工作区与静态门禁
  - 已完成 S0 入池客观分级（P0–P3 遵循 fa-ti-judge 唯一正本）并明确发布节奏
  - 已识别本项目的常绿集成干线 trunk（兼容既有 <dev-branch> 别名）与正式主线 main
lifecycle: 在用
version: 10
derived_from: 继承 dao-code-lifecycle；v3–v10（DAO-129–191 小快轨/高爆面局部放行/审研并发）
---
# fa-code-batch-train 三层分支、第 X 车次与 A/B/C 车厢及出版本法

## 原则

1. **三层正式分支与体量继承**：
   - **`main`（发版）**：老板拍板 `trunk` 过 `S5b/S6`+`oss-check` 0 发现合 `main` 升源码打 `vX.Y.Z`（开源先请示）；**三档 1:1（禁 `proj/*`/`trunk` 擅升）**：`proj/*` 仅内测（`-dev`/7位SHA，禁 `rc`/杂乱后缀），`trunk` 打 `vX.Y.Z-rc.N`（`shi-code-team-release`）。
   - **`trunk`（干线，兼容 `<dev-branch>`）**：接日常小修（`fix/<单号>` 验通直合）与已过 `S5b` 项目反合（禁裸改）。
   - **`proj/<项目名>`（项目分支）**：中大型主战场，车次/车厢与项目内小快轨全在此合入（过 `dao-code verify --require-ancestor`）；临时 `git worktree` 仅目录脚手架合完即删。反合 `trunk` 锁 `P=<s5b_tested_sha>` 与 `T_old` 走 3 档（均须独立 QA 核验、高危优先）：① 0 新提交且树同（`P..T_old==0` 且 `tree==P`）免重跑；② 有新提交 0 冲突且 0 高危（#1–#3）走增量 `S5b`（仅 `P` 变或 `trunk` 在 `T_old` 后再移触发 #5）；③ 冲突/高危/再移全量回归。
   - **纵横正交与项目内并发小快轨（`DAO-181`）**：横向调度×纵向体量（`small`/`medium`/`large` `S0..S7`）正交，主厢继父双标 `expected_scale`/`parent_task` 禁自降 `small`；**允许两类项目内并发小快轨**（归 `proj/<项目名>` 不拆 `trunk`，`counts_toward_seal=false`，禁塞 `ACTIVE` 主厢）：
     - **入口 1（QC 小单直通）**：`S4`/`S5a`/`S5b` 非阻断小单（单号+复现、`<=2f && <=50L`、0 契约/头/Schema/状态机变、架构确认 0 重叠）作 `brief_design` → 锁 SHA → 定向 QC 复测 ∥ 二级 `git diff` 快核（`HOLD` 否决，超界升 `S4`）或 QA 阶段 B → 直合 `proj/<项目名>`（`S5b` 守 7 触发器）；
     - **入口 2（在途老板 Sidecar 旁路）**：1 号槽老板原话、0 重叠、0 核心契约、`<=8f` → 单开 Sidecar（`fix/fl-*`/`feat/fl-*`）走 Event F，微/小零跳审双核+阶段 B 合 `proj/<项目名>`。
     - **5 反滥用（6 类共享高爆面禁入，防过拟合 `S1230-175605`）**：① 写重叠；② **禁入 6 类共享/全局高爆面**：全局样式/tokens/壳层、后端共享公头 ABI/中间件/锁序/全局态与非线程安全 libc、Schema/持久化/缓存 Key、跨端协议/状态机、全局构建/lockfile/签名/钩子、共享设计/底座/模板（二级 3 行自检；改契约发 **`INVALIDATED`**）；**孤立模块局部 CSS 或模块内头文件（0 跨模块/全局契约影响）允许走小快轨**；③ 超 `8f`（入口 1 超 `2f/50L`）；④ 化整为零（同窗 `>2` 笔或 `>8f` 升档）；⑤ `S5b` 绕 7 触发器。
     - **`dao-v5` 开单**：方式 A（推荐）`episode=<EP>-fl-<id>`+`scale=small`+`lane=standard`（微）/`lane=light`（小）+10–30 行 `brief_design` 且**省中/大 `expected_scale`/`parent_task`**；方式 B 同 `episode` 签 5 重 `dao settled` 传 `scale_override_ref=S-*`。
   - **直出版本**：满 3/5 车在 `proj/<项目名>` 封箱内测（非 `rc`），反合 `trunk` 后在 `trunk` 打 `vX.Y.Z-rc.N`（不改源码）；封箱期 `trunk` **不冻结**，无耦合照推。
2. **出版本平衡点、单车次上限与无耦合并发**：
   - **单车次上限**：改动 **`≤ 25` 文件**（`1–3` P1 + `0–3` 待办 P2，无待办不造任务）；`XL` 写栅栏**不冻无冲突真机测**。
   - **满 3/5 车出版本**：`proj/<项目名>` 常态满 **`3` 车**出 1 版（干净单车可提前）；老板明批超长 8–9h（`dao settled`）放宽至 **`5` 车**（完回落 3 车）；硬拦 `[GATE1_*]`/`[GATE2_RC_CUT_WATERGATE]`/`[GATE4_S5A_MERGE_BACKLOG]` 见 `qi-code-build-gates` 做法·五。无耦合车次直并发，弱耦合设计并跑写码接力，受 4 物理上限限流（重编 `≤ 2`/质检积压 `≥ 2`/真机独占/并发上限或 P0）。
   - **3 态**：`ACTIVE`（封车，仅 P0 `WIP ≤ 1`、`pre-S5a` Event B 或 Sidecar Event F，详 `shu-ti-dynamic-scheduler`）｜ `PLANNED`（未开工 `<25f` 可预排）｜ `BACKLOG`（滚下车/下版）。
3. **拉单引擎、审研流水线并发、安全点抢占与契约重冻**：
   - **闸门 0**：命中 `P0_active`/`write_barrier_blocks(slice)`/`downstream_backpressure`（积压 `≥ 2` 或配额红灯）**停开新车厢**。
   - **顺位 1..5**：`1. 真 P0` > `2. 返修（原会话）` > `3. 当前车/小快轨就绪厢` > `4. 接力下车（合播报②）` > `5. 下车 S1–S3 预研`。
   - **审研流水线并发（`DAO-181`）**：交不可变 `<commit_sha>` 进只读 QA 后**严禁空闲开发/构建池干等**——开发凭单号推下一 0 重叠就绪单、构建池预热缓存（守重编 `<=2`、WT `5/7`；禁未过 QA 合旧波次）；QA R1 返修按路径隔离 `stash` 续修并折入 R2/同波次收敛（禁双发版）。
   - **安全点抢占**：老返修撞新车次收 `≤ 5–10m` 原子步用 `git stash push -m "wip/<branch>/<task>" -- <独占路径>`（未跟踪改仓外 patch，**禁 `-u`/`wip:`/`--no-verify`**），修净 `git stash pop 'stash@{n}'`（剩 `≤ 5m` 先收；`> 15m`/红区/积压 `≥ 2` 派 1 弹性分身）。
   - **Lookahead**：`b01` 改已冻契约立标 `b02` `INVALIDATED` 重冻重检再放行。
4. **`S5a` 合干与 `S5b` 列车出包**：
   - **`S5a`（`stage=S5a`）**：冒烟+定向 QC（L2b）+冷盲 QA 过双关合 `proj/<项目名>`（小修合 `trunk`）；
   - **`S5b`（`stage=S5b`）**：满 3/5 车在 `proj/<项目名>` 封箱内测（非 `rc`），跑全端 L3+整机终审+`floor-guard` 后三档反合 `trunk` 打 `vX.Y.Z-rc.N`（轮次见 `shu-ti-blind-review`）；新问题按 `shu-code-rc-pipeline-verify` 3 问分流+2 锁；灾难车 `git revert` 逐出。
5. **组织上限与防空转三公式（G-1 / G-2 / G-3）**：
   - **上限**：主控 1；架构常态 1–2、重型 **`≤ 4`**；**测/质总各唯一 1**；二级直管 **`≤ 7`/顶 `≤ 9`**（受重构建 `≤ 2`/真机/背压约束）。
   - **G-1 空槽排查（`shu-ti-dynamic-scheduler`，0 百分比目标）**：多槽连 2 扫 `IDLE` 且 `ready_backlog>0` 时仅①定方案、②`ready_backlog==0`、③`XL` 写栅栏（不冻无冲突测）豁免；余查 4 凶（未增量放行/测审堵/架构倒挂/依赖未拆）。
   - **G-2 车次共享区（`5/7`）**：1 项目 1 共享支、1 车次 1 共享 WT（短命 ref 直合）；`--max-worktrees`=`1+3/5+1`=`5/7`（禁按人/单/返修/SHA）。
   - **G-3 `W0` 契约增量放行**：不依未冻契约的独立切片过 `S1–S3` 最小前审即开工（不绕 `require_artifacts_stages`）；表 A 固定 8 行（`S5` 标 `1. S5a / 2. S5b`），表 B 列车次/车厢明细。

## 执行清单

1. S0 分级排车次（`≤ 25f`，1–3 P1+0–3 待办 P2）与满 3/5 车边界，播报①定模式
2. 唯一共享支（`proj/<项目名>` 切 `feat/t<N>-*`/小快轨 `fix|feat/fl-*`，`trunk` 小修 `fix/*`），1 车次 1 共享 WT（`5/7`）
3. `W0` 先行增量放行；在途按闸门 0→1..5 拉单，交不可变 SHA 进 QA 后凭单号推下波次不干等
4. 返修路径隔离 `git stash push -m "wip/<branch>/<task>" -- <独占路径>`（禁 `-u`/`wip:`，`'stash@{n}'` 恢复）；改契约标 `INVALIDATED`
5. 车次/小快轨过 `S5a`（或双核）合 `proj/<项目名>`；满 3/5 车过 `S5b` L3+整机终审+`floor-guard` 三档反合 `trunk`
6. `S6/S7` 老板拍板合 `main` 升源码打 `vX.Y.Z`（开源先请示），四账齐平回落

## AI 做不到的

拍板 `trunk` 合 `main` 打 Tag、开源推、P0c 插队、`proj/<项目名>` `revert` 灾难车次及扩常驻，交人。

## 做法

### 一、发版列车外环 × 车次中环流程图

```mermaid
flowchart TD
  S0["S0 排车次(<=25f)+满3/5车+播报①"] --> S13["S1-S3 预排(改契约标INVALIDATED)"]
  S13 --> S4["S4 封车施工(闸门0->1..5/Event B|F;审研并发不干等;命名stash)"]
  S4 --> S5A["S5a 车次/小快轨合proj/<项目名>(日常小修合trunk)"]
  S5A -->|"满3车(明批5车)"| S5B["S5b proj封箱非rc(L3+终审->反合trunk打rc.N)"]
  S5B -->|"老板拍板"| S67["S6-S7 trunk合main打vX.Y.Z -> 请示开源 -> 回落"]
```

### 二、4 类作业场景挂载与最短正反例

|场景|挂载方式|关键边界|
|---|---|---|
|**场景 1：常规研发**|出版本×车次×车厢+小快轨|`S5a`/小快轨合 `proj/<项目名>`（小修合 `trunk`），满 3/5 车 `S5b` 三档反合 `trunk`|
|**场景 2：紧急热修**|`shi-code-hotfix`（`hotfix/p0-*`）|`P0 WIP ≤ 1`；`≤ 2f` 30m 极速，`> 2f` 升架构+`S5a`，锚 `origin/trunk` 或 `proj/<项目名>`|
|**场景 3：重型降熵**|`shi-code-de-entropy`（`batch/b00-*`）|独占 `XL` 写栅栏，**不冻无冲突真机测**，保 D2/D6|
|**场景 4：稳态巡检**|`shi-code-maint-loop`|活跃多车回流 `S0` 禁塞 `ACTIVE`；稳态保 M3/M4 自治|

- **反例**：在途塞 4 P2；提 `wip:` 绕钩；攒 6 车合 `main`；交 QA 后全员干等；收尾自降 `small`。
- **正例**：封车+独立 Sidecar 旁路；交 SHA 给 QA 后凭单号推下波次、R1 折入 R2；返修路径隔离 `stash`+`'stash@{n}'`；满 3 车 `proj` 出 `-dev` 过 `S5b` 反合 `trunk` 打 `v1.2.0-rc.1`。

## 做到什么算好

- 满 3 车次（明批超长 5 车次）出版本、无耦合并发，`trunk` 常绿，0 蔓延/0 `wip:` 拒收/0 非法空转。

## 为什么成立

三层分支隔离集成与干线，单写与三档反合防漏测，满 3/5 车无耦合并发稳节拍。

## 什么现象说明它可能错了

- 在途车不断加塞致 3 周不封箱、全员苦等一份巨石详设空转、或向不可变 Tag 强行 cherry-pick：立即按原则 1–5 纠偏。

## 来源与继承

- 挂 `dao-code-lifecycle`，协同 `uses:` 全卡构成研发流调度正本。
