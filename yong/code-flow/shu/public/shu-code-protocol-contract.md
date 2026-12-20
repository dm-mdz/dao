---
id: shu-code-protocol-contract
layer: 术
title: Schema 唯一事实源、前后端 RPC 契约、安全锁优先级与会话归属校验术
parent: [fa-code-redteam]
uses: [qi-code-build-gates]
roles: [架构, 核心, 前端壳, 串联集成, 质检]
use_when: 新增或修改 RPC 接口、MCP 工具参数、跨端状态锁交互、主键数据归一化或执行冷盲契约审计时
not_when: 纯 CSS 样式微调或内部无外部接口影响的私有局部函数重构
problem_types: ["前端发了字段但后端根本没读", "string类型ID隐式转数字截断丢数据", "MCP透传conv_id未验归属导致串会话越权", "安全锁与人工接管重叠时安全锁被覆盖", "修改Schema未同步生成器导致前后端漂移"]
preconditions:
  - 仓库存在统一协议 Schema 目录（如 schema/protocol/rpc/*.json）与生成校验脚本
  - 可同时对照前端发包源码、协议 Schema 与后端 C11/Node 解析源码
  - 明确调用方角色与权限边界（DESKTOP / MOBILE / BOT）
lifecycle: 在用
version: 1
derived_from: 多端桌面/移动研发项目红队深水区契约审计修复；原 shu-code-protocol-contract 充实重建
---
# shu-code-protocol-contract Schema 唯一事实源、前后端 RPC 契约、安全锁优先级与会话归属校验术

## 原则

1. **Schema 唯一事实源，改必重生成并过检**：所有跨端 RPC 接口名、请求/响应字段、类型与角色权限一律以 `schema/protocol/rpc/*.json` 为唯一事实源；任何协议改动必须运行生成器（`pnpm run fe:proto:gen`）并过 `fe:proto:check` + `build.py check-mobile`，严禁手改生成物。
2. **可点控件三端逐字段对账**：每个前端可点按钮必须端到端核对三处——① 前端真实发出的 RPC 名与 payload 字段；② Schema 中的定义与调用方角色权限；③ 后端 handler 确实读取并生效了**每一个**请求字段（严禁后端静默忽略参数导致假开关）。
3. **主键类型显式归一，禁隐式强转**：字符串前缀主键（如 `todo_id` 为 `td_...`）全链路按 `string` 校验与透传，严禁 `Number(id)` / `parseInt` / 隐式整型转换导致 `NaN` 或静默丢卡片。
4. **会话归属与交接鉴权强校验**：MCP 或跨端 RPC 透传 `conv_id`、节点交接或远程工作区操作时，后端必须强制校验调用方身份与目标会话/节点的所有权及角色权限；未绑定 `conv_id` 必须安全回退到该 Bot 自身活跃会话，绝不允许跨会话串读串写。
5. **安全锁正交解耦、重叠恒优先**：高优先级安全锁（如保险箱锁 `autofillLocked`）与业务控制态（如人工接管 `humanTakeover`）必须用正交独立字段建模，严禁合并成单一互斥枚举或互相覆写；真值表中只要安全锁生效，无论业务态如何切换，安全锁始终拥有最高拦截优先级。

## 执行清单

1. 修改 RPC 协议后立即运行 `pnpm run fe:proto:gen`、`pnpm run fe:proto:check` 与 `build.py check-mobile` 确认三端对账通过
2. 对新增或改动的每个交互控件逐字段核对「前端发包 → Schema → 后端解析」，确保 0 幽灵字段、0 未接线按钮
3. 审计全部 ID 字段序列化/反序列化与持久化恢复路径，确认无 string→number 隐式截断
4. 审计全部透传 `conv_id`、工作区与主从交接接口，确认服务端强校验调用者身份、所有权与角色权限
5. 对所有安全锁与业务态重叠组合写出完整真值表并补齐单测，验证安全锁恒优先且无互相覆盖

## AI 做不到的

新增破坏性跨端协议变更（影响旧版移动端或外部插件兼容性）、或调整 `DESKTOP / MOBILE / BOT` 角色授权矩阵，必须提交变更影响分析交用户批准。

## 做法

### 一、契约与安全锁四项冷盲逐行审计表

| 审计项 | 检查方法 | 经典反例（真实问题单） | 必须满足的门禁 |
| --- | --- | --- | --- |
| 协议三端对账 | 对比 `schema/protocol/rpc/*.json`、`packages/dm-protocol`、`src/` 与 `mobile/` | 前端新增按钮参数后端未解析导致点完无效果 | `pnpm run fe:proto:check` + `pnpm run fe:schema:verify` + `build.py check-mobile` |
| 主键类型归一 | 搜 `Number(` / `parseInt(` / `atoi(` 作用在业务 ID 上 | 持久化恢复流式卡片时 `td_...` 被当数字隐式强转丢弃 | 字符串主键全链路 `typeof === 'string'` 且有持久化恢复单测 |
| 会话归属鉴权 | 追踪 MCP / RPC 入口参数 `conv_id`、`peer_id` 到 DB 查询之间是否验归属 | 越权访问他人会话或主从交接缺对端鉴权 | 越权请求统一返回明确拒绝错误码，未绑定安全回退 |
| 状态锁真值表 | 枚举 `(安全锁 × 业务态)` 全部 4 种组合的进入与退出转移 | 退出 `humanTakeover` 时顺手清掉了 `autofillLocked` | 4 种组合全部单测覆盖，退出业务态绝不解除安全锁 |

### 二、自动化校验命令

```bash
# 协议生成物一致性与活 Schema 校验
pnpm run fe:proto:check
pnpm run fe:schema:verify
# C11 与移动端协议对账
python3 build.py check-mobile
```

## 做到什么算好

- `fe:proto:check`、`fe:schema:verify`、`build.py check-mobile` 全部 `exit 0`。
- 冷盲红队逐字段审计 0 处幽灵字段、0 处主键隐式截断、0 处 `conv_id` 越权、0 处安全锁覆盖。
- 每个修复过的契约缺陷均有对应的自动化单测永久锁死防复发。

## 为什么成立

前后端与移动端往往由不同岗位并行开发，只要口头约定字段类型或把安全锁和业务态揉进同一个状态标志，单个模块的单测全绿，一联调就会爆出丢数据、串会话与安全锁失效等深水区缺陷。用唯一 Schema + 逐字段核对 + 正交真值表才能根治此类深水区缺陷。

## 什么现象说明它可能错了

- 模块内部的纯私有 C `static` 辅助函数也被强行写进公共 RPC Schema 导致 Schema 膨胀：仅跨进程/跨端/跨插件边界的接口归 Schema 管辖，内部实现保持模块私有。

## 来源与继承

- 挂在 `fa-code-redteam` 之下，引用 `qi-code-build-gates`。
- 充实重建自原 `shu-code-protocol-contract` v1，补齐 Schema 生成对账命令、四项冷盲审计表与多端契约真实案例证据。
