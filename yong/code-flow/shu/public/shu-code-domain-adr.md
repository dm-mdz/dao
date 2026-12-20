---
id: shu-code-domain-adr
layer: 术
mode: 创新
title: 领域词表 GLOSSARY、三条件轻量 ADR、能力地图与 Spec 增量演进术
parent: [fa-code-deep-analysis]
uses: [shu-ti-agent-doc-craft]
gates: [G-spec-boundary]
roles: [架构]
use_when: 梳理跨端/多模块领域统一术语、记录不可逆架构权衡、拆分多独立能力地图、管控 Fog of War 或演进已发版 Spec 时
not_when: 仅阅读既有术语做局部单行修补、或无需拆多模块且无不可逆权衡的小改动
problem_types: ["跨端同义词漂移致字段口径打架", "ADR沦为流水账且旧决策过期不删", "单巨石Spec硬塞多个独立能力难拆难测", "发版后直接手改旧Spec污染已上线基线", "把探索期模糊域与明确不做项混为一谈"]
preconditions:
  - 已明确业务域范围与目标版本边界（新项目 V1 或已发版基线）
  - 具备仓库写权限以懒创建 GLOSSARY.md、docs/adr/ 与 spec/ 文档
  - 用户（架构师）可确认领域规范词、能力地图边界与 Spec Delta
lifecycle: 在用
version: 1
derived_from: 继承自 fa-code-deep-analysis；融合 mattpocock/skills domain-modeling（GLOSSARY+_Avoid_/3 条件 ADR/变更新建删旧）、wayfinder（Fog of War vs Out of Scope）、to-spec 与 addyosmani/agent-skills spec-driven-development（Capability Map / Spec Delta / Deferred）
---
# shu-code-domain-adr 领域词表、轻量 ADR、能力地图与 Spec 演进术

## 原则

1. **懒创建 `GLOSSARY.md` + `_Avoid_` 根治跨端同义词漂移**：单上下文在仓根建 `GLOSSARY.md`，多上下文建 `GLOSSARY-MAP.md` 指引各子上下文词表与关系，**首个术语敲定时才懒创建**。每条定义限 1–2 句写清「它是什么」（而非怎么实现），必配 `_Avoid_` 禁用同义词列表（专治 `attachment_id` vs `attach_id`、`Customer` vs `Account` 跨端漂移），文内关联词加粗（如 `**Order**`）；只收本项目特有领域词（剔除通用编程词），保持零实现细节；讨论中术语冲突或口述与代码矛盾当场挑明并原地更新。
2. **轻量 ADR 三条件严控，决策变更新建删旧**：仅当同时满足 **① 难逆（Hard to reverse）+ ② 无上下文令人困惑（Surprising without context）+ ③ 真实权衡（Real trade-off）** 三条件时，才懒建 `docs/adr/000N-slug.md`；正文 1–3 句讲清背景、决定与理由，仅在确有价值时附 `Considered Options` 与 `Consequences`。**决策演进时写新 ADR（把旧方案与放弃原因记入 Considered Options）并删除旧 ADR**（Git 留史，仓内文档始终只表达当下真相）。
3. **多能力先签 `Capability Map` 再分模块写 Spec**：当单个需求包含多个可独立交付验证的能力（各有消费者/数据、可单独裁切）时，写任何模块 Spec 前先交付 10 行 `Capability Map`（稳定 kebab-case `Module id` + 职责 + 单向无环 `Depends on` + 构建顺序；互相依赖即合并为一个模块），经用户拍板后按依赖序落 `spec/SPEC-<id>.md`，接口契约归提供方 Spec。
4. **版本显式分层：`Out of Scope (Deferred)` + `Spec Delta` 演进已发版基线**：Spec 标题标明版本（如 `— V1`）；当期不做的想法归入 `Out of Scope (Deferred)`（写清是什么及为何延后，中途冒出的新点子一律泊入此栏，绝不撑破当期）。已发版 Spec 迎来后续变更时，新建独立 **`Spec Delta`**（`Status: proposed → implemented`，只写变更目标、现状链接、新行为、含「不改变项」的成功标准与边界增量），经评审落地发版后再回合正本并升版。
5. **清晰区分 `Fog of War (Not yet specified)` 与 `Out of Scope`**：大型跨会话探索中，目标之内但尚不够锐利拆单的模糊区写入 `Not yet specified`（随前沿推进逐步毕业为明确决策票），目标之外则写入 `Out of Scope`（永不毕业）；原型阶段仅精简内联高信息密度片段（状态机/Schema/类型形），不贴易过时行号与大段演示码。

## 执行清单

1. 扫描讨论与跨端字段：首遇歧义或同义词冲突即懒建/更新 `GLOSSARY.md`（1–2 句定义 + `_Avoid_` + 加粗关联词 + 零实现细节）
2. 逐项用 ADR 三条件筛选架构拍板：全满足才懒建 `docs/adr/000N-slug.md`；若推翻旧决策则新建新 ADR 并删除旧 ADR
3. 判别多能力需求：命中多独立能力时先出无环 `Capability Map`（稳定 kebab-case ID + 构建顺序）交用户签收，再逐模块写 `spec/SPEC-<id>.md`
4. 为 Spec 标明版本号、三档 Boundaries（Always / Ask first / Never）、`Out of Scope (Deferred)` 与 `Open Questions`；已发版变更单写 `Spec Delta`
5. 跨会话大课题将未明晰项归入 `Not yet specified`、目标外项归入 `Out of Scope`，原型只内联精简状态机/Schema 片段，通过 `G-spec-boundary`

## AI 做不到的

裁定业务规范词的最终命名（如选 `Order` 还是 `Purchase`）、拍板多能力模块切分与 V1/V2 延后清单、决定不可逆架构权衡取舍，以及批准 `Capability Map` 与 `Spec Delta`，须由用户决定；AI 负责挑明术语矛盾、起草文档与维护当下单一真相。

## 做法

### 一、`GLOSSARY.md` 与轻量 ADR 精简模板

```markdown
<!-- GLOSSARY.md（零实现细节，只收领域词） -->
**Attachment**: 绑定到单条 **Message** 的用户上传媒体文件元数据与存储引用。
_Avoid_: file_item, attach, media_blob
```

```markdown
<!-- docs/adr/0001-sqlite-wal-single-writer.md（3 条件全满足才建） -->
# 核心账本采用 SQLite WAL 单写者队列

跨端本地核心需要零运维单文件存储且并发写入低频，决定用 SQLite WAL 配单写者串口而非嵌入服务端数据库，以换取崩溃可恢复与打包零外部依赖。

## Considered Options
- 独立 Postgres：并发强但桌面打包与运维成本过高。
```

### 二、`Capability Map`、`Spec Delta` 与边界四分法对照表

| 产物 / 区域 | 适用边界 | 必填硬要素 | 反例（立即纠偏） |
| --- | --- | --- | --- |
| `Capability Map` | 单需求含多个可独立交付能力 | 稳定 `Module id`、职责、无环 `Depends on`、构建顺序 | 两模块互相依赖却硬拆；中途重命名 ID |
| `Spec Delta` | 修改**已发版** Spec | `Status`、Objective、Current 链接、New、含不变项的 Success Criteria、Boundary Deltas | 发版后直接手改原 Spec 覆盖基线 |
| `Not yet specified` | 目标内但问题尚不够锐利 | 待探明的模糊域，随决策推进毕业 | 未清雾前硬拆细粒度实施票 |
| `Out of Scope (Deferred)` | 明确不入本期（永不做或 V2） | 一行写清“是什么 + 为何延后/排除” | 中途把新点子悄悄塞进 V1 正文 |

## 做到什么算好

- 领域术语全端统一、`GLOSSARY.md` 零实现细节且禁用词清晰，代码/Schema/UI 字段 0 同义词漂移。
- 仓内 ADR 100% 满足三条件且反映当下真相，0 过期僵尸 ADR。
- 多能力均先锁无环 `Capability Map`，V1 延后项与已发版增量均严格隔离（通过 `G-spec-boundary`）。

## 为什么成立

多端协作与长周期迭代中最隐蔽的熵增来自语言漂移、过期决策残留与范围悄悄膨胀；用极轻量的 `_Avoid_` 词表锁语言、用三条件新建删旧 ADR 锁“为什么”、用 Capability Map / Deferred / Spec Delta 锁边界，能以最小文档体积保住长期清晰度。

## 什么现象说明它可能错了

- `GLOSSARY.md` 写满函数名、表结构或通用词（如 Timeout/Error）：偏离领域本质，立即剥离实现细节与通用词。
- 实施中仍反复争论某项该不该在 V1 做：未在 Spec 明确 `Out of Scope (Deferred)` 或未把探索雾区与范围外拆开。

## 来源与继承

- 挂 `fa-code-deep-analysis` 下，引用 `shu-ti-agent-doc-craft`。
- v1（Wave B）：融合 `mattpocock/skills` `domain-modeling`/`wayfinder`/`to-spec` 与 `addyosmani/agent-skills` `spec-driven-development` 核心机制，落地词表、轻量 ADR、能力地图与 Spec Delta 规约。
