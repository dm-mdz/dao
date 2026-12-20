---
id: shu-code-api-idempotency
layer: 术
mode: 固定
title: 稳定公共接口契约、边界校验与原子幂等键六铁律术
parent: [fa-code-design-review]
uses: [shu-code-protocol-contract]
roles: [架构, 核心, 前端壳]
gates: [G-api-idempotent]
use_when: 设计对外 REST/RPC/事件写接口、跨模块边界契约、重试幂等保护或向后兼容演进公共 API 时
not_when: 纯内部无副作用计算函数或无需跨边界持久化/重试的一次性本地脚本
problem_types: ["未意识到Hyrum定律改了未文档化行为致调用方崩溃", "用SELECT再INSERT检查幂等键在并发重试下发生TOCTOU重复扣款", "用随机UUID或时间戳当幂等键致每次重试都成新请求", "同幂等键换了请求体却静默返回旧响应", "信任第三方API响应未在边界校验或把内部实现错误栈直接透传客户端", "幂等键TTL短于死信队列重试周期导致延迟重复执行"]
preconditions:
  - 已明确接口调用方、写副作用边界（扣款/创建/发消息/发任务）与最长重试/DLQ 链路时长
  - 具备支持原子唯一约束的持久化存储（如 SQLite/Postgres 唯一索引）
  - 已锁定统一错误信封与命名规范
lifecycle: 在用
version: 1
derived_from: 继承自 fa-code-design-review；完整吸收 addyosmani/agent-skills api-and-interface-design（Hyrum's Law / One-Version Rule / 边界校验与第三方永不可信 / 原子幂等键 6 铁律 / 判别联合与 Branded IDs）
---
# shu-code-api-idempotency 稳定接口契约与原子幂等键六铁律术

## 原则

1. **敬畏 Hyrum's Law + 奉行 One-Version Rule**：用户足够多时，接口的一切**可观测行为**（含错误文案、排序、时序、未文档化怪癖）都会被依赖成为事实契约——只暴露有意承托的行为，绝不泄露内部实现细节。同时避免维护多版本并行造成菱形依赖冲突：**通过新增可选字段、判别联合与输入/输出类型分离来平滑扩展，而非破坏性修改或删字段**。
2. **契约先行 + 单一错误信封 + 可预测命名**：先定类型化接口契约（输入/输出分离、列表必带分页、部分更新用 `PATCH`、用 **Discriminated Unions** 表达互斥状态变体、用 **Branded IDs** 防止把 `UserId` 错传给 `TaskId`）。全系统只用一套统一错误语义（`{ error: { code, message, details? } }` + 标准状态码 `400/401/403/404/409/422/500`，`500` 绝不泄内部栈或 SQL），绝不混用抛异常/返 `null`/返 `{error}`。
3. **边界校验、内部信任（第三方 API 响应永不可信）**：在系统入口（HTTP/RPC/表单/环境变量与**一切第三方 API 响应解析处**）做严格 Schema 校验——第三方响应须视为**不可信数据**防类型错乱与注入；已过边界的内部类型安全调用链与刚读自自有库的数据直接信任，不层层重复校验。
4. **写接口原子幂等键六铁律（绑定 `G-api-idempotent`）**：接受 `Idempotency-Key` 只是口头承诺，落对以下 6 条才是真幂等：
   - **① 意图派生（非尝试派生）**：键由发起方或不可变业务标识生成（如 `charge:v1:<orderId>`），绝不用每试重生成的 `UUID` / `Date.now()`，也不把两次合法同额操作误并成同键（如 `userId:amount`）；
   - **② 唯一约束原子占位防 TOCTOU**：严禁先 `SELECT exists` 再执行再 `INSERT`（并发重试双通过）；必须靠 DB **唯一约束一次 `INSERT (key, state='in_progress', requestHash)` 抢占胜者**，冲突再回放或拒收；
   - **③ 校验 `requestHash` 守载荷**：同键带不同请求体属客户端 Bug，必明确返回 **`422 IDEMPOTENCY_KEY_REUSED`**，绝不静默返回首次响应；
   - **④ 在途重复显式选型**：首个请求尚未结束时第 2 个同键到达，须显式在 **`409 Conflict`（最简稳）/ 有界等待 / `202`+状态 URL** 中择一，严禁因“看起来卡住了”放第 2 个并发穿透；
   - **⑤ 三态结果 `success / failure / unknown`**：超时不等于失败！**外呼前先落盘记录意图**，崩溃或超时留 `unknown` 态待对账恢复，不盲目重放造成双扣；
   - **⑥ 保留期大于最长重试/DLQ 链**：幂等键 TTL 按最长可重投链路（含 7 天 DLQ 重放与争议期）设定，绝不按省磁盘随手设 24h。

## 执行清单

1. 先落盘类型化输入/输出 Schema（含列表分页、增量可选演进、判别联合与 Branded IDs）与全站唯一错误信封
2. 确认所有外部入口与第三方 API 响应出口均设严格 Schema 校验，且 `500` 错误零泄露内部实现细节
3. 清点全部状态变更写接口：逐一接入 `Idempotency-Key` 或书面标注“不可安全重试”
4. 逐条核验原子幂等 6 铁律：意图派生、DB 唯一约束原子占位、`requestHash` 422 校验、在途重复 409/wait/202 选型、外呼前先落意图三态处理、TTL > 最长 DLQ/重试链
5. 编写并发双发 + 同键异体（422）+ 在途冲突（409/202）自动化验证用例全绿（通过 `G-api-idempotent`）

## AI 做不到的

拍板对外公共接口的弃用周期、决定在途重复请求对用户体验最合适的策略（`409` vs 有界等待 vs `202`）、以及确定合规与争议期要求的幂等键保留窗口，须由用户决定；AI 负责契约建模、唯一约束原子实现与并发幂等实测。

## 做法

### 一、原子幂等键六铁律正反对照速查表

| 铁律 | 正确做法（直接照做） | 高危反例（立即拦回） |
| --- | --- | --- |
| 1. 意图派生 | 客户端一次生成并跨重试复用，或 `op:v1:<immutableId>` | 重试层调 `randomUUID()`、`${orderId}:${Date.now()}`、`${userId}:${amount}` |
| 2. 原子占位 | `INSERT INTO idem(key, state, req_hash)` 靠唯一约束决胜 | `if (!exists(key)) { charge(); insert(key); }`（并发 TOCTOU 双扣） |
| 3. 载荷哈希 | 对比 `existing.req_hash !== sha256(body)` → 返回 `422` | 忽略请求体差异直接把上次响应回放给新载荷 |
| 4. 在途重复 | 显式返回 `409 Conflict` / 有界等待 / `202 + statusUrl` | 见在途久未回就放行第二次外呼 |
| 5. 三态意图 | 先落盘 `in_progress`，外呼超时标 `unknown` 走对账 | 只有成功/失败二态，超时直接当失败重试 |
| 6. 留存窗口 | TTL > 最长重试 + DLQ 重放 + 争议窗（如 `> 7d`） | 7 天 DLQ 配 24h 幂等键，第 2 天重放必重复执行 |

## 做到什么算好

- 公共接口契约先行、错误信封全局唯一、列表全分页、增量演进 0 破坏性变更，外部与第三方边界 100% 校验。
- 全部写接口均经并发重放、同键异体 `422` 与在途冲突实测通过（`G-api-idempotent`），0 TOCTOU 竞态。

## 为什么成立

分布式系统里重试风暴总在故障最痛的瞬间同时到达：不守原子唯一约束与三态意图必酿重复扣款或脏写，忽视 Hyrum's Law 与边界校验则让微小改动引发连锁崩溃。把 6 铁律与契约边界前置，能一次性守住可靠性与长期演化能力。

## 什么现象说明它可能错了

- 上线后偶发重复创建/重复扣款或在途重试报错不一致：查是否漏唯一约束原子占位、TTL 短于 DLQ 或用了尝试级随机数当键。
- 改了内部辅助函数报错文案就导致外部客户端崩：暴露了未契约化的内部细节，立即收敛到统一错误信封与稳定错误码。

## 来源与继承

- 挂 `fa-code-design-review` 下，联动 `shu-code-protocol-contract`。
- v1（Wave C）：吸收 `addyosmani/agent-skills` `api-and-interface-design` 全文核心（Hyrum's Law、One-Version Rule、边界校验、原子幂等 6 铁律、判别联合与 Branded IDs）。
