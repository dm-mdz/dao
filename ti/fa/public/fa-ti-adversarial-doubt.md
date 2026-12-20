---
id: fa-ti-adversarial-doubt
layer: 法
mode: 固定
title: 事前对抗质疑法：CLAIM→EXTRACT→DOUBT→RECONCILE→STOP 五步闭环与复述优先
parent: [dao-ti-01]
uses: [shu-ti-blind-review, shu-ti-agent-doc-craft]
gates: [G-doubt-reconciled]
use_when: 非平凡架构设计、跨模块契约、不可逆变更或高风险方案拍板与写码前，需零上下文对抗审阅拆穿隐含假设时
not_when: 机械重命名/格式化/挪文件、清晰无歧义指令、纯读摘要、明显单行改动、纯跑测试、用户明确速度优先；事后交付验收走 shu-ti-blind-review
problem_types: ["传CLAIM诱发谄媚附和", "长会话假设变事实", "挂名质疑走过场(Doubt Theater)", "跳复述掩盖理解断层", "跨模型CLI插值注入", "无限追问陷入Churn"]
preconditions:
  - 决策命中至少 1 条非平凡判据，且已产出可独立审阅的 ARTIFACT 与 CONTRACT
  - 存在主控/编排上下文可派发零上下文只读审阅者（子人设不嵌套派发）
  - 涉及跨模型外部 CLI 时具备用户交互确认渠道（非交互须显式宣告跳过）
lifecycle: 在用
version: 2
derived_from: 继承自 fa-ti-adversarial-doubt v1；v2（DAO-065）精简赘语瘦身至 <85%，完整保留五步闭环与熔断红线
---
# fa-ti-adversarial-doubt 事前对抗质疑法

## 原则

1. **事中拆前提，互补事后裁决**：用于拍板与动码前低成本纠偏，区别于事后验收（`shu-ti-blind-review`）；行为断言的 TDD RED 失败测试本身即最硬证伪。
2. **仅对非平凡决策触发（命中任一即启）**：① 增改分支逻辑；② 跨模块/服务/端边界；③ 断言编译器不可验证的性质（并发/幂等/时序/不变量）；④ 正确性依赖隐含上下文；⑤ 爆炸半径不可逆（发布/迁移/公共 API）。机械小活跳过。
3. **剥离推理、禁传 `CLAIM` 防谄媚**：交给零上下文审阅者的仅是 **`ARTIFACT + CONTRACT`**（剥离推理与 `CLAIM`，**绝不剥离矛盾反证**），传结论必诱发附和。
4. **强对抗 + 复述优先（Paraphrase-First）**：提示词直指假设、边界、耦合、契约违背与失效；审阅者先复述「提案内容」与「现行机制」，**复述偏离即 Blocker，禁 `CONTEST` 理解缺口**。
5. **跨模型显式征询 + 只读沙箱 stdin 管道**：交互每轮必提供跨模型二审选项（可跳过，**禁静默跳过**）；非交互显式宣告跳过。每次调外部 CLI 须验 `which`/`--version` 并由用户确认命令；提示词写临时文件经 **`stdin` 管道**入只读沙箱，禁 shell 引号插值防注入。
6. **主控对照归类 + 有界停止 + 严抓 Doubt Theater 与 Churn**：审阅意见是数据非圣旨，主控重读原文按 4 级优先级分类；严格 **≤ 3 轮**（大件拆小），命中 **Doubt Theater** 或 **Churn** 立即停轮升级。

## 执行清单

1. 核 5 条非平凡判据，写 2–3 行 `CLAIM + WHY`（写不凝练先澄清）
2. **`EXTRACT`**：组装最小可审包 `ARTIFACT + CONTRACT`（留反证、剥推理与 `CLAIM`），过大先拆
3. **`DOUBT`**：主控派零上下文只读审阅者（禁子体嵌套；可自查事实先只读探针查清），要求先双段复述再列问题
4. 交互显式征询跨模型二审（批准则验命令后走只读沙箱 + `stdin` 管道，失败显式暴露禁静默回退）
5. **`RECONCILE`**：重读原文按 4 级优先级分类（理解缺口禁 `CONTEST`，`CONTEST` 必附可读文件/符号证据，禁改严重度）
6. 核 **`STOP`**（仅剩琐碎/满 3 轮/用户拍板/命中红灯），落盘台账过 `G-doubt-reconciled`

## AI 做不到的

拍板接受 `Valid trade-off`、逐次授权外部 CLI、3 轮未收敛或命中 `Doubt Theater`/`Churn` 时裁定去向，以及核认文档外口头潜规则（`ESCALATE`），须由用户拍板。

## 做法

### 一、五步闭环执行规格

| 步骤 | 输入 | 硬规则（违反无效） | 产出 |
| --- | --- | --- | --- |
| 1. `CLAIM` | 方案/diff | 2–3 行写清主张与后果 | `CLAIM` + `WHY`（仅主控留存） |
| 2. `EXTRACT` | 方案 + 契约 | 只留 `ARTIFACT + CONTRACT` + 反证；**剥推理与 `CLAIM`** | 最小可审包 |
| 3. `DOUBT` | 最小可审包 | 零上下文只读；先复述「提案+现行机制」再找错；不求好评不求总结 | 复述 + 问题清单 |
| 4. `RECONCILE` | 问题 + 原文 | 重读原文按 4 级优先级分类；不盲从不嘴硬 | 处置台账（`G-doubt-reconciled`） |
| 5. `STOP` | 结果 + 轮次 | ≤ 3 轮硬顶；达停件或红灯立即收口/升级 | 定稿或升级 `A/B/C` |

### 二、`RECONCILE` 4 级优先级与四分类铁律（首命中生效）

1. **`Contract misread`（最高）**：误判源于 `CONTRACT` 含糊 → 先补清契约下轮重判。
2. **`Valid + actionable`（`PROPOSE FIX`）**：真缺陷（含一切复述偏差）→ 改 `ARTIFACT` 复核。
3. **`Valid trade-off`（`ESCALATE`）**：修价高于收益或涉口头潜规则 → 记权衡交用户。
4. **`Noise`（`CONTEST` / `DECLINE`）**：误报 → `CONTEST` **必附文件路径与符号证据**（“故意如此”不算证据）；纯 Nit 可 `DECLINE`。**禁改严重度**（认 Blocker 为 Nit 走 `CONTEST` 说理）；**禁为讨好审阅者加废话**。

### 三、跨模型只读沙箱 `stdin` 调用与红灯熔断

- **外部 CLI 管道**：写 `/tmp/doubt-prompt.md`，经 stdin 喂只读沙箱（逐次确认，禁 shell 引号插值）：
  ```bash
  codex exec --sandbox read-only -C <repo-path> - < /tmp/doubt-prompt.md
  gemini --approval-mode plan -p "" < /tmp/doubt-prompt.md
  ```
- **加载兜底**：子体禁嵌套派发交回主控；仅用户不可达的最后手段允硬分隔自检，必标「降级自检，非真零上下文」。
- **两类必停红灯**：**`Doubt Theater`**（连 `≥ 2` 轮审出实质问题却 0 条 `actionable`）；**`Churn`**（本轮修处引新错且回滚即消）→ 均立即停轮报人。

## 做到什么算好

- 非平凡决策拍板/写码前均过五步闭环（或 TDD RED 证伪）；审阅者未见 `CLAIM` 先准确复述；跨模型征询 100% 显式记录。
- 发现按 4 级优先级留证过 `G-doubt-reconciled`，≤ 3 轮收敛或遇红灯升级。

## 为什么成立

长会话把假设变“事实”，喂推理给同源审阅者只换来附和；剥推理、复述优先、4 级对照裁决与 3 轮熔断能在最低成本窗口拆穿隐含前提。

## 什么现象说明它可能错了

- 连两轮实质问题全归 `Noise` 无证据：陷 `Doubt Theater`，立即停轮升级。
- 单行常量也跑 3 轮对抗审：违 `not_when`，收窄至 5 条非平凡判据。
- 实施频发未想到的状态冲突：设计卡漏挂 `uses: [fa-ti-adversarial-doubt]`。

## 来源与继承

- 挂 `dao-ti-01` 下，调用 `shu-ti-blind-review`、`shu-ti-agent-doc-craft`。
- v2（DAO-065）：保留全部五步闭环与熔断红线，精简冗余表述瘦身至 `<85%`。
