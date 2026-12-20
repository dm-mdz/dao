---
id: fa-code-deep-analysis
layer: 法
mode: 创新
title: 软件深析、三级拆解、四表穿透与 Spec 停回合拍板法
parent: [dao-code-arch]
uses: [shu-code-e2e-penetration, shu-code-domain-adr, shu-code-minimal-highperf, shu-code-protocol-contract, shu-code-state-decouple]
gates: [G-spec-approved, G-four-tables-signed]
use_when: 启动新分期、跨端大重构或复杂业务模块前，需摸底清旧账、摊牌隐含假设、拆透 3 级功能与 4 张硬思考表并锁 Spec 拍板时
not_when: 单一函数局部算法修正且不涉及旧账清理、多端入口归并、界面变动、领域边界或架构难点取舍时
problem_types: ["AI隐含假设未摊牌直接跳结论", "旧版假控件死代码原样抄进新项目", "按界面入口重复写N遍同业务", "写完Spec同回合抢跑写码", "缺少Deferred分层导致V1范围蔓延", "跨端接缝未穿透埋下隐性断路"]
preconditions:
  - 已拿到本分期目标、既有源码或历史问题单池（新项目为初始需求）
  - 已确认自有公共底座公开头文件清单与目标支持平台范围
  - 架构师（用户）可参与隐含假设确认、难点取舍拍板与 Spec 签收
lifecycle: 在用
version: 2
derived_from: 继承自 dao-code-arch；融合 Google Design Docs（Non-Goals / Alternatives）、Anthropic Explore→Plan、addyosmani spec-driven-development（Assumptions / Out of Scope Deferred / 停回合批审）与 BotFlow 3 级深析及 4 表穿透实战
---
# fa-code-deep-analysis 软件深析、三级拆解、四表穿透与 Spec 拍板法

## 原则

1. **先摊牌隐含假设，冲突缺失立即停问**：动笔写 Spec 前书面列出隐含假设（平台、存储、认证、兼容）交用户纠偏；Spec 与代码冲突或有缺口时停臆测，给带依据的 `A（推荐）/ B / C` 停问。
2. **先摸底盘存并统一语言，再合并多端拆透 3 级**：归类历史问题根因，清点假控件/重复入口/死代码定「保留/改造/新增/砍除」；术语歧义与多能力边界走 `shu-code-domain-adr`（`GLOSSARY` + `Capability Map` + ADR）；合并多端入口拆透 `1 级域 → 2 级模块 → 3 级验收细项`。
3. **跨端必签 4 表 + 具象图消歧**：跨端/UI 改版调用 `shu-code-e2e-penetration` 签齐 4 表（`G-four-tables-signed`）；老界面配局部红框放大图、新界面出草图、主链路画矢量流程图。
4. **难点减法 + `Out of Scope (Deferred)` 与 `Open Questions`**：高复杂度难点先砍 1% 伪需求再出 `A/B/C`；Spec 必含 `Out of Scope (Deferred)`（永不做/V2 延后）与 `Open Questions`；通用底座缺口先报确认再落底座配编译宏裁剪。
5. **写完 Spec 强制停回合待批（`G-spec-approved`）**：Spec 落盘后只交摘要与待决项，**立停回合等签收**；未获后续回合签批禁展开 WBS 或写码。

## 执行清单

1. 书面摊牌隐含假设请核对，发现现状冲突立停问 `A/B/C`
2. 归类历史根因、定假控件/死码去留，核自有底座头文件与目标平台定扩展与裁剪宏
3. 歧义词与多能力调 `shu-code-domain-adr` 懒建 `GLOSSARY`、`Capability Map` 与 ADR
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

| 3 级编号 | 归属模块 | 合并多端入口 | 字段与校验规则 | 空态与报错态 | 接口与独占表 | 动作标记 |
| --- | --- | --- | --- | --- | --- | --- |
| 如 `F-02-03` | 唯一模块名 | 桌面/手机/平板/CLI | 必填、范围、默认值、禁用条件 | 空文案、错误码、恢复动作 | `rpc_api` + 独占表 | 保留/改造/新增/砍除 |

### 三、难点放大与减法拍板四段汇报法

1. **难点在哪**：一句话说清并发冲突、状态分叉或跨端不一致的爆炸点。
2. **先做减法**：明确砍掉或泊入 `Out of Scope (Deferred)` 的低频伪需求。
3. **A（推荐）/ B / C 对比**：量化改动面、维护风险与能力边界。
4. **验证手段**：写明拍板后由哪类自动化/真机实测锁死边界。

## 做到什么算好

- 动码前摊牌假设、清假控件并经独立回合签收 Spec（`G-spec-approved`）；3 级细项、4 表（`G-four-tables-signed`）、词表与接口/TC 对齐，难点提前减法拍板，V1 零膨胀。

## 为什么成立

大项目最贵返工来自假设未摊牌、大标题跳步与同回合抢跑写码；五步锁入口可将 80% 返工消灭在画图期。

## 什么现象说明它可能错了

- 小修被拉走全套 3 级表与 4 表：违 `not_when`；写完 Spec 同回合出码或 3 级表写“按常规展示”：违 `G-spec-approved`，立打回。

## 来源与继承

- 挂 `dao-code-arch`，联动 `shu-code-e2e-penetration`、`shu-code-domain-adr`、`shu-code-minimal-highperf`、`shu-code-protocol-contract`、`shu-code-state-decouple`。
