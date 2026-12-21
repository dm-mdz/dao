---
id: shi-ti-harness-botflow
layer: 势
mode: 固定
title: BotFlow 宿主适配包（L1）：S1-S8与三级权限
parent: [shi-ti-harness-default]
uses: [fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, shi-ti-base-common, qi-ti-dao-engine]
use_when: BotFlow（active_harness.orchestrator="botflow"）派活、三级协同、分身、冷却、热切
not_when: 非 BotFlow（orchestrator="none"）或单项目栈/门禁（L4）
problem_types: ["绕看板私派", "超限/误退常驻", "二级越权clean/清红线", "灌顶层/无额度误封", "轮询/漏保险丝/双向死等", "截断/fallback断头/0正文/首轮灌爆/返修误切"]
preconditions:
  - 已挂 shi-ti-harness-default，orchestrator="botflow"
  - 具备 BotFlow MCP 协同/记忆/交互工具
lifecycle: 在用
version: 9
derived_from: BotFlow 公开协议；v1–v8（DAO-078–099）；v9（DAO-102）清理个人习惯词保开源中性
---
# shi-ti-harness-botflow BotFlow 宿主适配包（L1）

## 原则

1. **调度归 `dao` 与三级权责**：并发甜点归 `dao`（常态 `≤ 7`/明批冲刺 `≤ 9` 回落，见 S1）；派审走看板，三级/403 见表三。
2. **保险丝与冷却**：承 L0 S2（`</dev/null`/硬超时/禁 `< 3m` 轮询）；跨 Bot 派活挂单次 `10–15m` 保险丝（重构建 `20–30m`，0 健康额外 Token）；无额度记 `quota_cooldown` 禁永封。
3. **非对称双通道**：AI 间电报体英文（`key=val`/`file:line`，禁客套），薄回传 `≤ 20` 行；**下行老板原话与红线禁改写截断**（`botflow_chat_redline_get`+`dao settled(全局)`）；对人中文大白话。
4. **1M 热切与 3A 纯净**：按表二热切（质检 0 压缩、**同单返修与 `compacts=0–2` 在途 `200K–300K` 禁切**保 `94.7%+` 缓存、首轮 `<80K–100K` 禁 `>160K`）；3A 仅存拓扑/开关（`no_handoff`/`single_slot`/`device_pin`/`quota_cooldown`），禁存栈/门禁/私词/私号/盘符。

## 执行清单

1. 双动作派单、双池 `spawn`/`retire`（禁退常驻），大活按域任二级
2. 薄回传 `≤ 20` 行；挂单次保险丝，遇阻/补发必 `wake=true`
3. 落盘轮末热切（遇 `kernel_fallback`/0 正文先 `read_file`）；常驻 QA R1 传 `mode="clean", clear_redlines=false`；仅熔断/`clean`/`clear_redlines`/换模醒一级
4. CUA/浏览器置前非最小化 60s 止损批跑；嵌入页守 v1 只读（S7/S8）

## AI 做不到的

权限弹窗、业务/架构拍板、开 Mode B 冲刺、解锁与远端推送，经 `botflow_request_user_interaction` 或原对话交用户。

## 做法

### 一、S1–S8 协议映射

| 插槽 | BotFlow 协议绑定 |
| :---: | --- |
| **S1 派活与唤醒** | `botflow_task_batch_create`/`create`/`submit`/`accept`/`reject`+`botflow_worker_spawn`/`retire`；禁 `invoke_subagent`/`swarm`。**双动作**：`task_create` 无 `description`，配 `botflow_chat_send(target_bot_id=..., wake=true)` 发 `≤ 60` 行指针简报核 `woken_count>=1`。**强唤醒**：缺参/0 正文/阻塞禁静默，必调 `botflow_chat_send(target_bot_id=<upstream>, wake=true)` 核 `woken_count>=1`；补发/解阻必 `wake=true`。常态/活跃 `depth=1` 分身 `≤ 7`、冲刺 `≤ 9` 回落（重构建 `≤ 2`；同波终审 `N=1`，冷盲首选常驻 QA Clean[S3]，忙且零交集纵线/绿基线才 `spawn` 审完 `retire`），`upstream_id` 串行。复用闲置常驻，超常驻 `spawn`（按复杂度/风险/配额动态定档禁硬编码经济档、跳冷却遵 `device_pin`）、收口 `retire`（**禁退常驻**）；同职能连 `≥ 2` 波/同周期跨 `≥ 2` 次拉起由二级经 `dm_bot` 提议一级/用户晋升常驻（单波兄弟峰值豁免）；忙拒立报；限流改 `target_bot_id`；里程碑/收官/阻断调 `botflow_proj_set_stages`+`botflow_chat_send(conv_id=<dm_human>)` 发 1–3 句中文 |
| **S2 防僵死** | `event_driven_wake=true`：承 L0 硬超时/60s 止损与四步阶梯；**跨 Bot 挂单次 `10–15m` `TimerCondition="any"` 保险丝**（重构建/跨波 `20–30m`，0 额外 Token；到期核增量→`wake=true`→冷却/换槽→`≥ 2` 次报 `dm_human`，完工撤），禁 `< 3m` 轮询 |
| **S3 热切防残缺** | `supports_defer_handoff=true`：落盘留径（主控 `STATE.md ≤ 2 KB`、一线交接单 `≤ 2 KB` 禁改 `STATE.md`）轮末 `botflow_chat_handoff_trigger(defer_after_turn=true)`（不退 `roster.json`）；**常驻 QA 新单/波 R1** 一级调 `botflow_chat_handoff_trigger(target_bot_id=<qa>, mode="clean", clear_redlines=false)`（**必显式 `clear_redlines=false`**防清红线；**同单 R2 续聊禁二次 `clean`**）；**遇 `kernel_fallback`/0 正文先 `read_file` 交接单/`STATE.md`/白板（缺指针 `wake=true` 发 `ACK_NEED_SPEC`）禁盲猜**；403 见表三 |
| **S4 记忆冷却** | `role_slice_memory=true`：`botflow_chat_mem_get`/`set`+`botflow_chat_redline_get`（`[...已截断]` 读全）。无额度禁 `device_pin`，记 `quota_cooldown(until=<reset_ts>)`（实时/30–60m），到期半开探活+人工秒解 |
| **S5 审批** | `botflow_request_user_interaction`/`botflow_task_decision_create`，给 `A（推荐）/ B / C` |
| **S6 凭证** | `botflow_sec_vault_list`/`botflow_sec_request_credential`/`botflow_tool_term_write_secret`，禁明文入卡 |
| **S7 跨机桌面** | `botflow_bot_list_devices`/`switch_exec_device`；`botflow_cu_action`/`botflow_browser_cdp` 置前非最小化设超时；批跑见 `shi-ti-base-common` |
| **S8 治理页** | `dao serve --exit-on-stdin-eof`（`--no-auto-sidecar`）挂 `?mode=botflow&embed=1`、`bf:plugin:ready`/`bf:context:update`（v1）；只读 `/api/ti-overview`、`/api/queue-all`、`/api/health-check`、`/api/project-audit` 与 `target_flow` 审批（403 拦 `dao_write`/`dao_user_edit`） |

### 二、五岗交接契约（路径指针，首轮 `<80K–100K`）

| 岗位 | 必含 | 排除 | 1M 热切（`compacts=0–2` 在途 `200K–300K` 禁切） |
| --- | --- | --- | --- |
| **主控/总监** | 全局、阻塞、拍板、SHA | 大 diff/日志 | 收口转新模块 `≥ 40–45 万`；超长 `≥ 50–60 万` 且余 `≥ 10` 步 |
| **设计/架构** | 白板、取舍、白名单、门禁 | 试错草稿 | 跨模块收口 `≥ 40–45 万` 或封版审前 |
| **开发/施工** | 工作树、白名单、已/待改、失败点 | 无关/长日志 | 收口转新大单 `≥ 40–45 万`；**返修/在途禁切** |
| **独立测试** | 指纹、实景清单、缺陷、三行披露 | 开发辩解 | 跨波收口；同波复测不切 |
| **冷盲质检** | 基线、详设、指纹、测试实证 | **开发辩解** | **新单/波 R1 常驻 QA `mode="clean", clear_redlines=false`；R2 禁二次 `clean`；忙才弹性** |

### 三、三级权限与薄回传

| 层级 | 启用 | 自主权与内核 HTTP 403 硬拦 |
| --- | --- | --- |
| **一级** `org_role=director` | 每项目 1 顶层（老板助理：观测/调度/终审/拍板，禁中转瓶颈） | 建删常驻、任二级、改配置及双模换班（`handoff`/`mode=clean`+`clear_redlines=true`，含代下属） |
| **二级** `org_role=foreman` | 纵向领域架构师/主创槽（想+做；小活 0；测/审独立） | 管同域下属/分身（派审、`spawn`/`retire`、自/代 `handoff`、定时/读记忆）；**403 锁三权**：① `mode=clean` 与 `clear_redlines=true`（禁 `handoff+clear_redlines` 绕过，QA Clean 经 `dm_bot` 请一级）、② 建删常驻/任二级（晋升经 `dm_bot` 报一级/用户）、③ 改模型/配置与跨项目 |
| **三级** 执行/分身 | 执行岗/分身 | 单任务交付并静默自切 `handoff`，同受三权 403 拦 |

- **薄回传与静默**：向一级 `≤ 20` 行+路径锚点（不硬截 `botflow_chat_send`）；自/代 `handoff` 静默（2 次熔断、`3 次/h`），**仅 2 次熔断、`clean`/`clear_redlines`、换模**（及 S1 阻断/里程碑/收官）经 `dm_bot` 醒一级。**不限 UI 手动 `clean`**。

## 做到什么算好

- 零旁路/超限/误退常驻/越权/灌顶层/误封配额/轮询/死等/200K 误切/灌爆/客套；1 轮接班，`oss-check` 0 发现。

## 为什么成立

收归三级 403、双动作唤醒、`10–15m` 保险丝、双池 Clean 与 `≥ 40–45 万` 热切，兼顾吞吐、自愈与缓存。

## 什么现象说明它可能错了

- 死等/空转：违 S1/S2；200K 误切/`> 160K`/`kernel_fallback` 盲猜：违 S3/表二；超限/越权/灌顶层：违 S1/表三。

## 来源与继承

- `parent: [shi-ti-harness-default]`（L1，1 跳）；v1–v7（DAO-078–098）；v8（DAO-099）双池晋升/常驻 QA Clean/模型动态定档。
