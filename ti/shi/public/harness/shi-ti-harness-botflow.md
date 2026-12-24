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
version: 17
derived_from: dao 0.2.1 BotFlow 平台包（v4–v5 DAO-123/128；v6 DAO-130 零黑话与 S1 行宽<=900B）
---
# shi-ti-harness-botflow BotFlow 宿主适配包（L1）

## 原则

1. **调度归 `dao` 与两级不越级**：甜点归 `dao`（常态 `≤ 7`/冲刺 `≤ 9`，S1）；看板派审，禁越级直派 `parent_bot_id!=0` 三级（`quota=<N>`/4 黄灯/N 合 1 见 `shu-ti-tier-dispatch` 与表三）。
2. **事件优先、开工巡检与冷却**：承 L0/`<=15s`/60s 止损、**100% 事件触发**；开工/迁机/重启先跑 **P0槽位②** 核 10m 巡检补唤醒（让位见 S2）；无额度 `quota_cooldown` 禁永封。
3. **双通道**：AI 间电报体英文（`key=val`/`file:line`），薄回 `≤ 20` 行；**下行原话红线禁改写截断**（`botflow_chat_redline_get`+`dao settled(全局)`）；对人大白话。
4. **1M 边界换新与 3A**：表二边界换新（质检 0 压、**返修与 `compacts=0–2` `200K–300K` 禁切**保 `94.7%+`、首轮 `<80K–100K` 禁 `>160K`）；3A 仅存 `no_handoff`/`single_slot`/`device_pin`/`quota_cooldown`，禁存栈/门禁/私词/私号/盘符。

## 执行清单

1. 双动作派单、双池 `spawn`/`retire`（禁退常驻），大型按域任二级
2. 开工/迁机/重启首派先跑 **P0槽位②**（含原 2 行定时/自检）核 `10m` 巡检补唤醒；薄回 `≤ 20` 行（N合1 `<10` 行），守 S1 `wake=true`/`[no-wake]`
3. 落盘轮末边界换新（遇 `kernel_fallback`/0 正文先 `read_file`）；常驻 QA R1 传 `mode="clean", clear_redlines=false`；熔断/`clean`/`clear_redlines`/换模醒一级
4. CUA/浏览器置前非最小化 60s 止损批跑；嵌入页守 v1 只读（S7/S8）

## AI 做不到的

权限弹窗、业务/架构拍板、开 Mode B 冲刺、解锁与远端推送，经 `botflow_request_user_interaction` 或原对话交用户。

## 做法

### 一、S1–S8 协议映射

| 插槽 | BotFlow 协议绑定 |
| :---: | --- |
| **S1 派活与唤醒** | `botflow_task_batch_create`/`create`/`submit`/`accept`/`reject`+`botflow_worker_spawn`/`retire`；禁 `invoke_subagent`/`swarm`。**双动作与双向显式唤醒**：`task_create` 配 `botflow_chat_send(target_bot_id=..., wake=true)` 发 `≤60` 行指针核 `woken_count>=1`；下属 4 类回报及默认 `wake=false` `dm_bot` 派活/打回/催办必 `wake=true` 禁不唤醒，纯终态 ACK 加 `[no-wake]` 防反复唤醒（`dm_human` 免）；里程碑/阻断调 `botflow_proj_set_stages`+`dm_human` 报 1–3 句中文（形象与双池见表下） |
| **S2 防僵死** | `event_driven_wake=true`：承 L0/`<=15s`/60s 止损、**100% 事件唤醒（0 轮询）**；开工/迁机/重启巡检执行下方 **P0槽位②**（禁 `schedule()`；仅主控挂 `10m` 巡检扫 `presence_state=ERROR`/`WAITING_USER`/失联单，全清即 `botflow_task_schedule_delete`=0 Token）；漏唤恢复提缺陷；原生 `ERROR`/Stall Guard 上线即让位；静默先核 `wake=true` 再补唤 |
| **S3 边界换新防残缺** | `supports_defer_handoff=true`：落盘（主控 `STATE.md≤2KB`、一线 `≤2KB` 禁改 `STATE.md`）轮末 `botflow_chat_handoff_trigger(defer_after_turn=true)`（留 `roster.json`）；**QA R1** 一级前置调 `botflow_chat_handoff_trigger(target_bot_id=<qa>, mode="clean", clear_redlines=false)` 附 `clean_reset=DONE_BY_DIRECTOR`（R2 禁二次 `clean`）；遇 `kernel_fallback`/0 正文先 `read_file`（缺指针 `wake=true` 发 `ACK_NEED_SPEC`）禁盲猜；403 见表三 |
| **S4 记忆冷却** | `role_slice_memory=true`：`botflow_chat_mem_get`/`set`+`botflow_chat_redline_get`（`[...已截断]` 读全）。无额度禁 `device_pin`，记 `quota_cooldown(until=<reset_ts>)`（实时/30–60m），到期半开探活+人工秒解 |
| **S5 审批** | `botflow_request_user_interaction`/`botflow_task_decision_create`，给 `A（推荐）/ B / C` |
| **S6 凭证** | `botflow_sec_vault_list`/`botflow_sec_request_credential`/`botflow_tool_term_write_secret`，禁明文入卡 |
| **S7 跨机桌面** | `botflow_bot_list_devices`/`switch_exec_device`；`botflow_cu_action`/`botflow_browser_cdp` 置前非最小化设超时；批跑见 `shi-ti-base-common` |
| **S8 治理页** | `dao serve --exit-on-stdin-eof`（`--no-auto-sidecar`）挂 `?mode=botflow&embed=1`、`bf:plugin:ready`/`bf:context:update`（v1）；只读 `/api/ti-overview`、`/api/queue-all`、`/api/health-check`、`/api/project-audit` 与 `target_flow` 审批（403 拦 `dao_write`/`dao_user_edit`） |

- **S1 补充（形象与双池）**：`botflow_bot_create` 建常驻 Bot 禁空 `avatar_json`/`avatar_preset`，须配契合岗位气质的绒感 `avatar_json`（造型/主色/眼镜/配饰不撞衫，`spawn` 免）；双池守 `fa-ti-orchestrate`（`depth=1` `≤7`/冲刺 `≤9`/重构建 `≤2`，终审首选常驻 QA Clean，忙才 `spawn` 完即 `retire`），`upstream_id` 串行，常驻禁退、`spawn` 遵 `device_pin`、连 `≥2` 车次或同周期 `≥2` 次提晋升，忙拒立报、限流改 `target_bot_id`。

#### P0 槽位②：主控开工兜底巡检（全仓唯一正本）

```text
[P0 槽位 · 主控开工兜底巡检] 触发 IF: 播报①开工/迁机/重启首派活跃单
- 输入前提: 有 >=1 条活跃单，且原生 Stall Guard 未上线
- 必做动作: ① 查 botflow_task_schedule_list；② 为 0 立调 botflow_task_schedule_upsert 建唯一 10m 巡检；③ 重启补唤醒
- 硬禁红线: 禁借省 Token 跳建表、禁叠定时/<3m 轮询、禁盲唤 IDLE
- 交付回执: 日程 ID + 补唤醒结果；活跃单清零即 schedule_delete 归 0
- 豁免边界: 仅纯问答/无活跃单，或原生 0-Token Stall Guard 已上线
```

- **巡检与 `dm_bot` 正反例**（`dm_human`/终态 ACK 免）：正 = 播报①查 `botflow_task_schedule_list` 为 0 即 `botflow_task_schedule_upsert` 建 `10m` 巡检并 `botflow_chat_send(..., wake=true)` 核 `woken_count>=1`，终态 `[no-wake] ACK`；反（禁）= 跳建表、用 `schedule()`/`<3m` 轮询或不唤醒回`已完成`进 `IDLE`。

### 二、五岗交接契约（指针，首轮 `<80K–100K`）

| 岗位 | 必含 | 排除 | 1M 边界换新（`compacts=0–2` 在途 `200K–300K` 禁切） |
| --- | --- | --- | --- |
| **主控** | 全局/阻塞/拍板/SHA | 大 diff/日志 | 收口转新模块 `≥ 40–45 万`；超长 `≥ 50–60 万` 且余 `≥ 10` 步 |
| **设计** | 白板/取舍/白名单/门禁 | 试错草稿 | 跨模块收口 `≥ 40–45 万` 或封版审前 |
| **开发** | 工作树/白名单/进度/败点 | 无关/长日志 | 收口转新大单 `≥ 40–45 万`；**返修/在途禁切** |
| **测试** | 指纹/实景单/缺陷/三行披露 | 开发辩解 | 跨批收口；同批复测不切 |
| **质检** | 1号槽 `boss_context_and_intent`(<=30L,0辩解,`shu-ti-handoff`)/基线/详设/指纹/测试实证 | **开发辩解** | **新单/批 R1 常驻 QA `mode="clean", clear_redlines=false`；R2 禁二次 `clean`；忙才弹性** |

### 三、三级权限与薄回传

| 层级 | 启用 | 自主权与内核 HTTP 403 硬拦 |
| --- | --- | --- |
| **一级** `org_role=director` | 每项目 1 顶层（观测/调度/终审/拍板） | 建删常驻、任二级、改配置及双模换班（`handoff`/`mode=clean`+`clear_redlines=true`，含代下属）；**禁越级直派/催办 `parent_bot_id!=0` 三级**（仅 4 黄灯：P0a/b 止损、二级故障须先恢复/换班二级仍不可用才暂收尾在途并回交、403 仅控制面 0 业务、只读巡检仅醒二级；工具软提示走二级） |
| **二级** `org_role=foreman` | 领域架构师/主创槽（想+做；小型任务 0；测审独立） | 按 `quota=<N>` 同回合一次派发本域下属（禁纯 ACK 回合、N 合 1 `<10` 行；`spawn`/`retire`、自/代 `handoff`、定时/读记忆）；**403 锁三权**：① `mode=clean`/`clear_redlines=true`（禁 `handoff+clear_redlines` 绕过、遇 403 禁静默 `botflow_worker_spawn` 替 Clean，必 `dm_bot(wake=true)` 报一级；全常驻 QA 满载且一级明批扩容免）、② 建删常驻/任二级、③ 改模/配与跨项目 |
| **三级** 执行/分身 | 执行岗/分身 | 单任务交付并静默自切 `handoff`，同受三权 403 拦 |

- **薄回传与静默**：向一级 `≤ 20` 行；自/代 `handoff` 静默（2 次熔断、`3 次/h`），**仅 2 次熔断、`clean`/`clear_redlines`、换模**与 S1 阻断/里程碑/收官 `dm_bot` 醒一级；不限 UI `clean`。
- **403/Clean/不越级正反例**：正 = 一级前置 Clean 附 `clean_reset=DONE_BY_DIRECTOR`、巡检仅醒二级、遇 403 `dm_bot(wake=true)` 报一级；反（禁）= 二级吃 403 `botflow_worker_spawn` 替 Clean 或一级越级直派 `parent_bot_id!=0` 三级。

## 做到什么算好

- 0 旁路/超限/误退常驻/越权/灌顶层/误封/漏巡检/死等/200K 误切/蓝云；1 轮接班，`oss-check` 0 发现。

## 为什么成立

收归不越级、403、防反复唤醒、P0槽位②、双池 Clean 与 `≥ 40–45 万` 边界换新。

## 什么现象说明它可能错了

- `dm_bot` 不唤醒进 `IDLE` 致 0 回调、死等/空转/乱调 `schedule`：违 S1/S2；200K 误切/`> 160K`/`kernel_fallback` 盲猜：违 S3/表二；超限/越权/灌顶层：违 S1/表三。

## 来源与继承

- `parent: [shi-ti-harness-default]`（L1，1 跳）；v1–v16（DAO-078–117/120/123/128），补 `avatar_json`、QA 1 号槽与 P0 槽位②。
