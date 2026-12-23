---
id: shi-ti-harness-botflow
layer: 势
mode: 固定
title: BotFlow 宿主适配包（L1）：S1-S8与三级权限
parent: [shi-ti-harness-default]
uses: [fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, shi-ti-base-common, qi-ti-dao-engine]
use_when: BotFlow（active_harness.orchestrator="botflow"）派活、三级协同、分身、冷却、热切
not_when: 非 BotFlow（orchestrator="none"）或单项目栈/门禁（L4）
problem_types: ["绕看板私派", "超限/误退常驻", "二级越权clean/清红线", "灌顶层/无额度误封", "轮询/叠定时/dm_bot裸回死等", "截断/fallback断头/0正文/首轮灌爆/返修误切"]
preconditions:
  - 已挂 shi-ti-harness-default，orchestrator="botflow"
  - 具备 BotFlow MCP 协同/记忆/交互工具
lifecycle: 在用
version: 15
derived_from: BotFlow 公开协议；v1–v14（DAO-078–117/120）；v15（DAO-123）补两级不越级与同回合N合1
---
# shi-ti-harness-botflow BotFlow 宿主适配包（L1）

## 原则

1. **调度归 `dao` 与两级不越级**：甜点归 `dao`（常态 `≤ 7`/冲刺 `≤ 9`，S1）；看板派审，禁越级直派 `parent_bot_id!=0` 三级（`quota=<N>`/4 黄灯/N 合 1 见 `shu-ti-tier-dispatch` 与表三）。
2. **事件优先、巡检与冷却**：承 L0 超时/`<=15s`/60s 止损；**100% 事件触发**，定时/自检/内核让位守 S2；无额度 `quota_cooldown` 禁永封。
3. **双通道**：AI 间电报体英文（`key=val`/`file:line`），薄回 `≤ 20` 行；**下行原话红线禁改写截断**（`botflow_chat_redline_get`+`dao settled(全局)`）；对人大白话。
4. **1M 热切与 3A**：表二热切（质检 0 压、**返修与 `compacts=0–2` `200K–300K` 禁切**保 `94.7%+`、首轮 `<80K–100K` 禁 `>160K`）；3A 仅存 `no_handoff`/`single_slot`/`device_pin`/`quota_cooldown`，禁存栈/门禁/私词/私号/盘符。

## 执行清单

1. 双动作派单、双池 `spawn`/`retire`（禁退常驻），大活按域任二级
2. 薄回 `≤ 20` 行（二级 N 合 1 `<10` 行）；100% 事件唤醒，守 S1 `wake=true`/`[no-wake]` 与 S2 2 行定时/自检
3. 落盘轮末热切（遇 `kernel_fallback`/0 正文先 `read_file`）；常驻 QA R1 传 `mode="clean", clear_redlines=false`；仅熔断/`clean`/`clear_redlines`/换模醒一级
4. CUA/浏览器置前非最小化 60s 止损批跑；嵌入页守 v1 只读（S7/S8）

## AI 做不到的

权限弹窗、业务/架构拍板、开 Mode B 冲刺、解锁与远端推送，经 `botflow_request_user_interaction` 或原对话交用户。

## 做法

### 一、S1–S8 协议映射

| 插槽 | BotFlow 协议绑定 |
| :---: | --- |
| **S1 派活与唤醒** | `botflow_task_batch_create`/`create`/`submit`/`accept`/`reject`+`botflow_worker_spawn`/`retire`；禁 `invoke_subagent`/`swarm`。**双动作与双向防裸回**：`task_create` 配 `botflow_chat_send(target_bot_id=..., wake=true)` 发 `≤60` 行指针核 `woken_count>=1`；`IF` 下属 4 类节点回报 OR 上游在默认 `wake=false` `dm_bot` 派活/打回/催办必 `wake=true` 禁裸回，`IF` 纯终态 ACK 必 `[no-wake]` 止乒乓（`dm_human` 免）。**建 Bot 形象**：`IF` 调 `botflow_bot_create` 新建常驻 Bot，禁空 `avatar_json`/`avatar_preset` 交默认蓝云，必配契合岗位气质的绒感 `avatar_json`（区分造型/主色/眼镜/配饰且防同项目撞衫；`spawn` 豁免）。双池守 `fa-ti-orchestrate`（`depth=1` `≤7`/冲刺 `≤9`/重构建 `≤2`；终审首选常驻 QA Clean，忙才 `spawn` 完即 `retire`），`upstream_id` 串行；常驻禁退、`spawn` 遵 `device_pin`、连 `≥2` 批或同周期 `≥2` 次提晋升；忙拒立报、限流改 `target_bot_id`；里程碑/阻断调 `botflow_proj_set_stages`+`dm_human` 报 1–3 句中文 |
| **S2 防僵死** | `event_driven_wake=true`：承 L0 超时/`<=15s` 探针/60s 止损；常规唤醒 **100% 事件触发（0 轮询）**，定时守下表；**开工/迁机自检**：`IF` 播报①/迁机/重启首派活跃单，主控必查 `botflow_task_schedule_list` 为 0 立补 `10m` 巡检并**扫在途未结单补唤醒**；漏唤醒巡检恢复并提内核缺陷；**内核让位**：宿主宣告原生 0-Token `ERROR`/Stall Guard 启用即 `botflow_task_schedule_delete` 让位（未上线前独立不阻塞）；静默先核 `wake=true` 再巡检补唤 |
| **S3 热切防残缺** | `supports_defer_handoff=true`：落盘（主控 `STATE.md≤2KB`、一线交接单 `≤2KB` 禁改 `STATE.md`）轮末 `botflow_chat_handoff_trigger(defer_after_turn=true)`（留 `roster.json`）；**常驻 QA 新单/批 R1** 一级派前**主动前置调** `botflow_chat_handoff_trigger(target_bot_id=<qa>, mode="clean", clear_redlines=false)` 附 `clean_reset=DONE_BY_DIRECTOR`（R2 续聊禁二次 `clean`）；遇 `kernel_fallback`/0 正文先 `read_file` 交接单/`STATE.md`/白板（缺指针 `wake=true` 发 `ACK_NEED_SPEC`）禁盲猜；403 见表三 |
| **S4 记忆冷却** | `role_slice_memory=true`：`botflow_chat_mem_get`/`set`+`botflow_chat_redline_get`（`[...已截断]` 读全）。无额度禁 `device_pin`，记 `quota_cooldown(until=<reset_ts>)`（实时/30–60m），到期半开探活+人工秒解 |
| **S5 审批** | `botflow_request_user_interaction`/`botflow_task_decision_create`，给 `A（推荐）/ B / C` |
| **S6 凭证** | `botflow_sec_vault_list`/`botflow_sec_request_credential`/`botflow_tool_term_write_secret`，禁明文入卡 |
| **S7 跨机桌面** | `botflow_bot_list_devices`/`switch_exec_device`；`botflow_cu_action`/`botflow_browser_cdp` 置前非最小化设超时；批跑见 `shi-ti-base-common` |
| **S8 治理页** | `dao serve --exit-on-stdin-eof`（`--no-auto-sidecar`）挂 `?mode=botflow&embed=1`、`bf:plugin:ready`/`bf:context:update`（v1）；只读 `/api/ti-overview`、`/api/queue-all`、`/api/health-check`、`/api/project-audit` 与 `target_flow` 审批（403 拦 `dao_write`/`dao_user_edit`） |

| 定时工具类别 | 硬规则（S2 唯一对照） |
| --- | --- |
| **绝对禁止** | 宿主内置 `schedule()`、逐任务叠定时、`<3m` 轮询，或巡检盲唤正常 `IDLE` Bot |
| **有活必挂·无活即撤** | 仅主控挂原生唯一 `10m` 巡检 `botflow_task_schedule_upsert`（仅扫 `presence_state=ERROR`/`WAITING_USER`/失联单；全清即 `botflow_task_schedule_delete`=0 Token） |

- **`dm_bot` 唤醒正反例**（`dm_human`/终态 ACK 免）：正 = `botflow_chat_send(..., wake=true)` 核 `woken_count>=1`、终态 `[no-wake] ACK`；反（禁）= 裸回 `已完成` 进 `IDLE` 死等。

### 二、五岗交接契约（指针，首轮 `<80K–100K`）

| 岗位 | 必含 | 排除 | 1M 热切（`compacts=0–2` 在途 `200K–300K` 禁切） |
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
| **二级** `org_role=foreman` | 领域架构师/主创槽（想+做；小活 0；测审独立） | 按 `quota=<N>` 同回合批派本域下属（禁纯 ACK 废话回合、N 合 1 `<10` 行汇报；`spawn`/`retire`、自/代 `handoff`、定时/读记忆）；**403 锁三权**：① `mode=clean`/`clear_redlines=true`（禁 `handoff+clear_redlines` 绕过、遇 403 禁静默 `botflow_worker_spawn` 替 Clean，必 `dm_bot(wake=true)` 报一级；全常驻 QA 满载且一级明批扩容免）、② 建删常驻/任二级、③ 改模/配与跨项目 |
| **三级** 执行/分身 | 执行岗/分身 | 单任务交付并静默自切 `handoff`，同受三权 403 拦 |

- **薄回传与静默**：向一级 `≤ 20` 行；自/代 `handoff` 静默（2 次熔断、`3 次/h`），**仅 2 次熔断、`clean`/`clear_redlines`、换模**与 S1 阻断/里程碑/收官 `dm_bot` 醒一级；不限 UI `clean`。
- **403/Clean/不越级正反例**：正 = 一级派 QA R1 前 Clean 附 `clean_reset=DONE_BY_DIRECTOR`、巡检见三级停转仅醒二级、二级遇 403 `dm_bot(wake=true)` 报一级；反（禁）= 二级吃 403 静默 `botflow_worker_spawn` 替 Clean，或一级越级直派/催办 `parent_bot_id!=0` 三级。

## 做到什么算好

- 零旁路/超限/误退常驻/越权/灌顶层/误封配额/乱定时/死等/200K 误切/光板蓝云/客套；1 轮接班，`oss-check` 0 发现。

## 为什么成立

收归两级不越级、403、双向止乒乓、2 行定时/让位、双池 Clean 与 `≥ 40–45 万` 热切，兼顾吞吐、自愈与省 Token。

## 什么现象说明它可能错了

- `dm_bot` 裸回变 `IDLE` 致 0 回调、死等/空转/乱调 `schedule`：违 S1/S2；200K 误切/`> 160K`/`kernel_fallback` 盲猜：违 S3/表二；超限/越权/灌顶层：违 S1/表三。

## 来源与继承

- `parent: [shi-ti-harness-default]`（L1，1 跳）；v1–v15（DAO-078–117/120/123），补 `avatar_json`、QA 1 号槽与两级不越级。
