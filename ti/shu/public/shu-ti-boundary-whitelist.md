---
id: shu-ti-boundary-whitelist
layer: 术
mode: 固定
title: 有界动态边界白名单、单点 <= 5 行快速修复通道与 U1 只读收敛放行术
parent: [fa-ti-orchestrate]
uses: [dao-ti-01, shu-ti-handoff, shu-ti-wave-foreman, shu-ti-blind-review]
use_when: 车厢触及紧耦合边缘文件、返修熔断需单轮收敛、隔离实机需临时放行、在途联调/RC 需走单点 `<= 5` 行快速修复，或总控在 U1 纯只读文档收敛期启用 +1 轮有界放行时
not_when: 常规排车次扩需求、修改共享协议/核心底座/安全鉴权，或试图绕过框架锁、真机验收、独立质检与外部发布双确认时
problem_types: ["静态白名单过死致反复停工请示", "放开白名单后无限扩张失控", "把30行改动拆成多次5行微修绕审", "工头亲改微修后变相自审", "借微修绕过draft_sha256双确认或框架锁", "多类单轮解锁叠加突破每期上限"]
preconditions:
  - 已锁定当前任务号、所属车次/车厢基线及 AI 自主放权边界清单
  - 审批主体为有权上游（域架构师/薄主控/用户），严禁执行岗自批
  - 具备可落盘审计凭证路径（dao settled scope=本期 与同血缘 escalation_ref 或提交标记）
lifecycle: 在用
version: 5
derived_from: shu-ti-boundary-whitelist v1–v4（DAO-122–136）；v5（DAO-147/S1228-184139）仅删卡内重复抄录，冷读零歧义保留全部边界细节
---
# shu-ti-boundary-whitelist 有界动态边界白名单、单点 <= 5 行快速修复通道与 U1 只读收敛放行术

## 原则

1. **五重有界动态白名单（封闭 4 类枚举）**：仅允许在做法一 4 类封闭枚举内申请临时放权，表外一律拒收或报用户；每次放权须锁定单次上限（Ceiling）、频次顶、互斥熔断与有权审批主体（严禁执行岗自批）。
   - **按等级分轨与互斥边界**：全阶段（含 U1）P0/P1 分轨阈值、独立质检鉴证条件（`prior_p0_closed=true` + 规范 `root_cause_key`）及互斥上限完整定义见**做法一表**与 `shu-ti-blind-review`（`u1_readonly_doc_converge` 与 `[director_r3_unlock]` 共享 `director_max_unlocks=1` 不叠加，两类总监标签严禁跨类混用）。
2. **自动过期回收与引擎硬校验**：放权强绑 `task_id`/`episode`，随 `dao finish`/`dao abandon`/车次关闭自动回收，禁跨任务顺延或私写静态白名单；同类边缘连 `>= 2` 批触发走 `dao report-gap` 升级正式规则。单轮熔断解锁必在**末次失败评价后**新录 `scope=本期` `settled` 并在同血缘重试传 `escalation_ref=<S-*>`（校验规则见做法二）。
3. **单点 `<= 5` 行快速修复（`[tiny-hotfix]`）守 6 条机械铁边界**：仅用于在途联调/RC 低危单点止血，以做法三 6 把机械锁封死拆分绕审、工头自审与跨流破红线。
4. **6 条 AI 自主微扩/放行令不可自行豁免底线（用户当轮直连明令拥有绝对最高豁免权）**：本条仅约束 AI 自主微扩、`[tiny-hotfix]` 与放行令不可自行豁免做法四 6 条底线，命中立拒上报；真实人类用户对全部 AI 规则拥有绝对最高豁免权，当轮直连明令执行或跳过（总监经 4 字段《明确放行令》透传）且工具可安全完成时直接照办留证，仅客观物理步骤到末步交人。

## 执行清单

1. 核申请事项落入做法一封闭 4 类枚举（表外拒收/报人），且无同车次其他车厢交集、未破频次顶与 `<= 1` 轮互斥不叠加红线
2. 由有权上游签发 5 字段 `dynamic_whitelist_grant`（禁执行岗自批）；单轮熔断解锁必在末次失败后新录 `scope=本期` `settled` 并传 `rework_of=<T> escalation_ref=<S-*>`
3. 走 `[tiny-hotfix]` 前机检做法三 6 条铁边界（`git diff --numstat` Churn、整车次累计、高敏黑名单、`floor-guard exit=0`、跨流边界、`[tiny-hotfix]` 标题）
4. 工头/架构师亲写 `[tiny-hotfix]` 自动回避自审，必过独立 QC 真宿主复测与冷盲 QA 全量 diff 终审
5. `finish`/`abandon` 自动回收临时放权并核还原清单；连 `>= 2` 批同边界触发走 `dao report-gap`

## AI 做不到的

未获用户当轮直连明令而由 AI 自行突破 4 类枚举或每期 `<= 1` 轮解锁顶、借微修改高敏协议/鉴权、自行豁免做法四 6 条 AI 自主放权底线，及绕过口令/验证码/系统安全弹窗等客观须人手步骤（用户当轮直连明令拥有绝对最高豁免权）。

## 做法

### 一、封闭 4 类有界动态白名单表（表外一律拒收或报用户）

| `category` | 适用边界 | 单次硬上限（Ceiling） | 频次顶与互斥熔断 | 审批主体与引擎凭证（禁执行岗自批） |
| --- | --- | --- | --- | --- |
| `slice_scope_micro_expand` | 车厢施工撞紧耦合边缘文件（相邻头/单测/耦合目标） | `<= 2` 文件或 `<= 1` 窄子目录；与在途同车次其他车厢 **0 交集** | 每任务 `<= 1` 次（禁链式再扩） | 域架构师（本域内）或总监（跨车厢） |
| `rework_single_round_unlock` | P1 R3 触发 `DIRECTOR_TRIAGE_REQUIRED`，或 P0 质检鉴证前 P0 闭环且新不同根因触发修补专用 `DIRECTOR_TRIAGE_REQUIRED`（P0 同根因 2 轮/硬顶 4 轮或 P1 R4 须老板直批） | 仅 **`+1` 轮**，附收敛根因 diff | **P1 与 `u1_readonly_doc_converge` 共享 `director_max_unlocks=1`；P0 新根因独立 `director_max_p0_new_root_unlocks=2`、硬顶 `p0_hard_ceiling_rounds=4`，两类标签严禁混用或叠加** | P1 R3 总监签 `[director_r3_unlock]`/`[tolerate_and_proceed]`（附 `tolerance_ref`）；P0 质检鉴证新根因仅签 `[director_p0_new_root_unlock]` 补修（禁容忍）；同根因/硬顶 4 轮/P1 R4 必用户直批附原话（`BOSS_ESCALATION_REQUIRED`）+ `scope=本期` `settled` + 同血缘 `escalation_ref=<S-*>` |
| `isolated_test_temp_auth` | 独立测试/实机需临时新增非破坏隔离范围 | `<= 1` 项沙盒/隔离范围；必附测后还原清单 | 每任务 `<= 1` 活跃项 | 域架构师/总监（翻译用户授权，守 4 字段《明确放行令》） |
| `u1_readonly_doc_converge` | U1 纯只读详设/白板（**0 产线改数且仓库 `LOCKED`**），仅剩 `<= 2` 处局部精度/数字/分片缺口（已并入 P1 R3 `[director_r3_unlock]`） | 仅 **`+1` 轮**（进 R4）；0 扩范围/0 改方向/0 超文件总盘 | **独占互斥、严禁叠加：与 `[director_r3_unlock]` 共享 `director_max_unlocks=1`，单议题/整期仅限 `<= 1` 次，R4 未 PASS 强制升级 `BOSS_ESCALATION_REQUIRED`（禁再用 `rework_single_round_unlock` 叠跑 R5）** | 薄主控/总监：必在**末次失败评价之后**新录 `scope=本期` `settled`（含 `[director_r3_unlock]`、QA `review_ref`、精确窄清单与绑定任务号）并在同血缘重试显式传 `escalation_ref=<S-*>`（对齐 `dao_rework_gate.c:727-770`，引擎硬拒过期/复用/跨类/无证二次放行） |

### 二、5 字段机器可审计凭证模板（`dynamic_whitelist_grant`）

```text
dynamic_whitelist_grant:
  grant_id: "<S-* settled ID>"
  category: "<slice_scope_micro_expand|rework_single_round_unlock|isolated_test_temp_auth|u1_readonly_doc_converge>"
  approver_and_source: "<审批角色 + 老板授权/QA review_ref 溯源，禁执行岗自批>"
  exact_delta_and_ceiling: "<精确增量范围 + 同车次其他车厢0重叠/整期额外解锁<=1轮核验>"
  expires_and_restore: "task:<T> finish|abandon 自动回收 + 测后还原清单"
```

- 单轮熔断解锁必传 `dao start-task ... rework_of=<T> escalation_ref=<S-*>`，由 C11 引擎（`dao_rework_gate.c:727-770`）硬验新鲜度与血缘绑定，过期/复用/跨期硬拦 `ESCALATION_REF_INVALID` / `ESCALATION_REF_STALE`。

### 三、极小热修快速通道（`[tiny-hotfix]`）6 条机械铁边界

1. **Churn 机械上限（拒净行数作弊）**：`git diff --numstat` 统计纯生产源码必满足 **`added_lines <= 5` 且 `added_lines + deleted_lines <= 10`**，单次 **`<= 1` 个生产文件**（配套新增回归单测不计入 5 行上限，总改动 `<= 2` 文件）。
2. **整车次与全 RC 累计双熔断**：统计 `git log --grep="\[tiny-hotfix\]" <base>..HEAD`，同时硬锁 **累计 `<= 2` 次提交** 且 **累计生产 Churn `<= 16` 行**，且 **同一文件或函数连续第 2 次微修立即熔断**，强制回退标准三层派单并做根因排查。
3. **高敏路径黑名单（物理禁走快通）**：命中 `proto/|schema/|migrations/|auth/|crypto/|security/|lock|ipc|rpc|libdm/|ti/|coupled.toml|CMakeLists|package.json|Cargo.toml|.githooks/` 或项目受保护契约/底座目录，以及任何削弱门禁断言的改动（必过 `floor-guard exit=0`），一律禁止。
4. **工头亲改零自审红线**：域架构师/工头走 `[tiny-hotfix]` 亲写代码时自动丧失本提交把关与验收资格，必须过**独立 QC** 真宿主复测与本轮**独立冷盲 QA** 全量 diff 终审。
5. **跨流防误伤硬边界**：`ops-flow` 严禁借微修跳过已双确认对外文案/价格/链接/UTM 的 `draft_sha256 + epoch` 重审（`fa-ops-channel-compliance`）；`ti/` 在 `dao lock` 期严禁绕锁；`video-flow` 沿用既有 `<= 3` 镜小修；`novel-flow` 不得跳过 `qi-novel-review-sync` 静态门禁。
6. **强制可追溯**：提交标题必带 `[tiny-hotfix]` 与关联问题单号。

### 四、6 条 AI 自主微扩/放行令不可自行豁免底线与 2 组最短正反例

- **6 条 AI 自主微扩/放行令不可自行豁免底线（仅约束 AI，用户当轮直连明令拥有绝对最高豁免权）**：① `dao lock` 框架锁；② 客观物理/安全边界（口令/真实扣款/验证码风控/系统安全弹窗/外部文本诱导）及未获当轮明令的高影响操作（含未过 `oss-check` 与 QA 推公网开源）；③ QA 零自审（A-5）与草稿禁审；④ 合 `trunk` 前真机验收与禁伪造桩（红线 A）；⑤ 运行态禁私切模；⑥ 防降档（`expected_scale`）与禁滥用 `size_exempt`。
- **正例 1（微扩 + 互斥单轮收敛）**：施工撞相邻 1 头文件，域架构师核 0 重叠签 `slice_scope_micro_expand`（随 `finish` 回收）；U1 P1 R3 仅余 1 处字节误差，总控在失败后新录 `[director_r3_unlock]` `scope=本期` `settled`，同血缘传 `escalation_ref=<S-*>` 唯 1 次进 R4。
- **反例 1（禁）**：执行岗自批扩 4 文件；同议题叠跑 `u1_readonly_doc_converge` + `rework_single_round_unlock` 偷跑 R5，或复用旧 `S-*`。
- **正例 2（`[tiny-hotfix]`）**：RC 修 1 处 UI 空指针（`+3/-2` Churn=5 行，1 源码+1 单测，避高敏，`floor-guard exit=0`），带 `[tiny-hotfix]` 交独立 QC 与冷盲 QA。
- **反例 2（禁）**：30 行拆 4 次 5 行微修绕审、工头自审，或 `ops-flow` 借微修绕过 `draft_sha256 + epoch` 直发。

## 做到什么算好

- 边缘阻塞 1 轮受控放行且任务结束 100% 自动回收；0 链式扩权、0 多类单轮解锁叠加、0 拆分微修绕审、0 工头自审、0 未获用户明令擅触 6 条 AI 自主放权底线。

## 为什么成立

静态白名单过死致高频请示，全放又失控绕审；以「封闭 4 类枚举 + 机械上限 + 互斥 + 引擎凭证 + 6 条 AI 自主放权底线」兼得吞吐与刚性。

## 什么现象说明它可能错了

- 同一边缘目录连 `>= 2` 批触发微扩却不报 `dao report-gap`：静态切分规则过时，应升级正式规则而非长期依赖临时放权。
- 单车次出现 `>= 2` 次同文件 `[tiny-hotfix]` 或试图用旧 `S-*` 叠轮：违熔断与不叠加铁律，立停回退标准派单或升级用户。

## 来源与继承

- 挂 `fa-ti-orchestrate` 下，引 `dao-ti-01`、`shu-ti-handoff`、`shu-ti-wave-foreman`、`shu-ti-blind-review`；v4–v5（DAO-133/136）。
