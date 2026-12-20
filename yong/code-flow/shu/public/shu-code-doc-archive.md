---
id: shu-code-doc-archive
layer: 术
title: SOW/PRD/HLD/LLD 划词评审、未闭批注清零与基线归档实操
parent: [fa-code-stage-doc]
uses: [qi-code-doc-review]
roles: [架构]
use_when: 对项目受控文档目录下的 SOW、PRD、HLD、LLD 执行分期归类、划词评审、清理批注与不可变快照归档时
not_when: 修改源代码、编写代码注释或流转缺陷问题单时
problem_types: ["评审意见散落聊天丢失", "带着OPEN批注强行定稿", "文档被直接改写覆盖历史基线", "旧批注锚点漂移找不到原文位置"]
preconditions:
  - 文档位于项目受控文档目录（如 docx/*.md）且已绑定对应项目与分期
  - dao-code doc（CLI 或 serve HTTP 服务）可正常访问
  - 明确本次评审参与角色与归档审批人
lifecycle: 在用
version: 2
derived_from: 多端桌面/移动研发项目 P1 文档归档评审改造；原 shu-code-doc-archive 充实重建
---
# shu-code-doc-archive SOW/PRD/HLD/LLD 划词评审、未闭批注清零与基线归档实操

## 原则

1. **先分期分类，再启评审**：每份受控文档先通过归类接口绑定正确的分期（`stage_id`）与类型（`SOW` / `PRD` / `HLD` / `LLD` / `OTHER`），严禁无分期裸审。
2. **原文划词留痕，改文同步重绑锚点**：评审意见一律落为锚定具体原文片段的 `thread`，作者修订正文后如导致行号或上下文漂移，及时执行 `rebind` 重绑锚点，保证评审上下文不断裂。
3. **未闭批注 409 硬阻断，逐条关闭才准归档**：利用工具后端对 `open_threads > 0` 返回 `HTTP 409` 的强门禁，严禁私自改库或跳过批注直接归档；每条 `RESOLVED` 必须对应明确回复与正文落地。
4. **归档只读不可变，变更走升版**：调用归档生成带时间戳与校验和的只读版本快照，并将归档 ID 回填给 `dao-code tc` 与阶段交接文件；后续改动升版新审，绝不修改历史归档文件。

## 执行清单

1. 核对目标 Markdown 文档已置于项目受控目录（如 `docx/`）并确认分期存在
2. 在 `dao-code doc` 为文档扫描/分类打标（`scan`/`classify`：分期 + `SOW/PRD/HLD/LLD`）并从 `DRAFT` 推进至 `IN_REVIEW`
3. 组织架构、研发、QA 与用户对正文划词建批注（`dao-code doc thread_open` / `POST /api/threads`）并逐条回复修改
4. 正文修订后如存在锚点偏移执行重绑（`dao-code doc anchor_rebind` / `POST /api/anchors/:id/rebind`），逐条确认解决（`status = RESOLVED`）
5. 查询并确认 `OPEN` 批注数为 `0`，推进文档生命周期至 `APPROVED`
6. 执行归档生成不可变快照（`dao-code doc archive` / `POST /api/docs/archive`），记录归档版本供 S3 测试例与 S4 开发引用

## AI 做不到的

涉及 SOW 范围缩减、PRD 核心业务取舍或与用户批注直接冲突的条款，必须由用户本人确认回复并同意关闭批注，AI 不得代用户把用户的质疑点成 `RESOLVED`。

## 做法

### 一、四步状态流转与门禁检查表

| 阶段动作 | 对应生命周期 | 必备前置条件 | 失败拦截点 |
| --- | --- | --- | --- |
| 1. 建分期与文档打标 | `DRAFT` | 文档在受控目录内，明确 `SOW/PRD/HLD/LLD` | 未绑定项目根或目录越界 |
| 2. 发起划词评审 | `DRAFT → IN_REVIEW` | 作者完成结构与自查，逻辑完整 | 仍在大块空白草稿态 |
| 3. 清零批注并批准 | `IN_REVIEW → APPROVED` | 所有批注均已实质回应并改为 `RESOLVED` | 存在任意 `OPEN` 批注 |
| 4. 生成不可变基线 | `APPROVED → ARCHIVED` | `open_threads == 0` 且已确认终稿 | 工具硬拦截返回 `HTTP 409` |

### 二、实操配合要点

- 具体 UI 操作与 `curl` HTTP API 模板（`/api/stages`、`/api/docs/classify`、`/api/docs/lifecycle`、`/api/threads`、`/api/docs/archive`）统一见下挂器卡 `qi-code-doc-review`。
- 涉及用户审阅的大型方案，若不方便在 Markdown 源码里看交互布局，先配合 `fa-code-design-review` 提供本地 `.html` 交互原型确认，再将确认结论写回 PRD 归档。

## 做到什么算好

- 归档文档状态为 `ARCHIVED`，`GET /api/docs/archives` 可查到带时间戳与校验和的只读快照，且 `OPEN` 批注严格为 `0`。
- S3 编写的每条 P0/P1 测试例都能准确关联到对应归档文档 ID，多端开发零「需求口径不一致」扯皮。

## 为什么成立

群聊评审的最大问题是「口头说好改了，最后没人知道哪一版是定稿，也没人核对 15 条意见到底改全没有」。通过行级划词批注 + `HTTP 409` 清零门禁 + 只读快照，把评审闭环变成不可绕过的机器事实。

## 什么现象说明它可能错了

- 临时会议纪要或单次排查草稿也被硬拉进 `SOW/PRD` 归档审批流拖慢节奏：杂项文档标为 `OTHER` 即可，不强行阻塞主线。
- 评审人为了尽快归档，不核对正文有没有真改就一键全点 `RESOLVED`：总控与独立 QA 在归档前需抽查高优先级批注的原文改动。

## 来源与继承

- 挂在 `fa-code-stage-doc` 之下，下挂 `qi-code-doc-review`。
- 充实重建自原 `shu-code-doc-archive` v1，补齐四步流转门禁、锚点重绑与用户批注不可代关红线。
