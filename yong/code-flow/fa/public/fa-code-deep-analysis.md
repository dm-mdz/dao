---
id: fa-code-deep-analysis
layer: 法
mode: 创新
title: 软件深析、三级拆解、四表穿透与 Spec 停回合拍板法
parent: [dao-code-arch]
uses: [shu-code-e2e-penetration, shu-code-minimal-highperf, shu-code-protocol-contract, shu-code-state-decouple]
gates: [G-spec-approved, G-four-tables-signed, G-spec-boundary]
use_when: 启动新分期、跨端大重构或复杂业务模块前，需摸底清旧账、摊牌隐含假设、拆透 3 级功能与 4 张硬思考表并锁 Spec 拍板时
not_when: 单一函数局部算法修正且不涉及旧账清理、多端入口归并、界面变动、领域边界或架构难点取舍时
problem_types: ["AI隐含假设未摊牌直接跳结论", "旧版假控件死代码原样抄进新项目", "按界面入口重复写N遍同业务", "写完Spec同回合抢跑写码", "缺少Deferred分层导致V1范围蔓延", "跨端接缝未穿透埋下隐性断路"]
preconditions:
  - 已拿到本分期目标、既有源码或历史问题单池（新项目为初始需求）
  - 已确认自有公共底座公开头文件清单与目标支持平台范围
  - 架构师（用户）可参与隐含假设确认、难点取舍拍板与 Spec 签收
lifecycle: 在用
version: 4
derived_from: 继承自 dao-code-arch；v2–v3（DAO-145）；v4（DAO-147）零损合并原 shu-code-domain-adr（GLOSSARY/三条件 ADR/Capability Map/Spec Delta 四分边界）
---
# fa-code-deep-analysis 软件深析、三级拆解、四表穿透与 Spec 拍板法

## 原则

1. **先摊牌隐含假设，冲突缺失立即停问**：动笔写 Spec 前书面列出隐含假设（平台、存储、认证、兼容）交用户纠偏；Spec 与代码冲突或有缺口时停臆测，给带依据的 `A（推荐）/ B / C` 停问。
2. **先摸底盘存并统一语言，再合并多端拆透 3 级**：归类历史问题根因，清点假控件/重复入口/死代码定「保留/改造/新增/砍除」；跨端术语歧义、不可逆架构权衡与多能力边界按做法·四执行（`GLOSSARY` + 三条件 ADR + `Capability Map` + 四分边界）；合并多端入口拆透 `1 级域 → 2 级模块 → 3 级验收细项`。
3. **跨端必签 4 表 + 具象图消歧**：跨端/UI 改版调用 `shu-code-e2e-penetration` 签齐 4 表（`G-four-tables-signed`）；老界面配局部红框放大图、新界面出草图、主链路画矢量流程图。
4. **难点减法 + `Out of Scope (Deferred)` 与 `Open Questions`**：高复杂度难点先砍 1% 伪需求再出 `A/B/C`；Spec 必含 `Out of Scope (Deferred)`（永不做/V2 延后）与 `Open Questions`；通用底座缺口先报确认再落底座配编译宏裁剪。
5. **写完 Spec 强制停回合待批（`G-spec-approved`）**：Spec 落盘后只交摘要与待决项，**立停回合等签收**；未获后续回合签批禁展开 WBS 或写码。

## 执行清单

1. 书面摊牌隐含假设请核对，发现现状冲突立停问 `A/B/C`
2. 归类历史根因、定假控件/死码去留，核自有底座头文件与目标平台定扩展与裁剪宏
3. 歧义词、不可逆权衡与多能力按做法·四懒建 `GLOSSARY.md`、三条件 ADR、`Capability Map`、Spec 版本号/三档边界（Always/Ask first/Never）及 `Spec Delta`（过 `G-spec-boundary`；仅非 Spec 且非领域边界/Capability-Map 任务显式 `waive` 标 `N/A`）
4. 合并多端拆透 3 级细项配红框图/流程图，跨端/UI 签齐 `shu-code-e2e-penetration` 4 表（`G-four-tables-signed`）
5. 难点先减法再 `A/B/C`，写齐 `Out of Scope (Deferred)` 与 `Open Questions`
6. 落盘 Spec 后仅呈摘要与待决项，**立即停回合待签收**（`G-spec-approved`）

## AI 做不到的

确认隐含假设是否成立、决定砍除旧功能与 V2 延后清单、拍板难点减法 `A/B/C`、批准底座扩展与编译裁剪、以及签收 4 表与 Spec 放行下阶段，须由用户决定。

## 做法

### 一、软件深析六步实操表

| 步骤 | 专治顽疾 | 核心执行动作 | 过关硬标准 |
| --- | --- | --- | --- |
| 1. 摊牌假设与停问 | 暗中脑补需求写歪全盘 | 书面列 `Assumptions`；代码/需求冲突立停给 `A/B/C` | 隐含前提全部显性化，0 静默填坑 |
| 2. 盘存旧账与底座 | 抄进假控件或业务层造 OS 轮子 | 历史问题归根因，标留/改/砍；核底座头文件定裁剪宏 | 假控件清零；底座扩展获批，业务 0 OS 轮子 |
| 3. 合并入口拆透 3 级 | 只列大标题、多端逻辑分裂 | 合并多端同业务拆至 3 级细项；必要时先签 `Capability Map` | 每条 3 级项可直接转 TC，0 “待定” |
| 4. 四表穿透 + 图消歧 | 接缝字段错位、文字扯皮 | 签 `shu-code-e2e-penetration` 4 表；局部红框图+矢量流程图 | 4 表全行无空洞（`G-four-tables-signed`），0 蚂蚁图 |
| 5. 难点减法与 Deferred | 堆砌 1% 复杂机制与范围蔓延 | 难点先减法再 `A/B/C`；写齐 `Out of Scope (Deferred)` 与 `Open Questions` | 全部硬骨头书面拍板，V1/V2 界线清晰 |
| 6. 写完 Spec 停回合 | 未获批就抢跑写计划或代码 | 落盘 Spec 摘要与待决项后立即结束本回合 | 用户后续回合明确签收（`G-spec-approved`） |

### 二、3 级子功能最小字段模板（缺列即打回）

| 需求短编号（`SR/AR`） | 归属模块 | 合并多端入口 | 字段与校验规则 | 空态与报错态 | 接口与独占表 | 动作标记 |
| --- | --- | --- | --- | --- | --- | --- |
| 如 `SR-02` / `AR-02-03`（`F-02-03`） | 唯一模块名 | 桌面/手机/平板/CLI | 必填、范围、默认值、禁用条件 | 空文案、错误码、恢复动作 | `rpc_api` + 独占表 | 保留/改造/新增/砍除 |

- **追踪链与豁免**：中大型任务必用稳定短编号（系统需求 `SR-xx`、车厢/模块分配 `AR-xx-yy`），供下游 `dao-code tc`（`req_id`）与提交记录单向贯通，严禁多车厢并行漏项；`small`（`≤ 2` 文件）与紧急 `hotfix` **100% 豁免** `SR/AR` 编表。

### 三、难点放大与减法拍板四段汇报法

1. **难点在哪**：一句话说清并发冲突、状态分叉或跨端不一致的爆炸点。
2. **先做减法**：明确砍掉或泊入 `Out of Scope (Deferred)` 的低频伪需求。
3. **A（推荐）/ B / C 对比**：量化改动面、维护风险与能力边界。
4. **验证手段**：写明拍板后由哪类自动化/真机实测锁死边界。

### 四、领域词表、三条件轻量 ADR 与四分边界（零损合并自已退役 `shu-code-domain-adr`）

- **懒建 `GLOSSARY.md` 治跨端同义词漂移**：仅在首个业务术语敲定或出现同义词冲突时懒建（单上下文建仓根 `GLOSSARY.md`，多上下文建 `GLOSSARY-MAP.md`）；每条限 1–2 句写“它是什么”（**零实现细节，剔除通用编程词如 Timeout/Error**），必配 `_Avoid_` 禁用同义词列表（如禁止把 `attachment_id` 写成 `attach_id`），文内关联领域词加粗。
- **轻量 ADR 三条件严控与新建删旧**：仅当同时满足 **① 难逆（Hard to reverse）+ ② 无上下文令人困惑 + ③ 真实架构权衡** 三条件时才懒建 `docs/adr/000N-slug.md`（1–3 句讲清背景、决定与理由，必要时附 `Considered Options`）。**决策演进时写新 ADR（把旧方案与放弃原因记入 `Considered Options`）并删除旧 ADR**（Git 留史，仓内仅表达当下真相）。
- **多能力 `Capability Map` 与边界四分法对照表**：

| 产物 / 区域 | 适用边界 | 必填硬要素 | 反例（立即纠偏） |
| --- | --- | --- | --- |
| `Capability Map` | 单需求含多个可独立交付验证的能力 | 稳定 kebab-case `Module id`、职责、单向无环 `Depends on`、构建顺序（**互相依赖即合并为一模块**），签后按序写 `spec/SPEC-<id>.md` | 两模块互相依赖却硬拆；中途重命名 ID |
| `Spec Delta` | 修改**已发版** Spec 基线 | `Status`、变更目标、现状链接、新行为、含「不改变项」的成功标准、边界增量（发版后再回合正本升版） | 发版后直接手改旧 Spec 覆盖线上基线 |
| `Not yet specified` | 目标之内但问题尚不够锐利的模糊域 | 明确标出待探明点，随前沿推进毕业为决策票 | 未清雾前硬拆细粒度实施票 |
| `Out of Scope (Deferred)` | 明确不入本期（永不做或 V2 延后） | 一行写清“是什么 + 为何延后/排除” | 中途把新点子悄悄塞进 V1 正文 |

- **`G-spec-boundary` 门禁举证与豁免口径**：① **Spec 任务**在 `dao finish` 交 `evidence.G-spec-boundary`（Spec 标题版本号如 `V1`、三档 Boundaries `Always / Ask first / Never`、`Out of Scope (Deferred)`/`Not yet specified` 隔离及已发版 `Spec Delta` `Status: proposed -> implemented` 与「不改变项」）；② **纯领域边界/Capability-Map 任务（无 Spec）**交领域边界证据（模块边界、归属能力清单与外部依赖接口，**严禁编造 Spec 版本号或 Delta 字段**）；③ 仅既非 Spec 亦非领域边界/Capability-Map 任务可显式填 `waive.G-spec-boundary="N/A: 非Spec且非领域边界任务"` 放行，不影响无关工作。

## 做到什么算好

- 动码前摊牌假设、清假控件并经独立回合签收 Spec（`G-spec-approved`）；3 级细项、4 表（`G-four-tables-signed`）、边界门禁（`G-spec-boundary`）、词表与接口/TC 对齐，难点提前减法拍板，V1 零膨胀。

## 为什么成立

大项目最贵返工来自假设未摊牌、大标题跳步与同回合抢跑写码；五步锁入口可将 80% 返工消灭在画图期。

## 什么现象说明它可能错了

- 小修被拉走全套 3 级表与 4 表：违 `not_when`；写完 Spec 同回合出码或 3 级表写“按常规展示”：违 `G-spec-approved`，立打回。

## 来源与继承

- 挂 `dao-code-arch`，联动 `shu-code-e2e-penetration`、`shu-code-minimal-highperf`、`shu-code-protocol-contract`、`shu-code-state-decouple`（原 `shu-code-domain-adr` 核心机制已零损合入做法·四）。
