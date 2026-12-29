---
id: shu-code-tc-tracker
layer: 术
title: 分期测试用例评审留证与问题单流转/复发四要素实操
parent: [fa-code-testcase-issue]
uses: [qi-code-testcases, qi-code-tracker]
roles: [测试, 质检]
use_when: 组织分期测试用例评审、创建回归轮次并记录实测证据、建问题单/流转状态/处置二次复发缺陷时
not_when: 编写代码级自动化单元测试断言（直接在代码仓跑 vitest/ctest）
problem_types: ["测试失败漏建问题单", "问题单关了但没补回归用例", "复发单被去重关掉掩盖根因", "问题单滞留IN_DEV长期不闭环", "跨分期单据混在一起统计失真"]
preconditions:
  - 目标项目与分期（stage_id）在 dao-code tc 与 dao-code tracker 中均已建立
  - 待执行回归的测试用例已完成评审并处于 APPROVED 状态
  - 明确开发、提单方与独立 QA 三方状态流转角色分工
lifecycle: 在用
version: 3
derived_from: 多端桌面/移动研发项目三件套联动与问题单铁律；v3（DAO-145）对齐 TC 6 要素/test_kind 枚举、Bug 7 要素/公共 CR 4 要素与 P0/P1 关单 injected_stage 逃逸归因
---
# shu-code-tc-tracker 分期测试用例评审留证与问题单流转/复发四要素实操

## 原则

1. **用例先审后跑，结果无证拒收**：用例必须走 `DRAFT → IN_REVIEW → APPROVED`（驳回必填意见），仅 `APPROVED` 用例可建回归轮次；每条 `PASS`/`FAIL` 必须填写真实证据（命令输出、日志、`turn_id` 或实机截图路径），后端强校验空证据返回 400。
2. **测试例与问题单双向互引**：回归轮次任一 `FAIL` 必须建/关问题单并把 `issue_key` 回填到该用例结果（`linked_issue_key`）；每修复一条 P0/P1 问题单必须补齐或更新对应测试例并在问题单回填 `linked_tc_key`。
3. **建单先查重，但复发绝不吞单**：
   - 同轮次发现同一未关缺陷：合并补充复现环境到已有未关单，严禁一单塞多个无关根因；
   - **已关闭/已修过的历史缺陷再次复发：绝不标重复关闭！必须新建独立问题单 + 强关联历史单号（如 `复发关联：PROJ-xxx`）+ 写齐复发四要素 + 同步登记 `dao` 问题推动升级门禁**。
4. **状态机及时闭环，严禁滞留 `IN_DEV`**：单据建立后及时指派；修复提交推仓后按状态机及时推进 `submit_dev → reporter_pass → mark_committed`，由独立 QA 或提单方实测关闭，严禁开发自审自关。
5. **结构化字段与逃逸阶段归因（确定性枚举，零猜词）**：
   - **TC 字段与占比**：建 TC 核验 6 要素非空（编号/标题/优先级/前置/步骤/可量化预期），标明确定性枚举 `test_kind=positive|negative|boundary|fault|scenario` 与可选 `req_id`（关联 `SR/AR`）；轮次汇总核对负向/边界/故障占比 `>= 40%`（单点文案小修豁免）。
   - **Bug 7 要素与公共 CR 4 要素**：建 Bug 核齐标题/版本/频率/环境/步骤/实际 vs 预期/证据（严重度引 `fa-ti-judge`）；跨仓公共平台需求单（`kind=cr`）核齐通用多调用方价值、零调用方私活抽象、`Given-When-Then` 与按需兼容影响。
   - **缺陷逃逸相含率标签（`M-6`）**：关闭 P0/P1 Bug 时补 1 个确定性枚举 **`injected_stage=S1|S2|S4|S5a|ENV`**（需求/设计/编码/集成/环境；P2/P3 可选），供 `fa-code-macro-qa-audit` 统计阶段相含率并反哺前置门禁（禁写长篇事后检讨）。

## 执行清单

1. 按归档规格文档在目标分期编写测试例，提交评审并由独立角色批准至 `APPROVED`
2. 仅选 `APPROVED` 用例创建本分期回归轮次，逐条实跑并填入一手实测证据
3. 遇到 `FAIL` 或新发现缺陷先全量查询 `dao-code tracker`：同轮未关则归并证据，属历史复发则**新开单 + 强关联原单 + 填齐复发四要素**
4. 新建问题单严格核对 `stage_id` 与阶段前缀（二期补充单与三期规划单严守边界），并双向回填 `linked_tc_key` / `linked_issue_key` / `linked_doc_id`
5. 开发修复并推仓后立即提交 `submit_dev`（附 commit SHA 与验证说明），转独立 QA 实测通过后流转关闭
6. 凡属二次复发或中级以上漏洞，同步在 `dao` 登记问题记录并补齐自动化回归测试防第 3 次复发

## AI 做不到的

线上偶发不可复现缺陷是否降级关闭、已知 P2/P3 问题单是否延期到下一分期发版、以及跨分期归属存在争议时的最终裁定，必须由 QA 负责人与用户确认。

## 做法

### 一、问题单标准状态机流转表

| 当前状态 | 动作（`action`） | 触发角色 | 必填凭据 | 目标状态 |
| --- | --- | --- | --- | --- |
| `NEW` | 指派开发（`assign` / `PATCH`） | 总控 / QA | `assignee_id`、`stage_id`、`severity` | `IN_DEV` |
| `IN_DEV` | 开发提交修复（`submit_dev`） | 开发岗 | 修复 commit SHA、改动说明、本地自测结果 | `DEV_FIXED` / 待验 |
| 待验 | 提单方/独立 QA 实测通过（`reporter_pass`） | 独立 QA / 提单方 | 本回合真实复测证据（命令/截图/轮次号） | 待入库/验收通过 |
| 验收通过 | 标记已合入归档（`mark_committed`） | 发布 / 总控 | 主分支合入 commit SHA / 封版标签 + P0/P1 Bug 标 `injected_stage=S1\|S2\|S4\|S5a\|ENV` | `CLOSED` |
| 待验 | 复测未通过打回（`reject`） | 独立 QA | 失败现场日志/截图（第 3 次退回停下报用户） | `IN_DEV` |

### 二、复发问题单正文强制模板

```markdown
- **复发关联**：历史原单 `PROJ-xxx`（曾于 commit `<sha>` 宣称修复并关闭）
- **① 复发场景**：<平台、版本、操作步骤、实际观测错误与证据路径>
- **② 漏洞层级**：<道/法/术/器哪一层漏洞一直未根治，为什么上次修复没拦住>
- **③ 责任岗位与环节**：<开发/门禁/合入/测试哪一环漏过>
- **④ 根治方案与回流**：<本次根因修法 + 新增自动化门禁/用例编号 + 计划更新的 dao 卡 ID>
```

### 三、工具器卡索引

- `dao-code tracker` CLI / HTTP 查询、建单与状态流转模板 → `qi-code-tracker`。
- `dao-code tc` 用例评审、建轮次与结果回填操作 → `qi-code-testcases`。

## 做到什么算好

- 本分期回归轮次中 100% `FAIL` 已绑定问题单、100% `PASS` 带有真实可复核证据。
- `dao-code tracker` 按 `stage_id` 查询当期 P0/P1 未闭单数为 `0`，无滞留 `IN_DEV` 僵尸单。
- 全部复发缺陷均独立建单、强关联原单、四要素完整，且已回流生成新的回归用例或自动化门禁。

## 为什么成立

多端跨设备对话路由回归（`TC-01..TC-08`）正是靠「APPROVED 用例 + 实测证据 + FAIL 联动建单」精准抓出 15s 远端租约误回收缺陷；而拒绝复发吞单 + 四要素回流，能把单次救火变成永久防线。

## 什么现象说明它可能错了

- 极轻微单字错别字也单开全套回归轮次走半小时：轻量文字小修可合入当期冒烟回归轮次，无需为单字重开重型轮次。
- 问题单批量停在 `IN_DEV` 却在群里说「其实上周就推完了」：说明未执行 `submit_dev → reporter_pass → mark_committed` 纪律，需在交回验收线强制检查单据状态。

## 来源与继承

- 挂在 `fa-code-testcase-issue` 之下，下挂 `qi-code-testcases` 与 `qi-code-tracker`。
- 纠偏充实自原 `shu-code-tc-tracker` v1，补齐状态机流转表、复发四要素强制模板与严禁去重吞单纪律。
