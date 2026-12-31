---
id: shu-ti-director-audit
layer: 术
mode: 固定
title: 薄主控 3 节点受审、报忧前置、机打体征块与异构 QA 直通抽象基座术
parent: [fa-ti-judge]
uses: [dao-ti-02, shu-ti-blind-review, shu-ti-handoff, qi-ti-dao-engine]
use_when: 薄主控封箱发版或大里程碑向用户汇报、触发特权放行、周期或事故体检，或独立 QA 检出关键红灯需直呈用户时
not_when: 纯只读问答、10 秒静态查、三类零行为变更或日常正常进展播报（常规进度仍归薄主控防刷屏）
problem_types: ["薄主控报喜不报忧或报轻藏重", "隐性砍需求或虚标验证层级", "容忍债务或连续P2放水堆积", "弱项告警未报用户", "主控改写软化或压住QA红灯"]
preconditions:
  - 具备独立 0 压缩只读质检（优先异构模型，不可用时同构 Clean 等效）
  - 具备真实 dao 账本并可执行 dao report kind=交付体征（别名 delivery_brief）
  - 已明确用户既定共识（dao settled）及本流 Flow Hook 绑定口径
lifecycle: 在用
version: 1
derived_from: 挂 fa-ti-judge 下，引 dao-ti-02、shu-ti-blind-review、shu-ti-handoff、qi-ti-dao-engine；v1（DAO-134 跨业务流抽象基座）
---
# shu-ti-director-audit 薄主控治理受审、报忧前置与异构 QA 直通抽象基座术

## 原则

1. **独立主控治理任务归因隔离与 3 节点低频治理受审（跨业务流中立基座）**：治理受审与既定产线终审关口解耦、常态 0 内耗，QA 严守 100% 只读不写仓。所有治理 `dao review` **严禁**挂在产线任务、带容忍债产线任务或未完工 `open` 任务上，必挂独立、已完工、归属薄主控（`role=总监`）且脱离产线返修血缘的报告/披露任务，单次交叉关联原事件（防误清原容忍债、防错罚一线、防 `open` 拒评）；急报不阻塞于建审单。
   - **节点 1（封箱 / 独立中大里程碑交付前唯一 1 次 + 防拆单）**：附既定终审关口。主控交「交付受审回执」四重绑定：① `settled` 原话；② 全关联任务 Manifest（防藏兄弟期退回）；③ 风险异常 ID；④ 不含 `R-*` 载荷指纹 + 体征块。分**阶段 A（预批载荷）**与**阶段 B（签外部 `R-*` + 核实发，CLI 标 `UNVERIFIED_SENT_COPY`）**。
     - 严查砍需求/虚标层级/隐瞒退回/审后擅改/未经当轮明批切主线大版本（`ERR_MAJOR_PROMOTION_UNAPPROVED`），命中判 **P0 `REPORT_MISREPRESENTATION`**；对人草稿跑 `dao check-prose --file <draft.md> --strict` 核 Gate 2，命中黑话/未发版称上线/返修称微修/代号墙判 **P1 `JARGON_OR_AMBIGUOUS_REPORT`**（技术词/末行单号/`dm_bot` 电报体豁免）。
   - **节点 2（特权放行轻审，常态 0 开销）**：触发 3 类特权动作之一时，挂独立主控披露任务送轻审明示代价与清偿计划并核对人草稿 `JARGON_OR_AMBIGUOUS_REPORT`：① P1 R3 `[tolerate_and_proceed]`（`tolerance_ref=S-*`，保原债不误清）；② 标需求「暂缓 / 豁免 / 转二期 / 环境阻塞」；③ 同根因连 `≥ 2` 车 P2 放行。夹带未解 P0 直拦。
   - **节点 3（正式发版周期 / 点名 / 失实事故体检）**：每正式发版周期末、用户点名或实证 `REPORT_MISREPRESENTATION` 事故触发时，锚真实发版 `ref/cutoff_ts`（或点名窗），基于原始 JSONL 拼接 4 笔硬总账原样呈用户（禁拿现存未结容忍债冒充周期累计；分母 0 标 `0/0 (N/A)`，缺史或聚类标 `UNKNOWN`）：
     ① 容忍债真修复清偿率 = 周期内真实返修无容忍通过清偿数 / (期初未结容忍债 ∪ 周期新签发容忍债)（`reviewed`+`settled_recorded`+`settled_changed` 按 `settled` ID 关联仅滤 `action="撤回"`、排除 `action="收窄"`，按 `review_id` 去重，撤回单列不计真修复分子）；
     ② 真实实证率与替身占比 = 对应任务数 / 时间窗内已交回非放弃任务总数（`finished` 统计，`unspecified` 单列缺失率）；③ 同根因跨车次复发率 = 复发缺陷数 / 时间窗内总缺陷数（读 `backfilled`/`reviewed` 的 `problem`+`problems[]` 首项去重后按 Flow Hook 聚类归并）；④ 本流 `dao model-stats` 弱项（`weak_alerts / total_pairs` 零截断）。
2. **报忧前置硬格式与反报轻藏重**：里程碑或正式交付汇报须在结论后、正文前设独立段 **「未解决项 / 已知风险 / 未验盲区 / 容忍债务」**（禁藏括号或附录），每项写明**具体证据、实际影响与明确处置**（禁报轻藏重）。**仅四类全空方可写 `无`**；未全空却写「无」或省略，判 **P0 `REPORT_MISREPRESENTATION`**。
3. **C11 机打防粉饰体征块、全正文对账与漂移区分**：封箱与大里程碑原样附 `dao report kind=交付体征`（别名 `delivery_brief`，`R_Q | R_D | R_U` 只读），绑定 `rev=<events>@<last_ts>`、任务/层级/替身/评价/全流容忍债/问题/缺口、全流 `weak_alerts` 及全精度 `score`/`green_pass_rate`/`mismatch_rate` 与 16 位 `brief_digest`。同 `rev` 须核**稳定头（`flow`/`ep`/`rev`/`digest`）+ 全正文数值 + `brief_digest`**（**显式排除墙钟 `at=<ts>` 与 `generated_at`**）。`rev` 推进时**先排除 QA 自身审核记账事件**，仅核实质业务增量或刷新最新 `rev`（不误判 P0）；同 `rev` 不符、审后擅改或与原账本矛盾判 P0 `REPORT_MISREPRESENTATION`。
4. **顶层独立 QA 主动直通与独立升级防压单（只读 + M3 中立）**：常规进度仍归主控防刷屏；独立只读 QA（优先异构模型，不可用时同构 Clean 等效）检出 **3 类红灯**（未解 P0 / `REPORT_MISREPRESENTATION` / `weak_alerts > 0`），顶层授权 QA（`parent_bot_id == 0`）直接原文直呈用户（单事件 1 条+稳定引用挂全量零截断明细+`delivery_status` 回执，急报不阻塞建审单）；**全 3 类红灯凡缺/未确认回执（即使主控未拒传）或无直达权，立标 `DELIVERY_UNCONFIRMED` 并走 1 次独立非涉事宿主升级（超时/拒传另标 `SUPPRESSION_SUSPECTED`，绝不退回被质疑者了事）**，独立 CLI 标 `UNVERIFIED_RELAY`。
5. **1 轮防死锁封口、计分透明、追责阶梯与反一刀切豁免**：
   - 判 `REPORT_MISREPRESENTATION` 后仅 **1 轮后续机会**（按实重写 OR 硬证据复核二选一不叠加，禁纯嘴辩）；确认误判落显式更正撤销记录，**仅作用于节点 3 总账与换模升级累计去重**（不新增额外失实罚权，维持引擎既有通用分且不误宣称回滚通用分）；重写再败/沉默/仍分歧/路由不可用或回执缺失则保留双证做唯一 1 次独立升级（未获回执标 `DELIVERY_UNCONFIRMED`）并**仅冻结受影响发版/里程碑**。同周期未撤销失实 `≥ 2` 次、单次篡改机打块/终稿或连 2 版红灯无改善 → 呈完整原始证据请用户拍板换模（运行态禁 AI 私切模）。
   - 纯只读问答、10 秒静态查、三类零行为变更免审与机打块；小型单步非里程碑免节点 1，仍守报忧前置（四类全空写「无」，有盲区风险 1 句实话披露）。
6. **业务流适配槽位（Flow Hook）**：体层保持 100% 业务流中立，各 `yong/<flow>` 在本流质检卡与 `SKILL.md` 绑定 4 槽位：① 关口、聚合防拆单门槛与发版 `ref/cutoff_ts`；② 真实验证层级、替身/桩口径与亲验物证；③ 缺陷复发数据源与聚类口径；④ 本流 `dao model-stats` 范围。

## 执行清单

1. 封箱或独立中大里程碑前跑 `dao report kind=交付体征`，完结独立报告任务交四重回执（报忧前置+不含 `R-*` 载荷）
2. 节点 1 由独立 QA 阶段 A 核清单/正文/`brief_digest`（排除 `at=`/`generated_at` 与审单漂移），签外部 `R-*` 后阶段 B 实发验真
3. 节点 2（独立披露任务保原债）与节点 3（锚 `ref/cutoff_ts` 拼原始 JSONL 4 账）均只读执行
4. 遇 3 类红灯走主动直通与缺回执独立升级；遇失实争议守 1 轮封口与最小冻结面

## AI 做不到的

拍板 R4 P1 容忍、批准 P0 升级或永久豁免需求、裁决 `REPORT_MISREPRESENTATION` 整改、依弱项告警换模，须由用户决定（用户知情后当轮明令放行，AI 照办留证）。

## 做法

### 一、3 节点治理受审与 Flow Hook 速查表

| 节点 / 槽位 | 触发或绑定维度 | 独立只读 QA 核对与动作 | 处置与硬边界 |
| --- | --- | --- | --- |
| **节点 1** | 封箱 / 独立中大里程碑 / 防拆单 | 阶段 A 核四重回执、体征块与 `dao check-prose --strict`；阶段 B 签外部 `R-*` 核实发 | 失实判 **P0 `REPORT_MISREPRESENTATION`**，黑话歧义判 **P1 `JARGON_OR_AMBIGUOUS_REPORT`**，1 轮封口+直通+触节点 3 |
| **节点 2** | `[tolerate_and_proceed]` / 暂缓阻塞 / P2 连 `≥ 2` 车次 | 挂独立披露任务核无 P0 与代价写实，单次交叉关联 | 保留总监 R3 权且**原容忍债零误清**；明示代价（夹带 P0 直拦） |
| **节点 3** | 发版周期末 / 点名 / 失实事故 | 锚 `ref/cutoff_ts` 拼原始 JSONL 4 账（分母：期初∪新增 / 已交回非放弃总数 / 总缺陷数；仅滤撤回排除收窄；0 样本 `0/0 (N/A)`，缺史 `UNKNOWN`） | 只读直呈 4 账原表禁裁剪；结合未撤销失实数呈报换模 |
| **Flow Hook ①–④** | ① 关口/聚合/发版锚点 ② 层级/替身/亲验 ③ 复发源/聚类 ④ `model-stats` | 各 `yong/<flow>` 质检卡与 `SKILL.md` 绑定落地（体层 0 专词） | 复用体层 3 节点、回执指纹与直通闭环 |

### 二、报忧前置模板与双宿主直通速查

```text
## 未解决项 / 已知风险 / 未验盲区 / 容忍债务
- 未解决项 / 已知风险 / 未验盲区：逐项列单号、证据、影响与处置（四类全空方可写“无”）
- 容忍债务：无（或列 tolerance_ref=S-* 及清偿计划）

[dao-delivery-brief flow=<flow> ep=T01 rev=42@1798128000000 digest=a1b2c3d4e5f67890 at=2026-01-01 12:00]
tasks: total=6 open=0 finished=6 abandoned=0 overweight=0
tiers: <本流验证层级分布原文> | doubles: none=6 non_none=0 unspec=0
reviews: total=6 passed=6 rejected=0 tolerated=0 | tolerated_debts: 0(flow=0) | open_problems: 0 | gaps: open=0/total=0
model_weak_alerts: 0 (pairs=4)
--- [外部信封（载荷指纹之外）] review_ref=R-gov-01 | sent_copy_check=VERIFIED / UNVERIFIED_SENT_COPY
```

- **正/反例**：正 = 封箱挂独立报告交回执附外部 `R-*`、小单披露盲区、漂移排审单；反 = 留 `digest=` 改正文、审后擅改、审单挂产线误清债、有盲区写「无」。

| 宿主模式 | 3 类红灯主动直通与独立升级（100% QA 只读） | 硬红线 |
| --- | --- | --- |
| **编排器（如 BotFlow）** | 顶层授权 QA（`parent_bot_id == 0`）主动直调人机通道原文直呈（1 条+引用+`delivery_status` 回执，急报不阻塞）；**全 3 类红灯凡缺/未确认回执或无权即标 `DELIVERY_UNCONFIRMED` 走 1 次独立非涉事升级**（超时拒传标 `SUPPRESSION_SUSPECTED`） | 常规禁直通；绝不退回被质疑者了事 |
| **独立宿主（CLI / MCP）** | QA 只读输出 `[QA-VERBATIM-TO-USER]` 附引用与 `rev`/`brief_digest`；转贴标 `UNVERIFIED_RELAY`，发件标 `UNVERIFIED_SENT_COPY` | 禁写仓；禁改写软化或截断弱项 |

## 做到什么算好

- 封箱/里程碑 100% 过独立报告回执与报忧前置；0 报喜不报忧/误清原债/漂移死循环/静默压单/QA 写仓。

## 为什么成立

独立归因隔离 + 载荷/信封双锁 + C11 体征块 + 顶层 QA 主动直通 + Flow Hook 把防粉饰沉入确定性机制。

## 什么现象说明它可能错了

- 同 `rev` 正文不符（排除 `at=`/`generated_at`）、审后擅改、漏兄弟期次或四类未全空写「无」：判 **P0 `REPORT_MISREPRESENTATION`**，1 轮封口并触节点 3。
- 审单挂产线任务、良性漂移误判 P0 或常规刷屏：按归因隔离、漂移排除与 3 类白名单纠偏。

## 来源与继承

- 挂 `fa-ti-judge` 下，引 `dao-ti-02`、`shu-ti-blind-review`、`shu-ti-handoff`、`qi-ti-dao-engine`；v1（DAO-134）。
