---
id: shi-ti-harness-default
layer: 势
mode: 固定
title: 多 Harness 通用适配兜底契约（L0）：S1-S8 插槽、五层仲裁与 S2 三段防僵死
parent: [shi-ti-lead]
uses: [dao-ti-01, dao-ti-03, fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, qi-ti-dao-engine]
use_when: 会话按 active_harness 冷启挂载适配层、裸终端无外层编排运行、或新增 L1/L2 宿主适配卡时
not_when: 查询具体平台专属工具名或单项目代码技术栈（归 L1 Harness 卡与第 4 层项目包）
problem_types: ["不同 AI 宿主工具映射与体层混写漂移", "平台记忆与项目包双正本打架", "高频看门狗空烧 Token 或长命令无超时僵死", "新宿主缺统一能力插槽"]
preconditions:
  - 已读体层总技能与 shi-ti-lead 并通过 dao status / start-task / doctor 获取 active_harness
  - 理解体层宪法、Harness 横切层与第 4 层业务流三轴正交边界
lifecycle: 在用
version: 2
derived_from: dao 0.2.1 多 Harness 通用适配底座 L0 正本；v1（DAO-078）；v2（DAO-088）对齐并发 5/7、85% 提醒线与 L0 S2 唯一正本
---
# shi-ti-harness-default 多 Harness 通用适配兜底契约（L0）

## 原则

1. **三轴正交 + 双层叠加**：体层宪法 × Harness 横切层（`orchestrator` 外层编排 + `runtime` 内层执行）× 业务流/项目包严格解耦；外层永不覆写内层窗口，`orchestrator="none"` 自动回落本 L0 卡零报错运行。
2. **五层优先级仲裁（底线只紧不松）**：`1. 安全红线` > `2. 体层宪法（70% 压前/3–4 黄/≥5 红/连换 ≥2 次熔断/先审后批/默认并发 ≤5，事件看板跨波与弹性分身可至 ≤7，详 fa-ti-orchestrate）` > `3. 第 3A 层外层编排` > `4. 第 3B 层内层执行` > `5. 第 4 层业务流与项目包`。
3. **3A 运行时实例写权硬上限**：平台记忆仅存动态拓扑与合法开关（活跃实例、设备映射、角色绑定及 `no_handoff`/`single_slot`/`device_pin`/`quota_cooldown` 等），**严禁存软件技术栈、架构规范、构建命令或验收门禁**；第 4 层特例覆盖须经 3A 合法开关生效。
4. **S2 三段防僵死闭环（体层唯一正本）**：① **命令硬超时（0 空转 Token）**：非守护长命令必配 `NotificationTimeoutSeconds`（常规 `60–180s`/重构建 `300s`，守护不设）+ `</dev/null` + `PYTHONUNBUFFERED=1` + SSH 显式心跳（`-o ConnectTimeout=10 -o ServerAliveInterval=15 -o ServerAliveCountMax=3` 禁套 `zsh -l`），卡超 `60 秒`止损；② **事件驱动唤醒**：`event_driven_wake = true` 派活即休眠，**废除高频/周期轮询看门狗**（禁 `< 3m` 轮询）；③ **盲区兜底**：仅超 `15m` 无人值守/跨机重构建或 `event_driven_wake = false` 宿主允许**单次 `15–30m` 粗保险丝**（到期先核日志无增量才介入，完工必撤；业务定时与限流冷却豁免）。
5. **落位与继承门禁**：放 `ti/shi/<vis>/harness/`、命名 `shi-ti-harness-<name>`、走 `shi_pack`（按 `qi-ti-dao-engine` 守按层体积与 48 KB 级联，85% 仅作预警提醒而非死红线）、免 Mermaid、禁 `roles:`、`parent:` `≤ 2` 跳（L0=0 -> L1=1 -> L2=2，L3 报错），`public/harness/` 零私密反引。

## 执行清单

1. 冷启读 `active_harness`（`orchestrator`/`runtime`/`cards`/`capabilities`），按 `default -> runtime -> orchestrator` 叠加挂载
2. 冲突按五层优先级仲裁，严禁把项目技术栈或验收门禁写进 3A 平台记忆
3. 非守护长命令配硬超时与 `</dev/null`，按 `event_driven_wake` 走事件唤醒或超 `15m` 单次粗保险丝
4. 按 `supports_defer_handoff` 选轮末热切或传统换班，严守同单返修禁切与连换 `≥ 2` 次熔断
5. 新增 L1/L2 卡填齐 S1–S8（纯 CLI 允许 S7/S8 填 `N/A（回落 L0）`）并过 `dao check` 与 `dao oss-check`

## AI 做不到的

决定平台适配卡公开或受保护（`public` vs `protected`）、放宽体层红线、审批跨机凭证或远端推送，须用户拍板。

## 做法

### 标准 8 大能力插槽（S1–S8）与 L0 默认降级

| 插槽 | 能力域 | L0 默认降级行为 | L1/L2 填报要求 |
| :---: | --- | --- | --- |
| **S1** | 多体派活协同 | 内层原生子代理/会话分工，默认并发 `≤ 5`（详 `fa-ti-orchestrate`） | 声明外层派活工具与禁内层旁路清单 |
| **S2** | 防僵死与唤醒 | 硬超时 `60–180s` + 超 `15m` 单次 `15–30m` 保险丝 | 声明事件唤醒与盲区兜底口径 |
| **S3** | 热切与五岗交接 | 落 `STATE.md ≤ 2 KB` / 交接单 + 3–5 行口令开新窗 | 声明轮末热切、1M 经济水位与五岗契约 |
| **S4** | 记忆与角色切片 | 读 `AGENTS.md` + `STATE.md` + `dao` 卡 | 声明平台记忆工具与 3A 写权上限 |
| **S5** | 人工审批流 | 终端输出 `A（推荐）/ B / C` 待用户回复 | 声明结构化人机审批弹窗工具 |
| **S6** | 凭证与安全 | 环境变量 / 本机钥匙串，禁落卡与日志 | 声明安全凭证库边界与脱敏红线 |
| **S7** | 跨机与桌面 | 显式 SSH 心跳；桌面守 `shi-ti-base-common` | 切设备/CUA 预激活；纯 CLI 允 **`N/A（回落 L0）`** |
| **S8** | 治理可视化 | 终端 CLI / `dao serve` 独立本地页 | 嵌入参数与握手；纯 CLI 允 **`N/A（回落 L0）`** |

## 做到什么算好

- 裸终端（`orchestrator="none"`）0 报错；有外层时 `active_harness` 精确吐出卡清单与 3 能力布尔值，M1/M2 0 错。

## 为什么成立

独立 `harness/` 横切层使体层免受单一平台工具绑定，同时根治平台记忆与项目包双正本漂移。

## 什么现象说明它可能错了

- 非 harness 体卡现平台工具名：M2 报错，立迁对应 L1 Harness 卡。
- 3A 平台记忆堆项目构建命令或技术栈：立清回第 4 层项目包。

## 来源与继承

- L0 兜底契约（`parent: [shi-ti-lead]`，跳数 0）；v1（DAO-078）新建；v2（DAO-088）消 L0/L1 并发与 85% 口径冲突并确立 S2 唯一正本。
