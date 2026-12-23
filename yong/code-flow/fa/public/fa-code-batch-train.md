---
id: fa-code-batch-train
layer: 法
mode: 固定
title: 流水线、三层分支、批次冻结与发版列车调度法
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
version: 2
derived_from: 继承 dao-code-lifecycle；DAO-105 研发流正本；v2（DAO-119）补纵横二维正交与切片体量继承铁律（[已批重构→DAO-119-U1] R-03）
---
# fa-code-batch-train 流水线、三层分支、批次冻结与发版列车调度法

## 原则

1. **三层分支拓扑与逻辑批优先**：
   - **`main`（正式主线，`vX.Y.Z`）**：仅接受通过 `S5b/S6` 全端验收的 `release/vX.Y.Z` 合入；推内网后，**推送开源远端前必显式请示用户**。
   - **`trunk`（常绿集成干线，兼容旧 `<dev-branch>` 别名）**：随时可编译、随时可切包；严禁原地裸改。
   - **默认逻辑批 vs 条件物理批 vs 极小单修**：常规解耦批以逻辑批 `b01..b<N>` 管理，切 `feat/b<N>-<单号>` 过 `S5a` 5 步双关直合 `trunk`（零双重合流、100% 兼容 `dao-code verify --require-ancestor`）；仅拆开即编不过的多人强耦合捆绑包或 `XL` 重构拉物理 `batch/b<N>-<主题>`，合 `trunk` 立删。
   - **纵横二维正交与体量继承铁律（研发流唯一正本）**：横向调度轴（列车→批次→切片）× 纵向质量轴（`small`/`medium`/`large` 完整 `S0..S7`）正交不替代；中/大任务收尾切片、接续波与补齐波继承父/批真实体量，派单锁双标（`expected_scale`/`parent_task`）禁自降 `scale=small`；**仅真独立 `fix/<单号>`（`≤ 2` 文件、独立 `episode`、0 契约变）**准用 `scale=small` + 10–30 行 `brief_design` + `S3` 轻审 + 定向自测 + `S5` 独立审直合 `trunk`（同 `episode` 特例降档仅凭总监/用户 5 重绑定 `scale_override_ref=S-*`）。
   - **短命发版分支 `release/vX.Y.Z`**：列车封箱时从 `trunk` 切出并打 `vX.Y.Z-rc.1`（附变更清单）；联调期间 `trunk` **绝不冻结**，下趟列车照常推进。
2. **两条算批硬顶与 3 态动态滚批**：
   - **单批硬顶**：常规单批总触达 **`≤ 25` 文件**（`1–3` 项核心 P1 + `0–3` 项防饥饿 P2，无 P2 免造活，强耦合必捆同批）；`XL` 重构独占批立写代码栅栏，**绝不冻无冲突真机测试**。
   - **列车硬顶**：每 **`1–3` 批**组成 1 趟发版列车，满 3 批强制封箱发车（干净单批可提前发车）。
   - **3 态动态滚批**：`ACTIVE`（开工封批只出不进；仅 P0a/P0b/P0c 且 `P0 WIP ≤ 1` 可插队；全部批内切片锁定纵横双标禁降档）｜ `PLANNED`（未开工且未满 25 文件，可补位进 Lookahead 锁契约）｜ `BACKLOG`（新需求滚入下批或下趟列车）。
3. **确定性拉单引擎、安全点协作抢占与契约失效重冻**：
   - **闸门 0（精确准入谓词）**：若 `P0_active` 或 `write_barrier_blocks(slice)` 或 `downstream_backpressure`（QC/QA 待审队列 `≥ 2` 批或配额红灯），**暂停新开开发切片**，优先疏通收口与 P0。
   - **顺位 1..5**：`1. 真 P0 热修` > `2. 老批打回返修（吃热缓存）` > `3. 当前在途批未认领 Ready 切片` > `4. 当前批无活时错峰接力下一批已解锁 Ready 切片（按批次切换合并发 1 条薄主控播报②）` > `5. 架构/测试做下批 S1–S3 只读 Lookahead`。
   - **安全点协作抢占（禁裸 `wip:` 提交）**：老批返修撞上原开发已接新批时，收完当前 `≤ 5–10m` 原子步执行单槽命名 `git stash push -u -m "wip/<branch>/<task>"` 暂存（**严禁本地 `wip:` commit 或 `--no-verify`**），原地切回老批修净再 `stash pop` 恢复（新活仅剩 `≤ 5m` 可顺手收官；不可中断重活 `> 15m`/红区/积压 `≥ 2` 返修才派 1 弹性分身）。
   - **Lookahead 契约联动**：若 `b01` 施工期变更已冻共享契约，立即标 `b02` Lookahead 为 **`INVALIDATED`**，重冻契约并重检后再放行 `b02` 施工。
4. **`S5a` 批内合干与 `S5b` 列车出包（隔离熔断 + 棘轮收口）**：
   - **`S5a`（`stage=S5a`）**：目标栈编译冒烟 + 定向 QC（L2b）+ 独立冷盲 QA 审过 5 步双关合入 `trunk`；
   - **`S5b`（`stage=S5b`）**：切 `release/vX.Y.Z` 打 `rc.N`，统一全端编译装机 L3 + 发版前整机终审（与 `S5a` 隔离 `max_rework_rounds = 2` 计数）；RC 期缺陷须在 `trunk` 与 `release/*` 双向同步（`trunk` 修完 cherry-pick 进 `release/*`，或在 `release/*` 直修反向合 `trunk`）；灾难单批可在 `release/vX.Y.Z` 上 `git revert` 逐出，其余批照常发车；列车合 `main` 前必跑列车级 `floor-guard` 棘轮门禁收口。
5. **组织弹性上限与防空转三公式（G-1 / G-2 / G-3）**：
   - **重型组织上限（静态编制 ≠ 动态并发）**：薄主控 1 人；领域架构师常态 1–2 人、重型多批按域或互斥子域扩至 **`≤ 4` 人**；**测试负责人与质检负责人全局各唯一 1 人**（忙时只扩手下执行员）；每位二级直管建议 **`≤ 7` 人、硬上限 `≤ 9` 人**（动态活跃并发仍受 `fa-ti-orchestrate` 甜点/重构建 `≤ 2`/真机/背压约束）。
   - **G-1 低水位公式与 3 类豁免**：`load = active_workers / resident_pool` 持续 2 窗或 `> 15m` 低于 `40%` 时，仅①与用户定方案、②`ready_backlog == 0`、③显式标注强耦合/`XL` 写代码栅栏（不冻无冲突测试）合法；其余判非法空转立查 4 凶（未增量放行/测审堵车/架构倒挂/依赖未拆）。
   - **G-2 工作区定额公式**：`--max-worktrees K = N_resident + 1 + E_ephemeral`（其中 `E_ephemeral ≤ 2`，`+1` 为主仓干净基线）。
   - **G-3 `W0` 契约先行增量放行**：不依赖未冻共享契约的独立 S/M 切片，过 `S1–S3` 最小前置审即先行开工（绝不绕过 `require_artifacts_stages` 或封批）。
   - **表 A 固定 8 行禁合行**：`S0..S7` 维持 8 行（`S5` 格内编号 `1. S5a / 2. S5b`），表 B 称「批次与切片明细」。

## 执行清单

1. S0 完成客观 P0–P3 分级、算批（单批 `≤ 25` 文件，1–3 P1 + 0–3 P2）与列车组界（1–3 批），薄主控播报①全盘批次与列车表并定确认/单班自动模式
2. 明确本批走逻辑批 `feat/b<N>-<单号>`、条件物理批 `batch/b<N>-<主题>` 或极小单修 `fix/<单号>`，按 `K = N_resident + 1 + E_ephemeral(≤2)` 控工作区定额
3. `W0` 共享契约先行，不依赖未冻契约的 S/M 切片增量放行；在途批按闸门 0 → 顺位 1..5 确定性拉单
4. 老批返修用单槽命名 `git stash push -u -m "wip/<branch>/<task>"` 抢占（禁裸 `wip:` commit）；`b01` 改契约立标 `b02` `INVALIDATED` 重冻
5. 批内过 `S5a`（`stage=S5a`）合 `trunk`；累计 1–3 批从 `trunk` 切 `release/vX.Y.Z` 打 `rc.N` 过 `S5b`（`stage=S5b`）全端 L3 + 发版前整机终审 + 列车级 `floor-guard` 棘轮
6. `S6/S7` 合 `main` 打 `vX.Y.Z` 推内网（推开源远端先请示用户），四账齐平并将自动模式回落确认模式

## AI 做不到的

拍板发版列车合入 `main`、授权推送开源远端、批准 P0c 特批插队、批准 `release/*` 上 `revert` 逐出灾难批及扩编常驻编制，须用户决定。

## 做法

### 一、发版列车外环 × 批次中环流程图

```mermaid
flowchart TD
    S0["S0 入池算批(<=25f)与列车组界(1-3批) + 播报①"] --> S13["S1-S3 详设/契约/用例(Lookahead; 改契约标INVALIDATED)"]
    S13 --> S4["S4 封批切片施工(闸门0->顺位1..5; 命名stash抢占)"]
    S4 --> S5A["S5a 批内合干(目标栈冒烟+定向QC+冷盲QA -> 合trunk)"]
    S5A -->|"累计1-3批(满3批强制封箱)"| S5B["S5b 切release/vX.Y.Z打rc.N(全端L3+整机终审+棘轮)"]
    S5B -->|"通过"| S67["S6-S7 合main打tag推内网 -> 请示开源推 -> 复盘回落"]
```

### 二、4 类作业场景挂载与最短正反例

| 场景 | 挂载方式 | 关键边界 |
| --- | --- | --- |
| **场景 1：常规研发** | 列车外环 × 批次中环 | 逻辑批直合 `trunk`，1–3 批一列车过 `S5b` |
| **场景 2：紧急热修** | `shi-code-hotfix`（`hotfix/p0-*`） | 全局 `P0 WIP ≤ 1`；`≤ 2` 文件 30m 极速，`> 2` 文件升架构师+`S5a`，支持 cherry-pick 进 `release/*` |
| **场景 3：重型降熵** | `shi-code-de-entropy`（`batch/b00-*`） | 独占 `XL` 写代码栅栏，**不冻无冲突真机测试**，保留 D2/D6 介入 |
| **场景 4：稳态巡检** | `shi-code-maint-loop` | 活跃多批期产出回流 `S0` 禁塞 `ACTIVE` 批；上线稳态期保持 M3/M4 自治 |

- **反例**：在途批塞 4 个 P2；抢修提交 `wip: temp` 用 `--no-verify` 绕钩；攒 6 批一次合 `main`；或中/大批收尾切片自降 `scale=small` 绕详设。
- **正例**：`b01` 封批只出不进、新 P2 入 `b02`；返修用 `git stash push -u -m "wip/feat-b02/t42"` 暂存切回修净后 `pop`；切片双标 `expected_scale`/`parent_task` 继承体量；每 2–3 批切 `release/v1.4.0` 打 `rc.1` 发车。

## 做到什么算好

- 在途活跃执行批 `≤ 2` + RC 列车 `≤ 1`，`trunk` 始终常绿可编译，0 范围蔓延、0 `wip:` 钩子拒收、0 非法空转、每 1–3 批稳态发车。

## 为什么成立

逻辑批合常绿 `trunk` 消除双重合流，短命 `release/*` 解耦联调与下趟开发，两条硬顶与确定性拉单把多批流水线变成可预测工业节拍。

## 什么现象说明它可能错了

- 在途批不断加塞致 3 周不封箱、全员苦等一份巨石详设空转 `< 40%`、或向不可变 Tag 强行 cherry-pick：立即按原则 1–5 纠偏。

## 来源与继承

- 挂 `dao-code-lifecycle`，与 `fa-code-wbs-concurrency`、`shu-code-worktree-merge`、`fa-code-branch-issue-merge`、`fa-code-verify` 协同构成研发流流水线调度正本。
