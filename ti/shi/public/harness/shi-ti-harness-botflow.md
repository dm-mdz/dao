---
id: shi-ti-harness-botflow
layer: 势
mode: 固定
title: BotFlow 宿主适配包（L1）：S1-S8与三级权限
parent: [shi-ti-harness-default]
uses: [fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, shi-ti-base-common, qi-ti-dao-engine]
use_when: BotFlow（active_harness.orchestrator="botflow"）派活、三级协同、分身、冷却、热切
not_when: 非 BotFlow（orchestrator="none"）或单项目栈/门禁（L4）
problem_types: ["绕看板私派", "超7/误退常驻", "二级越权clean/清红线", "长日志灌顶层", "无额度误封", "轮询/漏保险丝", "教学块/漏回传", "返修误切"]
preconditions:
  - 已挂 shi-ti-harness-default，orchestrator="botflow"
  - 具备 BotFlow MCP 协同/记忆/交互工具
lifecycle: 在用
version: 6
derived_from: BotFlow 公开协议；v1–v5 见文末；v6（DAO-092）三级 403、广义二级与薄回传
---
# shi-ti-harness-botflow BotFlow 宿主适配包（L1）

## 原则

1. **零旁路与三级权责**：派审走看板（取消写码 `≤ 4`，并发/分身 `≤ 7` 见 S1）；三级与 403 见表三。
2. **保险丝与冷却**：承 L0 S2（`</dev/null`/硬超时/`20–30m`）；无额度记 `quota_cooldown` 禁永久封（S2/S4）。
3. **电报体与薄回传**：AI 间（`dm_bot`/派单/交卷/交接单）禁教学/纠错块与客套，用电报体英文（`key=val`/`file:line`）；对人（`dm_human`/终端）保持中文大白话与英文学习块；向一级薄回传 `≤ 20` 行（表三）。
4. **1M 热切与 3A 纯净**：按表二热切（质检 0 压缩、**同单返修禁切**保 `95%+` 缓存、AI 摘要禁截断）；3A 仅存拓扑/开关（`no_handoff`/`single_slot`/`device_pin`/`quota_cooldown`），禁存栈/门禁；零内部错码/私号/真岗单号/盘符。

## 执行清单

1. 看板派审、`spawn`/`retire` 扩缩（禁退常驻），大活设二级，核冷却与唤醒回传
2. AI 间电报体、向一级薄回传 `≤ 20` 行；无人值守/跨波挂 `20–30m` 保险丝
3. 落盘轮末热切（S3），自切/二级代切静默，仅熔断/`clean`/`clear_redlines`/换模醒一级
4. CUA/浏览器置前非最小化 60s 止损、批跑；嵌入页守 v1 与只读（S7/S8）

## AI 做不到的

权限弹窗、业务/架构拍板、框架解锁与远端推送，经 `botflow_request_user_interaction` 或原对话交用户。

## 做法

### 一、S1–S8 协议映射

| 插槽 | BotFlow 协议绑定 |
| :---: | --- |
| **S1 派活与回传** | `botflow_task_batch_create`/`create`/`submit`/`accept`/`reject`+`botflow_worker_spawn`/`retire`；禁 `invoke_subagent`/`swarm`。独立工作树+零重叠白名单+实名队列，**并发与活跃 `depth=1` 分身 `≤ 7`**（单机重构建 `≤ 2`；小修/交集/单真机/终审 `N=1`），`upstream_id` 串行。超常驻 `spawn`（零克隆、承权限/设备天花板，跳冷却遵 `device_pin`），收口 `retire` 归档（只读可醒），忙拒立报禁死等，**禁退常驻**（软重置+热切）。核 `woken_count>=1`，遇防乒乓限流改 `target_bot_id` 兜底；`dm_bot` 里程碑/收官/阻断调 `botflow_proj_set_stages`+`botflow_chat_send(conv_id=<dm_human>)` 发 1–3 句中文（单会话免） |
| **S2 防僵死** | `event_driven_wake=true`：承 L0 硬超时/60s 止损；无人值守/跨波挂单次 `20–30m` 保险丝（超时查假死报 `dm_human`，完工撤），禁 `< 3m` 轮询 |
| **S3 热切与换班** | `supports_defer_handoff=true`：落盘（主控 `STATE.md ≤ 2 KB`、一线交接单 `≤ 2 KB`，一线禁改 `STATE.md`）轮末 `botflow_chat_handoff_trigger(defer_after_turn=true)`（原身份不退 `roster.json`；`≤ 2` 文件单步免单直交 `≤ 20` 行）；静默/403 见表三 |
| **S4 记忆与冷却** | `role_slice_memory=true`：`botflow_chat_mem_get`/`set` 切片读写。无额度禁 `device_pin`（人类长锁），记 `quota_cooldown(until=<reset_ts>)`（实时接口或默认 30–60m），到期/恢复半开探活自愈+人工秒解 |
| **S5 审批** | `botflow_request_user_interaction`/`botflow_task_decision_create`，给 `A（推荐）/ B / C` |
| **S6 凭证** | `botflow_sec_vault_list`/`botflow_sec_request_credential`/`botflow_tool_term_write_secret`，禁明文入卡 |
| **S7 跨机桌面** | `botflow_bot_list_devices`/`switch_exec_device` 切设备；`botflow_cu_action`/`botflow_browser_cdp` 非最小化置前设超时；批量按 `shi-ti-base-common` 批跑 |
| **S8 治理页** | `dao serve --exit-on-stdin-eof`（`--no-auto-sidecar`）挂 `?mode=botflow&embed=1`、`bf:plugin:ready`/`bf:context:update`（v1）；只读 `/api/ti-overview`、`/api/queue-all`、`/api/health-check`、`/api/project-audit` 与 `target_flow` 审批（403 拦 `dao_write`/`dao_user_edit`） |

### 二、双层五岗交接契约

- **静态底盘（仅指针）**：项目地图（主仓/工作树/分支）、红线与架构决策指针、当期目标、`STATE.md`/白板路径。

| 岗位 | 交接必含 | 刻意排除 | 1M 经济热切时机 |
| --- | --- | --- | --- |
| **主控/总监** | 波次全局、在途单/阻塞、待拍板、已合入 SHA | 大段 diff、编译日志 | 收口 `≥ 25–30 万`；超大单 `≥ 35–40 万` 且余 `≥ 10` 步 |
| **设计/架构** | 白板共识、未决取舍、白名单与门禁 | 试错草稿、无关历史 | 跨独立模块或封版审前 |
| **开发/施工** | 独占工作树、白名单、已/待改、单测与失败点 | 无关切片、冗长日志 | 跨大单收口；**同单返修禁切** |
| **独立测试** | 待测指纹、实景清单、缺陷与边界三行披露 | 开发辩解、口头承诺 | 跨波收口；同波复测不切 |
| **冷盲质检** | 受审基线、详设正本、白名单指纹、测试实证 | **刻意隔离开发辩解** | **每次终审强制 0 压缩新会话** |

### 三、三级权限与薄回传

| 层级 | 启用 | 自主权与内核 HTTP 403 硬拦 |
| --- | --- | --- |
| **一级** `org_role=director` | 每项目 1 个不可删改顶层 | 同人类建删常驻、任二级、改配置及双模换班（`handoff`/`mode=clean`+`clear_redlines=true`，含代下属） |
| **二级** `org_role=foreman` | UI「二级管理」广义槽；大活按需任设计/波次/质检主理（小活 0；设计/测/审默认 A 类单会话） | 自主管同项目下属/分身（派审、`spawn`/`retire`、自切/代 `handoff`、定时/读记忆）不报一级；**403 锁三权**：① `mode=clean` 与 `clear_redlines=true`（禁 `handoff+clear_redlines` 绕过，需用经 `dm_bot` 请一级）、② 建删常驻/任二级、③ 改模型/配置与跨项目 |
| **三级** 执行/分身 | 执行岗/临时分身 | 单任务交付并静默自切 `handoff`，同受三权 403 拦 |

- **薄回传与静默升级**：A/B 类向一级汇报 `≤ 20` 行+路径锚点（禁灌长日志，不对 `botflow_chat_send` 硬截断）；自切/二级代 `handoff` 静默（2 次熔断、`3 次/h` 上限），**仅 2 次熔断、`clean`/`clear_redlines`、换模**（及 S1 阻断/里程碑/收官）经 `dm_bot` 醒一级。
- **边界**：仅 BotFlow；**不限人类 UI 手动 `clean`**；不改非 BotFlow 与自动红线换班。

## 做到什么算好

- 零旁路/超 7/误退常驻/越权 `clean` 或清红线/长日志灌顶层/误封配额/轮询/返修误切/教学块；1 轮接班，`oss-check` 0 发现。

## 为什么成立

将三级权限 403、薄回传、静默换班、并发/分身 `≤ 7`、电报体与冷却收归 L1，兼顾吞吐、自愈与防顶层膨胀。

## 什么现象说明它可能错了

- 空转/漏保险丝：违 S2；超 7/误退/封配额/漏回传/`woken_count=0`/教学块：违 S1/S4/原则 3；越权/频醒/灌顶层：违表三；问边界：补表二。

## 来源与继承

- `parent: [shi-ti-harness-default]`（L1，1 跳）；v1–v5（DAO-078/079/081/084/088）；v6（DAO-092）三级 403、广义二级与薄回传。