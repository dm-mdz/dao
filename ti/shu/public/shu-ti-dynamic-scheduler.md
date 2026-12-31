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
version: 5
derived_from: fa-ti-orchestrate；DAO-150/151/176/181/183
---
# shu-ti-dynamic-scheduler 双态动态调度与实时观测者闭环术

## 原则

1. **三层与 30 秒 4 步**：本卡为中大多车厢动态调度、吞吐主指标与 3 条队列/物理闸律、Event A–F（含 `pre-S5a`/2 跳/小快轨/审研并发）、指针门铃与 5 节点看板正本。列车=耦合墙（`1->2->3车`）；车厢=0 重叠单元；跨车补位=队列阀门。① 锁 `train_window`（`3-train`/`5-train`）填 6 字段；② 空闲前 1s 三眼扫（0 活单/微·小/单厢/纯问答/10s 静查跳过）；③ 按 Event A–F 处置；④ 封箱附 `[scheduler-brief]`（微·小免）。
2. **吞吐主指标 + 3 条队列/物理闸调度律（`DAO-176`/`DAO-191` H1，0 百分比占用目标）**：
   - **规则 1（主指标唯一导向）**：只盯 ① **有效吞吐**（过 QC+QA 双关净完成数，不算返工假活）、② **有效并发度**（0 重叠并发数）、③ **交付周期/等待占比/FPY**（微型 `<=15m`）。**严禁设百分比占用目标或凑数字拆碎/混三池/造假活**；池账记 `active / P_eff`（`P_eff = total - excluded_whitelist`，4 白名单：① 薄主控；② 静默终审/需求质检；③ 未触平台/硬件专岗；④ `quota_cooldown`/`BLOCKED_HW` 单列 `excluded_cooldown=<n>`；`IDLE`/`ERROR`/`WAITING_USER` 计 `0`）。
   - **规则 2（队列准入与三阶段，微/小/单厢/`N=1`/`P_eff<=1` 免）**：① **装填**：有 `ready_backlog>0` 且 0 物理闸，按空闲开发槽每次 `+1` 拉已冻契约厢，**测试标 `备例/待首交` 0 扣、QA 留余量**；② **稳态与跨车接力**：先完工快车厢直接接下一 0 重叠任务（绝不干等慢兄弟），空闲开发直接开下车共享 WT 推进（Event C/F）；③ **排空（Drain）**：**仅在无就绪下车次/0 重叠待办时生效**，盯测/QA 积压 `<3`（QA 饱和弹性 `<=3`），开发标 `已交卷`。
   - **规则 3（物理硬闸与分流刹车）**：仅物理背压刹停（Event D：WT 满 `5/7`/重编 `>=2`/活 P0/同域返修 `>=2`/连 `>=2` 扫全满 `active==P_eff`）；**QC/QA 积压（`>=3`）刹车仅暂停向已饱和 QC/QA 推新构建，绝不阻断下车次编码或只读设计**；硬闸全清且空出槽位/验核积压回落即解锁。
3. **6 类运行时事件（Event A–F）**：
   - **Event A（返修 · 单人回区隔离）**：缺陷域置 `DOMAIN_PREFETCH_HOLD`（无耦合兄弟不停）；**第 N 车次返修仅召回 1 名对应开发回第 N 车次工作区原会话续修**，其余空闲开发继续推进第 N+1 车次不受阻断；已切 `B` 剩 `<=5m` 先收，否则用路径隔离 `git stash push -m "wip/<branch>/<task>" -- <独占路径>`（禁裸 `stash push -u`/`pop`），修净 `git stash pop 'stash@{n}'`（单引号防析花括号；禁 `wip:`/`--no-verify`）；仅 `B` 为 `>15m` 重活、红区或单人积压 `>=2` 返修，派 1 弹性分身（完退）。
   - **Event B（跨车前移 2->1 车，4 准入）**：① 锁 **`pre-S5a`**（进 S5a/合入/S5b 禁入）；② 老板明示或总监置换（换出未开工等量 P2 至 T2，`<=25f`）；③ 0 重叠；④ Manifest 记 `PROMOTED(id=<X>, T2->T1, auth=boss|swap, swapped_out=<Y|none>, reason=<...>)`。
   - **Event C（空闲补位）**：有空闲槽、0 物理刹车且 `ready_backlog>0` 时在 3/5 车窗每次 `+1`：**P1** `deps=none`+`touch_scope=readonly` 只读 U0/U1/S3；**P2（3 检）** `deps=none`/契约冻 0 重叠 + `IDLE`/WT 未满（规划 `<=5`/冲刺 `<=7`/临 `<=3` 含主仓）/重编 `<2` + `certainty=high`；**P3** `speculative` 禁写、`ready_backlog==0` 禁假活。
   - **Event D（物理硬闸刹车与回滞）**：命中**开发/工作区硬闸**（WT 满/重编 `>=2`/活 P0/同域返修 `>=2`/连 `>=2` 扫全满 `active==P_eff`）锁 `PREFETCH_PAUSED=true`，全硬闸绿且空出 `>=1` 槽解锁；**QC/QA 积压 `>=3` 刹车仅暂停向饱和 QC/QA 推新构建，严禁阻断下车次编码或只读设计**（验核积压 `<3` 解锁）。
   - **Event E（2 跳 + 二级 diff 快核 + 跨组支援）**：2 跳限 (a) QA 后 `<=3f/<=50L` 定点修；(b) QA PASS+`approve` 后 0 改写机械 U5（主 U2/`>3f/>50L`/契约仍二级主签）。定点修抄送二级且 U5 前核 `git diff`（具 **`HOLD`** 否决）；机械 U5 回 SHA `[no-wake]`。**跨组支援**：本域 `ready_backlog==0` 而兄弟积压 `>=6` 零重叠且无 Event D，同 WT 借调空闲开发（序列化提交、继 `parent_task`/`expected_scale`、完归池）。
   - **Event F（旁路小快轨 + 审研并发与跨车接力，`DAO-181`/`S1230-175605`）**：① **Sidecar**：主厢 `ACTIVE` 时，非阻断小单（`<=2f/<=50L`）或带原话 0 重叠 0 契约小需求（`<=8f`）于同 `proj/<名>` 开 Sidecar（`counts_toward_seal=false`），优先空闲/弹性蜂；② **审研并发与跨车接力**：第 N 车次交不可变 `<commit_sha>` 进只读 QC/QA 后，**冻结第 N 车次 WT 只读并立即在 `<=5` 帽内新开第 N+1 车次共享 WT**，空闲开发立刻发车、先完工快车厢直接接下一 0 重叠活绝不干等慢兄弟（禁未过 QA 合旧波）；**进 IDLE 前硬检**：凡 `idle_devs>0` 且存在就绪下车/0 重叠任务且 `WT<5`，**严禁进 IDLE，立刻派活**；第 N 车次返修仅召回 1 名开发回第 N 车次 WT。
4. **1 秒三眼观测、重启自检与 `[scheduler-brief]`**：
   - **探针与跳过闸**：空闲前跑两探针（新 WT/满槽跑 `git worktree list`；0 活单/小单/单厢/纯问答/10s 静查跳过）：`roster_probe`（读花名册+`dao --json status`）与 `queue_probe`（读白板/Manifest，`dao queue` 仅看缺口）；缺标 `N/A（无编排花名册）`。
   - **三眼 + 重启自检（`DAO-181`）**：① **一眼**：核队列与物理闸（空槽无刹车走 Event C，硬闸或连 2 扫全满走 Event D，排空盯积压）；② **二眼**：查 `IN_PROGRESS` 但端 `IDLE` 超 1 轮/`ERROR`/`WAITING_USER`、积压 `>=2` 与 P0b 幽灵日程；③ **三眼**：查未接返修（Event A）、`pre-S5a`（Event B）与同 SHA 重编未用 `-PrebuiltBin`；④ **重启自检**：重启/冷启跑 1 趟双探针补唤醒掉线单，无活单保 0 轮询 0 Token。
   - **封箱体征**：附 `[scheduler-brief]`（含 `excluded_cooldown=<n>`，小单免）；账本/WT 造假判 **P0 `REPORT_MISREPRESENTATION`**，挂死未救或有待办 0 预派无刹车判 **P1**。
5. **跨蜂指针门铃、反过拆、省侦察波与机检 `done_predicate`（`DAO-183`）**：
   - **指针与 `@name` 门铃（禁 CC）**：交接仅传 `#seq`/`task_id`/路径+SHA（**例外：1 号槽人类逐字原话按 `DAO-180` 原文穿透**）；`@name` 仅唤下岗禁 CC，仅阻断/拍板/终交 `@` 主控（正=传指针仅 `@` 下岗；反=转述长报告群发 CC）。
   - **反过拆 + 省侦察 + `done_predicate`**：禁拆紧耦合/单函数，无拆方案需求跳过独立侦察波；派单必填可执行 `done_predicate`（命令+断言，正=`ctest exit=0`；反=单函数拆 3 蜂或写“看起来好了”）。

## 执行清单

1. 中大锁 `train_window` 填做法·一 6 字段（缺 `deps`/`touch_scope`/`done_predicate` 禁入池；小免）
2. 进空闲前过跳过闸，1 秒 `roster_probe`+`queue_probe` 核队列与物理闸，按 Event A–F/做法·二自愈，重启跑 1 趟自检，守原则 5，发 5 节点看板
3. 封箱附 `[scheduler-brief]` 交 QA，每 1–2 期随 `shu-ti-meditate-replay` 校准

## AI 做不到的

拍板 `5-train`、冲刺扩容（WT `<=7`/厢 `<=9`）、老板 Event B、连换 2 次熔断及晋升。

## 做法

### 一、6 字段 Schema

|字段|允许值|用途|
|---|---|---|
|`carriage_id`|如 `T1-A`/`T2-B`|编号与车次|
|`deps`|`none` \| `blocking:<id>` \| `contract:<W0>`|阻塞判定|
|`touch_scope`|`readonly` \| 精确写白名单|0 重叠校验|
|`est_scale`|`light`(`<=2f`) \| `medium`(3–8f) \| `heavy`(9–15f/重编)|舒适区与编槽|
|`certainty`|`high` \| `speculative`|`speculative` 禁写|
|`done_predicate`|可执行命令+退出/断言（如 `ctest exit=0`）|机检验收，禁“好了”|

### 二、6 类异常自愈表

|#|阈值|自愈动作|报人|
|:-:|---|---|---|
|1|存在空闲开发槽且 `ready_backlog>0`、0 物理刹车|Event C（P1->P2 三检）每次 `+1` 补位；`ready==0` 兄弟 `>=6f` 启 Event E 支援|免|
|2|多槽连 2 扫 `IDLE` 且 `ready_backlog>0`（非 3 白名单；建构期测/QA 0 扣）|查 4 凶（详设/测审/包办/依赖）排障，禁假活|仍堵报人|
|3|`IN_PROGRESS` 端 `IDLE` 超 1 轮/`ERROR`|查日志->补唤 1 次->配额冷却换槽|连换 `>=2`/耗尽|
|4|QC/QA 饱和积压 `>=3`（或工头 `>=2`）|`<=3` 人轻组长 `35%/60%` 亲干；仅暂停向饱和 QC/QA 推新构建（不拦下车编码/设计）|连 `>=2` 车晋升|
|5|WT 满（`5/7`/临 `3`）/重编 `>=2`/同 SHA 重编|启 Event D；清僵尸 WT；`-PrebuiltBin` 复用|冲刺扩容报批|
|6|幽灵日程或连 2 轮同错|P0b 溯源提单（禁 `[no-wake]`）；同错 `report-gap`|无法止血立报|

### 三、封箱可核体征（主指标置顶、队列与槽位实况、0 百分比目标，微/小单免）

```text
[scheduler-brief] window=3-train tier=large | PRIMARY: throughput=4_carriages/2.5h(1.6/h) eff_conc=4.2 cycle_p50=38m wait_ratio=12% fpy=80% | POOL_STATE: phase=steady dev_active=6/8 test_backlog=1 qa_backlog=0 pool_reserve=1 excluded_whitelist=4(director:1,final_qa:1,untouched_hw:2) excluded_cooldown=0 | events: rework=1 promoted=1 prefetched=2 fast_2hop=1 brake_trips=0 wake_heals=0 | wt_now=2/5 stalls_open=0 | alerts=none
```

### 四、5 节点看板与两行抬头模板

1. **5 节点（禁刷屏）**：① 发车；② 切大阶段（设计→开发/开发→S5b/质检→合入）；③ 调度/异常（返修/前移/快轨/补位/ETA 漂移 `>5` 分）；④ 拍板；⑤ 封箱。
2. **两行抬头 + 4 列表 + 动态行**（`第 X 列车`=耦合墙，`A/B/C 车厢`=并发单元）：

```text
【任务名 · 第 X 列车 · 步序 done/N（当前阶段）】
进度：已耗时 X 分 · 本步剩约 A 分 / 总剩约 B 分｜阶段<装填/稳态/排空>·开发活跃 M/P·验核 <态/积压>｜白名单豁免 W｜工作区 K/上限｜插队/返修 R
| 车厢/步序 | 任务内容 | 状态 | 预计剩余耗时 |
动态调度：<补位/前移/返修/2跳快道/刹车实况或无>
```

## 做到什么算好

- 吞吐/并发/周期提升，三池清晰不混池，0 百分比占用目标 0 假活；2 跳保 `HOLD`；指针门铃 0 群发；封箱交 `[scheduler-brief]`。

## 为什么成立

以有效吞吐为唯一导向、队列准入与物理硬闸为执行律，既排障防拥堵又彻底杜绝凑占用数字、过拆与群发内耗。

## 什么现象说明它可能错了

- 无物理硬闸瞬峰急刹：违 Event D；为凑占用数字混池/逼小单造假活或硬拆紧耦合/转述长报告 CC：违 Goodhart 与原则 5。

## 来源与继承

- 挂 `fa-ti-orchestrate`，联 `uses`。
