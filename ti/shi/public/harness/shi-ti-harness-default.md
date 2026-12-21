---
id: shi-ti-harness-default
layer: 势
mode: 固定
title: 多 Harness 通用适配兜底契约（L0）：S1-S8 插槽、五层仲裁与 S2 防僵死唤醒守恒
parent: [shi-ti-lead]
uses: [dao-ti-01, dao-ti-03, fa-ti-orchestrate, shu-ti-handoff, shu-ti-wave-foreman, qi-ti-dao-engine]
use_when: 会话按 active_harness 冷启挂载适配层、裸终端无外层编排运行、或新增 L1/L2 宿主适配卡时
not_when: 查询具体平台专属工具名或单项目代码技术栈（归 L1 Harness 卡与第 4 层项目包）
problem_types: ["不同 AI 宿主工具映射与体层混写漂移", "平台记忆与项目包双正本打架", "高频看门狗空烧 Token 或长命令无超时僵死", "跨体静默死等或遇阻未显式唤醒上游", "新宿主缺统一能力插槽"]
preconditions:
  - 已读体层总技能与 shi-ti-lead 并通过 dao status / start-task / doctor 获取 active_harness
  - 理解体层宪法、Harness 横切层与第 4 层业务流三轴正交边界
lifecycle: 在用
version: 4
derived_from: dao 0.2.1 多 Harness 通用适配底座 L0 正本；v1–v3（DAO-078/088/098）；v4（DAO-099）补双池编制与高频晋升、冷盲 QA Clean Fresh Session L0 降级语义与 M3 模型中立门禁指针
---
# shi-ti-harness-default 多 Harness 通用适配兜底契约（L0）

## 原则

1. **三轴正交 + 双层叠加**：体层宪法 × Harness 横切层（`orchestrator` 外层编排 + `runtime` 内层执行）× 业务流/项目包严格解耦；外层永不覆写内层窗口，`orchestrator="none"` 自动回落本 L0 卡零报错运行。
2. **五层优先级仲裁（底线只紧不松）**：`1. 安全红线` > `2. 体层宪法（70% 压前/3–4 黄/≥5 红/连换 ≥2 次熔断/先审后批/常态并发 ≤5，看板跨波与活跃分身 ≤7，用户明批冲刺 ≤9 自动回落，详 fa-ti-orchestrate）` > `3. 第 3A 层外层编排` > `4. 第 3B 层内层执行` > `5. 第 4 层业务流与项目包`。
3. **3A 运行时实例写权硬上限**：平台记忆仅存动态拓扑与合法开关（活跃实例、设备映射、角色绑定及 `no_handoff`/`single_slot`/`device_pin`/`quota_cooldown` 等），**严禁存软件技术栈、架构规范、构建命令或验收门禁**；第 4 层特例覆盖须经 3A 合法开关生效。
4. **S2 三段防僵死与唤醒守恒闭环（体层唯一正本）**：① **命令硬超时（0 空转 Token）**：非守护长命令必配 `NotificationTimeoutSeconds`（常规 `60–180s`/重构建 `300s`，守护不设）+ `</dev/null` + `PYTHONUNBUFFERED=1` + SSH 显式心跳（`-o ConnectTimeout=10 -o ServerAliveInterval=15 -o ServerAliveCountMax=3` 禁套 `zsh -l`），卡超 `60 秒`止损；② **事件唤醒守恒与遇阻主动反醒**：`event_driven_wake = true` 派活核存活即休眠，**严禁 `< 3m` 周期轮询看门狗**；**下属遇缺参/0 正文/阻塞严禁纯文字静默停轮，必走显式唤醒通道反醒上游**；**上游补发/纠偏/解阻必带显式唤醒语义**（忙入队、闲即醒）；③ **默认单次事件自动取消型保底保险丝**：凡跨体/跨会话派活或 `event_driven_wake = false` 宿主默认必挂**单次 `10–15m` 事件自动取消型保底保险丝**（超长重构建/跨波无人值守 `15–30m`，正常回传/唤醒先到即自动撤销＝**健康态 0 额外 Token**；单会话本地命令免挂，业务定时与冷却豁免）；覆盖 **FM1 派发丢参未醒 / FM2 下属遇阻静默 / FM3 上游非唤醒补发撞空闲 / FM4 配额耗尽或假死** 四类死锁，到期按**四步阶梯**：`1` 只读核状态与日志增量（有进展仅续挂 1 次不打扰）→ `2` 闲置未交账发 1 次带指针显式唤醒 → `3` 配额/死槽记 `quota_cooldown` 或换槽/热切 → `4` 同卡点 `≥ 2` 次静默熔断报人。
5. **落位与继承门禁**：放 `ti/shi/<vis>/harness/`、命名 `shi-ti-harness-<name>`、走 `shi_pack`（按 `qi-ti-dao-engine` 守按层体积与 48 KB 级联，85% 仅作预警提醒而非死红线）、免 Mermaid、禁 `roles:`、`parent:` `≤ 2` 跳（L0=0 -> L1=1 -> L2=2，L3 报错），`public/harness/` 零私密反引；全部 `ti/*/public/` 公开卡同时受**门禁 M3**（禁硬编码具体 LLM 模型 SKU，按复杂度/风险/配额动态定档，详 `qi-ti-dao-engine`）硬拦。

## 执行清单

1. 冷启读 `active_harness`（`orchestrator`/`runtime`/`cards`/`capabilities`），按 `default -> runtime -> orchestrator` 叠加挂载
2. 冲突按五层优先级仲裁，严禁把项目技术栈或验收门禁写进 3A 平台记忆
3. 非守护命令配硬超时与 `</dev/null`；跨体派活核存活并默认挂 `10–15m` 事件取消保险丝（重构建 `15–30m`，禁 `< 3m` 轮询），遇阻/补发必显式唤醒
4. 按 `supports_defer_handoff` 选轮末热切或传统换班，严守同单返修禁切与连换 `≥ 2` 次熔断
5. 新增 L1/L2 卡填齐 S1–S8（纯 CLI 允许 S7/S8 填 `N/A（回落 L0）`）并过 `dao check` 与 `dao oss-check`

## AI 做不到的

决定平台适配卡公开或受保护（`public` vs `protected`）、放宽体层红线、审批跨机凭证或远端推送，须用户拍板。

## 做法

### 标准 8 大能力插槽（S1–S8）与 L0 默认降级

| 插槽 | 能力域 | L0 默认降级行为 | L1/L2 填报要求 |
| :---: | --- | --- | --- |
| **S1** | 多体派活协同 | 内层原生子代理/会话分工，守双池编制（常驻复用禁退/峰值弹性，连 `≥ 2` 波或同周期跨 `≥ 2` 次拉起提议晋升）、模型按复杂度/风险/配额动态定档（框架中立）及常态并发 `≤ 5`（看板 `≤ 7`/明批冲刺 `≤ 9` 自动回落，详 `fa-ti-orchestrate`） | 声明外层派活工具、双池/晋升渠道与禁内层旁路清单 |
| **S2** | 防僵死与唤醒 | 硬超时 `60–180s` + 默认 `10–15m` 事件取消保险丝（重构建 `15–30m`）+ 遇阻/补发唤醒 + 四步阶梯 | 声明事件唤醒、遇阻/补发唤醒与保险丝绑定 |
| **S3** | 热切与五岗交接 | 落 `STATE.md ≤ 2 KB` / 交接单 + 3–5 行口令开新窗；**冷盲 QA `Clean Fresh Session` L0 降级**：沿用常驻 `质检·<名>` 身份重开 0 上下文新会话并保留全局红线（同单 R2 续聊禁二次重置） | 声明轮末热切、常驻 QA Clean 重建（留全局红线）、1M 经济水位与五岗契约 |
| **S4** | 记忆与角色切片 | 读 `AGENTS.md` + `STATE.md` + `dao` 卡 | 声明平台记忆工具与 3A 写权上限 |
| **S5** | 人工审批流 | 终端输出 `A（推荐）/ B / C` 待用户回复 | 声明结构化人机审批弹窗工具 |
| **S6** | 凭证与安全 | 环境变量 / 本机钥匙串，禁落卡与日志 | 声明安全凭证库边界与脱敏红线 |
| **S7** | 跨机与桌面 | 显式 SSH 心跳；桌面守 `shi-ti-base-common` | 切设备/CUA 预激活；纯 CLI 允 **`N/A（回落 L0）`** |
| **S8** | 治理可视化 | 终端 CLI / `dao serve` 独立本地页 | 嵌入参数与握手；纯 CLI 允 **`N/A（回落 L0）`** |

## 做到什么算好

- 裸终端（`orchestrator="none"`）0 报错；有外层时 `active_harness` 精确吐出卡清单与 3 能力布尔值，M1/M2/M3 0 错。

## 为什么成立

独立 `harness/` 横切层使体层免受单一平台工具绑定，同时根治平台记忆与项目包双正本漂移。

## 什么现象说明它可能错了

- 非 harness 体卡现平台工具名：M2 报错，立迁对应 L1 Harness 卡。
- 3A 平台记忆堆项目构建命令或技术栈：立清回第 4 层项目包。
- 双方同时空闲静默死等：漏默认 `10–15m` 保险丝、遇阻纯文字停轮或补发未唤醒，按 S2 四步阶梯恢复。

## 来源与继承

- L0 契约（`parent: [shi-ti-lead]`，0 跳）；v1–v3（DAO-078/088/098）；v4（DAO-099）双池与高频晋升、冷盲 QA Clean Fresh Session L0 降级语义与 M3 模型中立指针（0 宿主私词）。
