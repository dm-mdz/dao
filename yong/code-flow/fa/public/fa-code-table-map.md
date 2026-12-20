---
id: fa-code-table-map
layer: 法
title: 研发流台账与三件套双向索引映射法
parent: [dao-code-lifecycle]
uses: [shu-code-doc-archive, shu-code-tc-tracker]
use_when: 需要把 dao 卡片选卡、回填、问题记录与文档/测试例/问题单三件套台账建立唯一索引，或检查阶段关口留痕时
not_when: 仅查阅某张底层技术术卡或器卡的代码实现细节时
problem_types: ["同一事实抄写四份很快漂移", "dao改卡查不到原始问题单证据", "阶段关口漏填或无双向索引", "收官时三件套与dao记录对不上账"]
preconditions:
  - 已明确本项目所属流为 code-flow 且启用了 dao 引擎记录
  - 项目已在文档、测试例、问题单三件套中建立对应项目代号与分期
  - 各岗位遵守以编号互引、不重复复制正文的约定
lifecycle: 在用
version: 2
derived_from: 视频流台账映射法思想；dao-code-flow 四页签一体化台账设计；原研发流台账映射法充实重建
---
# fa-code-table-map 研发流台账与三件套双向索引映射法

## 原则

1. **一处落账，双向互引，绝不双抄**：规则与经验进化留在 `dao` 卡库与记录里；需求/设计基线留在 `dao-code doc`；回归执行留证留在 `dao-code tc`；缺陷与复发流转留在 `dao-code tracker`（配 `dao-code verify` 出证）。彼此之间只用唯一编号（`doc_id` / `tc_key` / `issue_key` / `task_id` / `commit`）互相引用，严禁把长正文复制粘贴到多处。
2. **阶段关口硬绑定一手台账**：S0–S7 每个阶段关口过关，必须指向对应台账里的真实编号与状态（如归档快照 ID、回归轮次 ID、问题单清零查询结果、`dao export` 大表），口头说明不算过关。
3. **问题等级与反向张力直通 `dao`**：凡在三件套中暴露的中级/严重设计或流程缺陷、尤其是复发问题单，必须在 `dao` 登记问题记录并写上原 `issue_key` 与 `commit`，驱动卡片打分与修订。
4. **交付前做一次总账对账**：分期收官前由总控与独立 QA 对照「四账合一清单」查漏填、查悬空引用、查未闭单，再交用户验收。

## 执行清单

1. 开期时在 `dao` 任务记录与三件套台账中统一项目代号与 `stage_id` 口径
2. 文档归档后将归档版本 ID 写入关联测试例（`linked_doc_id`），不抄写规格全文
3. 回归轮次出现 `FAIL` 时在问题单回填 `linked_tc_key`，并在用例执行结果回填 `linked_issue_key`
4. 推动 `dao` 起草改卡或记问题时，必填对应问题单号（`PROJ-xxx`）、测试轮次号或 commit SHA 作为证据锚点
5. 阶段切换与分期收官时执行 `dao export` 对照三件套核查：0 漏填任务、0 未归档核心文档、0 未闭 P0/P1 单

## AI 做不到的

跨项目历史台账的保留年限、归档清理策略、以及是否豁免某条未闭低级台账项放行，由用户最终拍板。

## 做法

### 一、研发流「四账合一」职责与编号映射表

| 账本 | 承载工具 | 唯一权威内容 | 对外暴露的主键 | 关联引用字段 |
| --- | --- | --- | --- | --- |
| 规则与进化账 | `dao`（CLI/MCP/卡片墙） | 选卡链、执行清单勾选、效果分、问题归因、改卡草稿与变更汇报 | `card_id` / `task_id` / `draft_id` | 证据字段引 `PROJ-xxx`、`TC-xxx`、`commit` |
| 规格基线账 | `dao-code doc` | SOW/PRD/HLD/LLD 划词批注与不可变归档快照 | `doc_id` / `archive_ver` | 关联分期 `stage_id` |
| 实证回归账 | `dao-code tc` | APPROVED 用例定义、回归轮次、每条实测证据 | `tc_key` / `run_id` | `linked_doc_id`、`linked_issue_key` |
| 缺陷闭环账 | `dao-code tracker` | 问题单全生命周期、流转审计、复发四要素 | `issue_key`（如 `PROJ-123`） | `stage_id`、`linked_doc_id`、`linked_tc_key`、复发关联原单号 |

### 二、阶段复查与 S7 总账对账动作

- **S1–S2 关口核账**：查 `dao-code doc` 当期核心文档 `open_threads == 0` 且已生成 `ARCHIVED` 快照。
- **S3 关口核账**：查 `dao-code tc` 当期 P0/P1 用例全为 `APPROVED` 且均绑定了 `linked_doc_id`。
- **S5 关口核账**：查 `dao-code tc` 最新回归轮次无无证 `PASS`、全部 `FAIL` 已绑定 `dao-code tracker` 问题单；查 `dao-code tracker` 当期 P0/P1 全为独立验收关闭状态，并附 `dao-code verify` 独立出证。
- **S7 收官核账**：执行 `dao --root <DAO_ROOT> --flow code-flow export episode=<分期>` 与 `report kind=变更 episode=<分期>`，确保所有复发单与红队中/重发现均已产生对应的 `dao` 问题记录或改卡变更汇报。

## 做到什么算好

- 任意一条 `dao` 改卡草稿或变更汇报，30 秒内可顺着编号追到原始 `PROJ-xxx` 问题单、回归轮次实测截图、Git commit 与归档规格文档。
- 任意一条 `PROJ-xxx` 问题单均可反查关联的测试例 `TC-xxx` 与规范基线，零孤立失联记录。
- 全期零手工重复抄写四份长表格的低效劳动。

## 为什么成立

软件研发同时需要「管项目交付的工程三件套」和「管经验沉淀进化的 `dao` 卡库」；如果合二为一会让 `dao` 沦为笨重工单系统，如果彻底割裂又会导致改卡无证据、复发不进化。用轻量主键双向索引把四本账串起来，各司其职且全程可审计。

## 什么现象说明它可能错了

- 岗位每次提交小改动都要手工在 4 个界面来回复制粘贴大段文字：索引设计过重，应坚持只填编号不抄正文，或补脚本自动回填关联号。
- 审计时发现大量 `linked_tc_key` / `issue_key` 指向已删或写错的编号：说明缺少写入前存在性校验，应在工具或收官脚本里补一致性核对。

## 来源与继承

- 挂在 `dao-code-lifecycle` 之下，引用 `shu-code-doc-archive` 与 `shu-code-tc-tracker`。
- 继承原视频流台账映射法的「按阶段查账、一处存真」思想，以 `fa-code-table-map` 独立编号适配映射至 `dao-code-flow` 四页签研发台账体系（避免与视频流同名卡冲突）。
