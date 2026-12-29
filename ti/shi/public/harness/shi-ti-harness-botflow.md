---
id: shi-ti-harness-botflow
layer: 势
mode: 固定
title: BotFlow 宿主适配包（L1）：S1-S8与三级权限
parent: [shi-ti-harness-default]
uses: [fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, shi-ti-base-common, qi-ti-dao-engine]
use_when: BotFlow（active_harness.orchestrator="botflow"）派活、三级协同、分身、冷却、边界换新
not_when: 非 BotFlow（orchestrator="none"）或单项目栈/门禁（L4）
problem_types: ["绕看板私派", "超限/误退常驻", "二级越权clean/清红线", "灌顶层/无额度误封", "轮询/叠定时/dm_bot不唤醒死等", "截断/fallback断头/0正文/首轮灌爆/返修误切"]
preconditions:
  - 已挂 shi-ti-harness-default，orchestrator="botflow"
  - 具备 BotFlow MCP 协同/记忆/交互工具
lifecycle: 在用
version: 22
derived_from: dao 0.2.1 BotFlow 平台包（v22 DAO-145）
---
# shi-ti-harness-botflow BotFlow 宿主适配包（L1）

## 原则

1. **调度与不越级**：甜点 `≤ 7`/冲刺 `≤ 9`（S1）；看板派审，禁越级直派 `parent_bot_id!=0` 三级（`quota=<N>`/4 黄灯/N 合 1 见 `shu-ti-tier-dispatch`）。
2. **事件与冷却**：承 L0/`<=15s`/60s、**100% 事件触发**；开工/迁机/重启跑 **P0槽位②** 核 10m 巡检（让位见 S2）；无额度 `quota_cooldown` 禁永封。
3. **双通道与禁串频道**：AI 间电报体英文（`key=val`/`file:line`）薄回 `≤ 20` 行；**下行原话禁改写**（`botflow_chat_redline_get`+`dao settled(全局)`）；对人大白话，**主控 `dm_bot` 醒后对人汇报必 `botflow_chat_send` 发 `dm_human`**，禁直吐 `dm_bot`。
4. **1M 换新与 3A**：表二换新（质检 0 压、**返修与 `compacts=0–2` `200K–300K` 禁切**保 `94.7%+`、首轮 `<80K–100K` 禁 `>160K`）；3A 仅存 `no_handoff`/`single_slot`/`device_pin`/`quota_cooldown`。

## 执行清单

1. 单通道派单（`<3000B` 禁双发）、双池 `spawn`/`retire`（禁退常驻）；`dm_bot` 醒后对人汇报必 `botflow_chat_send` 发 `dm_human`
2. 首派跑 **P0槽位②**（含原 2 行定时/自检）核 `10m` 巡检；幽灵日程 **P0b** 立溯源提单；薄回 `≤ 20` 行（N合1 `<10` 行）守 `wake=true`/`[no-wake]`
3. 轮末边界换新（`kernel_fallback`/0 正文先 `read_file`）；QA R1 `mode="clean", clear_redlines=false`；熔断/`clean`/换模醒一级
4. CUA/浏览器置前非最小化 60s 止损批跑；嵌入页守 v1 只读（S7/S8）

## AI 做不到的

权限弹窗、拍板、Mode B、解锁与远端推送经 `botflow_request_user_interaction` 或原对话交人。

## 做法

### 一、S1–S8 协议映射

| 插槽 | BotFlow 协议绑定 |
| :---: | --- |
| **S1 派活与唤醒** | `botflow_task_batch_create`/`create`/`submit`/`accept`/`reject`+`botflow_worker_spawn`/`retire`；禁 `invoke_subagent`/`swarm`。**单通道**：`task_create`/`batch_create` 自唤（`<3000B`/`≤60` 行，超长落 `.md` 防 4096 截断）禁双发；不自唤（4 类/`wake=false` 催办/跨队 `1s stat+wake=true`/下游 `ENOENT` 唤 `BLOCKED_HANDOFF`）调 `botflow_chat_send(target_bot_id=..., wake=true)` 核 `woken_count>=1`，终态 `[no-wake]`；**禁串频道**：主控 `dm_bot` 醒后对人汇报必 `botflow_chat_send` 发 `dm_human`（`botflow_proj_set_stages`） |
| **S2 防僵死** | `event_driven_wake=true`：承 L0/`<=15s`/60s、**100% 事件唤醒（0 轮询）**；首派跑 **P0槽位②**（禁 `schedule()`；挂 `10m` 巡检扫 `presence_state=ERROR`/`WAITING_USER`/失联单，清零 `botflow_task_schedule_delete`=0 Token；**幽灵日程 P0b**：删不掉或仍响日程立查源提单禁回 `[no-wake]`）；原生 `ERROR`/Stall Guard 上线让位；静默 `wake=true` 补唤 |
| **S3 边界换新** | `supports_defer_handoff=true`：落盘（主控 `STATE.md≤2KB`、一线 `≤2KB` 禁改 `STATE.md`）轮末 `botflow_chat_handoff_trigger(defer_after_turn=true)`（留 `roster.json`）；**QA R1** 一级调 `botflow_chat_handoff_trigger(target_bot_id=<qa>, mode="clean", clear_redlines=false)` 附 `clean_reset=DONE_BY_DIRECTOR`（R2 禁重 `clean`）；`kernel_fallback`/0 正文先 `read_file`（缺 `wake=true` 发 `ACK_NEED_SPEC`）禁盲猜；403 见表三 |
| **S4 记忆冷却** | `role_slice_memory=true`：`botflow_chat_mem_get`/`set`+`botflow_chat_redline_get`（`[...已截断]` 读全）。无额度禁 `device_pin`，记 `quota_cooldown(until=<reset_ts>)`（实时/30–60m），到期半开探活+人工秒解 |
| **S5 审批直通** | `botflow_request_user_interaction`/`botflow_task_decision_create` 给 `A/B/C`（`shu-ti-blind-review`）；顶层只读 QA（`parent_bot_id==0`）检出 P0/`REPORT_MISREPRESENTATION`/`weak_alerts>0` 直呈（1 条+`delivery_status`；缺标 `DELIVERY_UNCONFIRMED` 升 1 次，超时 `SUPPRESSION_SUSPECTED`，常规禁直通，`shu-ti-director-audit`） |
| **S6 凭证** | `botflow_sec_vault_list`/`botflow_sec_request_credential`/`botflow_tool_term_write_secret`，禁明文入卡 |
| **S7 跨机桌面** | `botflow_bot_list_devices`/`switch_exec_device`；`botflow_cu_action`/`botflow_browser_cdp` 置前非最小化设超时；批跑见 `shi-ti-base-common` |
| **S8 治理与裁判** | `dao serve --exit-on-stdin-eof`（`--no-auto-sidecar`）挂 `?mode=botflow&embed=1`、`bf:plugin:ready`/`bf:context:update`（v1）；只读 `/api/ti-overview`、`/api/queue-all`、`/api/health-check`、`/api/project-audit` 与 `target_flow`（403 拦 `dao_write`/`dao_user_edit`）；语义判定守 `fa-ti-revise`（仅验 `[SPRINT_AUTH=GRANTED]` 等标记，预留纯通用 `BOTFLOW_EVAL_URL` `POST /api/v1/ai/eval` `{prompt,input,schema,timeout_ms}`，0 dao 私有字段，`BF-868`） |

- **S1 补充**：`botflow_bot_create` 建常驻必传有效 `plush_look.ts` 绒感 `avatar_json`（例 `{"kind":"plush","plush":{"shape":"soft_triangle","color":"#4D8DFF","eyes":"sparkle","accessories":["vest"]}}`；`shape`: `cloud|round|drop|squircle|hexagon|hexagon_pointy|diamond|soft_triangle|flower6`；`color`: `#RRGGBB`；`eyes`: `sparkle|smile`；`eyewear`: `round|square|null`；`accessories`: `cap|beanie|beret|beret_small|scarf|bowtie|hoodie|vest`；`accessoryColors`: `{acc:"#RRGGBB"}`；禁 `soft_cube`/`badge`）并读回；双池 `≤7`/冲 `≤9`/重编 `≤2`，常驻 QA Clean 优先、忙 `spawn` 完 `retire`，`upstream_id` 串行，常驻禁退、连 `≥2` 晋升。

#### P0 槽位②：主控开工兜底巡检（全仓唯一正本）

```text
[P0 槽位 · 主控开工兜底巡检] 触发 IF: 播报①开工/迁机/重启首派活跃单
- 输入前提: 有 >=1 条活跃单，且原生 Stall Guard 未上线
- 必做动作: ① 查 botflow_task_schedule_list；② 为 0 立调 botflow_task_schedule_upsert 建唯一 10m 巡检；③ 重启补唤醒
- 硬禁红线: 禁跳建表/叠定时/<3m 轮询/盲唤 IDLE；幽灵日程按 P0b 立查源提单止血禁容忍
- 交付回执: 日程 ID + 补唤醒结果；活跃单清零即 schedule_delete 归 0
- 豁免边界: 仅纯问答/无活跃单，或原生 0-Token Stall Guard 已上线
```

- **正反例**：正 = `schedule_list` 为 0 建 `10m` `schedule_upsert`、幽灵日程查源提单、对人汇报发 `dm_human`、`task_create` 不双发、`dm_bot` `wake=true` 核 `woken_count>=1`、`[no-wake] ACK`；反 = 容忍幽灵日程/人话直吐 `dm_bot`/跳建表/`<3m` 轮询/双发/不唤 `IDLE`。

### 二、五岗交接契约（指针，首轮 `<80K–100K`）

| 岗位 | 必含 | 排除 | 1M 边界换新（`compacts=0–2` 在途 `200K–300K` 禁切） |
| --- | --- | --- | --- |
| **主控** | 全局/阻塞/拍板/SHA | 大 diff/日志 | 收口转新模块 `≥ 40–45 万`；超长 `≥ 50–60 万` 且余 `≥ 10` 步 |
| **设计** | 白板/取舍/白名单/门禁 | 试错草稿 | 跨模块收口 `≥ 40–45 万` 或封版审前 |
| **开发** | 工作树/白名单/进度/败点 | 无关/长日志 | 收口转新大单 `≥ 40–45 万`；**返修/在途禁切** |
| **测试** | 指纹/实景单/缺陷/三行披露 | 开发辩解 | 跨批收口；同批复测不切 |
| **质检** | 1号槽 `boss_context_and_intent`(<=30L,0辩解)+只读原件/基线/详设/测试实证 | **开发辩解** | **R1 常驻 QA `mode="clean",clear_redlines=false`；R2 禁重清；忙才弹性** |

### 三、三级权限与薄回传

| 层级 | 启用 | 自主权与内核 HTTP 403 硬拦 |
| --- | --- | --- |
| **一级** `org_role=director` | 每项目 1 顶层 | 建删常驻、任二级、改配及换班（`handoff`/`mode=clean`+`clear_redlines=true`）；**禁越级派催 `parent_bot_id!=0` 三级**（仅 4 黄灯：P0a/b 止损、二级故障暂收尾、403 控制面 0 业务、巡检醒二级） |
| **二级** `org_role=foreman` | 域架构/主创（想+做；小 0；测审独立） | 按 `quota=<N>` 派本域（N 合 1 `<10` 行；`spawn`/`retire`、自/代 `handoff`、定时/记忆）；**403 锁三权**：① `mode=clean`/`clear_redlines=true`（禁 `handoff+clear_redlines` 绕过或 `botflow_worker_spawn` 替 Clean，必 `dm_bot(wake=true)` 报一级；满载扩容免）、② 建删常驻/任二级、③ 改模/配与跨项目 |
| **三级** 执行/分身 | 执行岗/分身 | 单任务交付并静默自切 `handoff`，同受三权 403 拦 |

- **薄回传**：向一级 `≤ 20` 行；`handoff` 静默（2 次熔断、`3 次/h`），仅熔断/`clean`/`clear_redlines`/换模与阻断/收官 `dm_bot` 醒一级；不限 UI `clean`。
- **403/不越级**：正 = Clean 附 `clean_reset=DONE_BY_DIRECTOR`、403 `dm_bot(wake=true)` 报一级；反 = 二级 `botflow_worker_spawn` 替 Clean 或直派 `parent_bot_id!=0` 三级。

## 做到什么算好

- 0 旁路/越权/幽灵日程容忍/串频道/200K 误切/蓝云；1 轮接班，`oss-check` 0 发现。

## 为什么成立

收归不越级、403、止乒乓、P0槽位②、双池 Clean 与 `≥ 40–45 万` 换新。

## 什么现象说明它可能错了

- `dm_bot` 不唤醒进 `IDLE` 致 0 回调、死等/空转/乱调 `schedule`：违 S1/S2；200K 误切/`> 160K`/`kernel_fallback` 盲猜：违 S3/表二；超限/越权/灌顶层：违 S1/表三。

## 来源与继承

- `parent: [shi-ti-harness-default]`（L1，1 跳）；v1–v21（DAO-078–144）。
