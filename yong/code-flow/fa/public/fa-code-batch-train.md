---
id: fa-code-batch-train
layer: 法
mode: 固定
title: 三层分支、第X车次与A/B/C车厢并发调度及出版本法
parent: [dao-code-lifecycle]
uses: [fa-code-wbs-concurrency, shu-code-worktree-merge, fa-code-branch-issue-merge, fa-code-verify, fa-ti-orchestrate, fa-ti-judge]
roles: [薄主控, 架构, 核心, 前端壳, 移动, 串联集成, 测试, 质检, 发布]
use_when: 软件研发项目进入多批持续交付、排定批次与发版列车、切分逻辑批/物理批分支、执行空闲角色确定性拉单或处理 RC 联调/逐出与重型组织扩编时
not_when: 纯只读问答、单人离线一次性脚本，或非软件研发业务流（体层跨行业口径见 fa-ti-orchestrate 与 fa-ti-judge）
problem_types: ["批内随意塞需求致范围失控", "多批并发互相覆盖常绿分支", "尝试向不可变 Tag cherry-pick 失败", "抢占返修提交 wip: 触发钩子拒收", "全员等大详设导致空闲空转", "发版前积压过多未集成批次导致雪崩"]
preconditions:
  - 仓库使用 Git 并配置 .githooks/{commit-msg,pre-push}，支持固定工作区与静态门禁
  - 已完成 S0 入池客观分级（P0–P3 遵循 fa-ti-judge 唯一正本）并明确发布节奏
  - 已识别本项目的常绿集成干线 trunk（兼容既有 <dev-branch> 别名）与正式主线 main
lifecycle: 在用
version: 6
derived_from: 继承 dao-code-lifecycle；v3–v6（DAO-129–148）三层分支、4 项硬拦与三档版本 1:1
---
# fa-code-batch-train 三层分支、第 X 车次与 A/B/C 车厢及出版本法

## 原则

1. **三层正式分支与体量继承**：
   - **`main`（正式发版）**：老板拍板封版 `trunk` 过 `S5b/S6`+`oss-check` 0 发现合 `main` 升源码语义版本号并打 `vX.Y.Z` Tag（推开源先请示）；**三档 1:1（禁 `proj/*`/`trunk` 擅升源码）**：`proj/*` 仅内测（`-dev`/7位SHA，禁 `rc`/禁杂乱多层后缀），`trunk` 才打 `vX.Y.Z-rc.N`（详 `shi-code-team-release`）。
   - **`trunk`（内部干线，兼容 `<dev-branch>`）**：接 `trunk` 日常小修（`fix/<单号>` 验通直合）与已过 `S5b` 项目分支反合（禁裸改）。
   - **`proj/<项目名>`（项目分支）**：中大型项目主战场，车次/车厢与项目小修全在此合入（100% 兼容 `dao-code verify --require-ancestor`）；临时 `git worktree` 仅作目录脚手架（不算分支层）合完即删。反合 `trunk` 锁已验 `P=<s5b_tested_sha>` 与分类基线 `T_old` 走 3 档（均须独立 QA 核验，高危优先）：① 0 新提交且树一致（`rev-list "$P".."$T_old"==0`+`HEAD^{tree}==P^{tree}`+`proj==P`）免重跑；② 有新提交 0 冲突且 `$P..$T_old` 0 高危（#1–#3）走增量 `S5b`（仅 `P` 变或 `origin/trunk` 在 `T_old` 后再移才触发 #5）；③ 冲突/高危/再移全量回归。
   - **纵横二维正交与体量继承铁律（研发流正本）**：横向调度（出版本→第 X 车次→A/B/C 车厢）× 纵向体量（`small`/`medium`/`large` 完整 `S0..S7`）正交不替代；中/大任务收尾与后续车厢继承父任务与车次体量，派单锁双标（`expected_scale`/`parent_task`）禁自降 `scale=small`；**仅真独立 `fix/<单号>`（`≤ 2` 文件、独立 `episode`、0 契约变）**准用 `scale=small` + 10–30 行 `brief_design` + `S3` 轻审 + 定向自测 + `S5` 独立审直合目标主干（同 `episode` 降档凭 5 重 `scale_override_ref=S-*`）。
   - **直出版本**：满 3/5 车在 `proj/<项目名>` 封箱内测（非 `rc`），反合 `trunk` 后在 `trunk` 打 `vX.Y.Z-rc.N`（不改源码）；封箱期 `trunk` **不冻结**，无耦合照推。
2. **出版本平衡点、单车次上限与无耦合并发**：
   - **单车次上限**：改动 **`≤ 25` 文件**（`1–3` 项 P1 + `0–3` 项 P2，无待办不造任务；依赖放同车）；`XL` 写栅栏**不冻无冲突真机测**。
   - **满 3/5 车出版本（废除活跃车次 ≤ 2 与 RC ≤ 1 写死）**：`proj/<项目名>` 常态满 **`3` 车次**出 1 版（干净单车可提前）；老板明批超长 8–9h（`dao settled`）放宽至满 **`5` 车次**（完结回落 3 车）；引擎 `DAO-142` 硬拦 `[GATE1_*]`/`[GATE2_RC_CUT_WATERGATE]`/`[GATE4_S5A_MERGE_BACKLOG]` 见 `qi-code-build-gates` 做法·五。配额内与跨项目无耦合车次直并发，弱耦合（1–2 索引文件）设计并跑、写码接力，受 4 物理上限限流（同机重编译 `≤ 2`/质检积压 `≥ 2`/真机独占/并发上限或 P0）。
   - **3 态**：`ACTIVE`（封车只出不进，仅 P0 `WIP ≤ 1` 插队，锁双标）｜ `PLANNED`（未开工未满 25 个文件，可预排）｜ `BACKLOG`（滚下车次/下版）。
3. **确定性拉单引擎、安全点协作抢占与契约失效重冻**：
   - **闸门 0**：命中 `P0_active`/`write_barrier_blocks(slice)`/`downstream_backpressure`（积压 `≥ 2` 车次或配额红灯）**停开新车厢**，先收口与 P0。
   - **顺位 1..5**：`1. 真 P0 热修` > `2. 返修（原会话续修）` > `3. 当前车次就绪车厢` > `4. 接力下车次（合发 1 条播报②）` > `5. 下车次 S1–S3 预研`。
   - **安全点协作抢占（禁裸 `wip:` 提交）**：老批返修撞上原开发已接新批时，收完当前 `≤ 5–10m` 原子步执行单槽命名 `git stash push -u -m "wip/<branch>/<task>"` 暂存（**严禁本地 `wip:` commit 或 `--no-verify`**），原地切回老批修净再 `stash pop` 恢复（新活仅剩 `≤ 5m` 可顺手收官；不可中断重活 `> 15m`/红区/积压 `≥ 2` 返修才派 1 弹性分身）。
   - **Lookahead 契约联动**：若 `b01` 施工期变更已冻共享契约，立即标 `b02` Lookahead 为 **`INVALIDATED`**，重冻契约并重检后再放行 `b02` 施工。
4. **`S5a` 批内合干与 `S5b` 列车出包（隔离熔断 + 棘轮收口）**：
   - **`S5a`（`stage=S5a`）**：冒烟+定向 QC（L2b）+冷盲 QA 过双关合 `proj/<项目名>`（日常小修合 `trunk`）；
   - **`S5b`（`stage=S5b`）**：满 3/5 车次在 `proj/<项目名>` 封箱内测（非 `rc`），跑全端 L3+整机终审+`floor-guard` 后三档反合 `trunk` 再打 `vX.Y.Z-rc.N`（轮次遵 `shu-ti-blind-review`/`DAO-127`）；新问题按 **`shu-code-rc-pipeline-verify`** 3 问分流与 2 道锁；灾难车次 `git revert` 逐出。
5. **组织弹性上限与防空转三公式（G-1 / G-2 / G-3）**：
   - **重型组织上限（静态 ≠ 动态）**：主控 1；架构常态 1–2、重型 **`≤ 4`**；**测总与质总各唯一 1**（忙扩执行员）；二级直管 **`≤ 7`/顶 `≤ 9`**（动态受 `fa-ti-orchestrate`/重构建 `≤ 2`/真机/背压约束）。
   - **G-1 低水位公式与 3 类豁免**：`load = active_workers / resident_pool` 持续 2 窗或 `> 15m` 低于 `40%` 时，仅①与用户定方案、②`ready_backlog == 0`、③显式标注强耦合/`XL` 写代码栅栏（不冻无冲突测试）合法；其余判非法空转立查 4 凶（未增量放行/测审堵车/架构倒挂/依赖未拆）。
   - **G-2 按车次共享工作区（节拍联动 `5/7`）**：1 项目 1 共享支，1 车次 1 共享 worktree（短命 ref 直合同一共享支，无依赖车次并行直合）；`--max-worktrees`=`1+车次(3/5)+1(wt-qc)`=**`5/7`**（禁按人/单/返修/SHA，不硬死 `<=5`）。
   - **G-3 `W0` 契约先行增量放行**：不依赖未冻共享契约的独立 S/M 切片，过 `S1–S3` 最小前置审即先行开工（绝不绕过 `require_artifacts_stages` 或封批）。
   - **表 A 固定 8 行禁合行**：`S0..S7` 维持 8 行（`S5` 格内 `1. S5a / 2. S5b`），表 B 称「第 X 车次与 A/B/C 车厢明细」。

## 执行清单

1. S0 完成客观 P0–P3 分级、排车次（单车次 `≤ 25` 个文件，1–3 项 P1 + 0–3 项待办 P2）与满 3/5 车次出版本边界，薄主控播报①第 X 车次与 A/B/C 车厢总表并定确认/单班自动模式
2. 明确唯一共享支（项目 `proj/<项目名>` 切 `feat/t<N>-<单号>`，小修 `trunk` 切 `fix/<单号>`），**1 车次 1 共享 worktree（`5/7`=1+3/5+1，禁按人/单/返修/SHA）**
3. `W0` 共享契约先行，不依赖未冻契约的独立车厢增量放行；在途车次按闸门 0 → 顺位 1..5 确定性拉单
4. 老批返修用单槽命名 `git stash push -u -m "wip/<branch>/<task>"` 抢占（禁裸 `wip:` commit）；`b01` 改契约立标 `b02` `INVALIDATED` 重冻
5. 车次过 `S5a` 合 `proj/<项目名>`（日常小修合 `trunk`）；满 3/5 车次过 `S5b` 全端 L3+整机终审+`floor-guard` 按三档反合 `trunk`
6. `S6/S7` 老板拍板合 `main` 升源码版本号打 `vX.Y.Z` 推内网（开源先请示），四账齐平回落确认模式

## AI 做不到的

拍板封版 `trunk` 合 `main` 打 Tag、授权开源推、批 P0c 插队、批 `proj/<项目名>` `revert` 灾难车次及扩常驻，须用户决定。

## 做法

### 一、发版列车外环 × 批次中环流程图

```mermaid
flowchart TD
    S0["S0 排车次(<=25个文件)+满3/5车+播报①"] --> S13["S1-S3 预排(改契约标INVALIDATED)"]
    S13 --> S4["S4 封车厢施工(闸门0->顺位1..5; 命名stash)"]
    S4 --> S5A["S5a 车次合proj/<项目名>(日常小修合trunk)"]
    S5A -->|"满3车(明批超长5车)"| S5B["S5b proj封箱内测非rc(L3+终审->反合trunk打rc.N)"]
    S5B -->|"老板拍板"| S67["S6-S7 trunk合main打vX.Y.Z -> 请示开源推 -> 回落"]
```

### 二、4 类作业场景挂载与最短正反例

| 场景 | 挂载方式 | 关键边界 |
| --- | --- | --- |
| **场景 1：常规研发** | 出版本 × 车次 × 车厢 | `S5a` 合 `proj/<项目名>`（小修合 `trunk`），满 3/5 车 `S5b` 三档反合 `trunk` |
| **场景 2：紧急热修** | `shi-code-hotfix`（`hotfix/p0-*`） | `P0 WIP ≤ 1`；`≤ 2` 文件 30m 极速，`> 2` 文件升架构师+`S5a`，锚 `origin/trunk` 或 `origin/proj/<项目名>` |
| **场景 3：重型降熵** | `shi-code-de-entropy`（`batch/b00-*`） | 独占 `XL` 写代码栅栏，**不冻无冲突真机测试**，保留 D2/D6 介入 |
| **场景 4：稳态巡检** | `shi-code-maint-loop` | 活跃多批期产出回流 `S0` 禁塞 `ACTIVE` 批；上线稳态期保持 M3/M4 自治 |

- **反例**：在途批塞 4 个 P2；提交 `wip: temp` 用 `--no-verify` 绕钩；攒 6 批合 `main`；或收尾切片自降 `scale=small` 绕详设。
- **正例**：第 1 车次封车、新 P2 入第 2 车次；返修 `git stash push -u -m "wip/feat-t02/t42"` 修净 `pop`；双标 `expected_scale`/`parent_task`；满 3 车次在 `proj/<项目名>` 封箱出 `-dev` 过 `S5b` 反合 `trunk` 再打 `v1.2.0-rc.1`。

## 做到什么算好

- 满 3 车次（明批超长 5 车次）出版本、无耦合并发，`trunk` 常绿，0 蔓延/0 `wip:` 拒收/0 非法空转。

## 为什么成立

三层分支隔离项目集成与内部干线，单写队列与三档反合防漏测，满 3/5 车次与无耦合并发稳住节拍。

## 什么现象说明它可能错了

- 在途批不断加塞致 3 周不封箱、全员苦等一份巨石详设空转 `< 40%`、或向不可变 Tag 强行 cherry-pick：立即按原则 1–5 纠偏。

## 来源与继承

- 挂 `dao-code-lifecycle`，协同 `uses:` 全卡构成研发流调度正本。
