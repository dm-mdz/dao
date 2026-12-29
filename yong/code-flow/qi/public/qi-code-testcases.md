---
id: qi-code-testcases
layer: 器
title: 项目分期测试用例评审与实证回归工具（dao-code tc / verify）
parent: [shu-code-tc-tracker]
uses: []
roles: [测试, 质检]
use_when: 按项目与分期编写测试用例、走 DRAFT→IN_REVIEW→APPROVED 评审、创建回归轮次、填报带 SHA-256 文件实证的结果或跑外部门禁 verify 时
not_when: 编写底层代码单元测试断言（用 ctest / vitest / flutter test；外部门禁结果可经 dao-code verify 汇总）
problem_types: ["未评审用例被拉入回归凑数", "PASS或FAIL不填实测证据", "回归FAIL漏挂问题单号", "证据文件路径造假无校验和"]
preconditions:
  - 本机已安装统一 C11 单二进制 dao-code，并已配置 --data-dir（或环境变量 DAO_CODE_DATA_DIR）
  - 目标项目（project_code）与分期（stage_id，状态 ACTIVE）已在 dao-code scope 中建立且对应规格文档已归档
  - 明确用例编写、评审批准与回归执行角色分工（通过 --actor 隔离身份）
lifecycle: 在用
version: 4
derived_from: 统一 C11 器层应用 dao-code（src/mod/code_tc.c、code_gate.c 与 code_http.c）；v4（DAO-145）补齐建用例 6 要素非空门禁、test_kind/req_id 与纯整数负向占比报告
---
# qi-code-testcases 项目分期测试用例评审与实证回归工具（dao-code tc / verify）

## 原则

1. **建用例 6 要素非空强门禁，先评审 `APPROVED` 再入轮次**：`dao-code tc create` 硬拦缺失或纯空白的 `title`/`priority`（`P0..P3`）/`preconditions`/`steps`/`expected`（缺项 HTTP `400` 拒收），并支持确定性枚举 `test_kind`（`positive|negative|boundary|fault|scenario`，缺省默认 `positive`）与可选 `req_id`；`tc.list`/`tc.run_*` 自动附纯整数 `test_kind_summary`（负向/边界/故障占比参考，不硬拦冒烟轮次）；用例严格走 `DRAFT → IN_REVIEW → APPROVED | REJECTED` 状态机，`tc run_create` 仅放行 `APPROVED` 用例。
2. **实证文件锁外 SHA-256 强校验（缺文件 400 拒收）**：调用 `dao-code tc result_record` 填报 `PASS` / `FAIL` 时，必填 `evidence_summary` 与 `evidence_paths`（至少 1 个真实可读文件）；引擎自动计算每个文件 SHA-256 前 12 位（`sha12`）落账，空证据或文件不存在直接拒收。
3. **`FAIL` 强制同锁联动问题单**：任何 `FAIL` 结果在填报时必须绑定已存在的 `linked_issue_key`，或传 `auto_file_issue=true` 由引擎在同分期锁内自动查重并向 `dao-code tracker` 建单联动，杜绝失败用例无人跟进。
4. **外部门禁统一经 `dao-code verify` 出证**：编译、单测、静态检查等命令级门禁可通过 `dao-code verify` 统一调度，自动产出 JSON 门禁报告与全部产物 64 位 `sha256` 指纹，直接作为 `evidence_paths` 实证文件回填。

## 执行清单

1. 确认 `project_code` 与 `stage_id` 已建立且为 `ACTIVE`（`dao-code scope stage_list`）
2. 基于已归档 PRD/HLD/LLD/ICD 调用 `dao-code tc create` 编写用例，填齐 6 要素（编号/标题/优先级/前置条件/步骤/预期结果），标注 `test_kind` 与可选 `req_id`/`linked_doc_id`
3. 由独立评审角色带 `--actor <reviewer>` 调用 `dao-code tc review` 将合格用例推进至 `APPROVED`（不合格置 `REJECTED` 并写明 `review_note`）
4. 调用 `dao-code tc run_create` 仅拉入本分期 `APPROVED` 用例创建回归轮次
5. 逐条实跑（必要时先跑 `dao-code verify --report-out <path>` 生成门禁实证），调用 `dao-code tc result_record` 填入结果与 `evidence_paths`；凡 `FAIL` 必填 `linked_issue_key` 或 `auto_file_issue=true`

## AI 做不到的

高风险实机回归结果（如真机手感、系统安全弹窗体验）的最终放行，以及是否允许个别 P2 用例跳过或延期，必须由 QA 负责人与用户确认。

## 做法

全量子动作与字段以 `dao-code tc -h` / `dao-code verify -h` 为唯一真相源（不在此抄写 `--help` 与 HTTP 路由表）。本卡只保留入口路由与硬门禁约束：

| 入口 | 适用场景 | 核心门禁与边界 |
| --- | --- | --- |
| `dao-code tc`（默认 CLI） | 建用例、独立评审、建回归轮次、填报实证结果 | `create` 强制 6 要素非空与合法 `priority`/`test_kind`（缺项 **400 拦回**）；`list`/`run_*` 输出纯整数 `test_kind_summary`；`run_create` 仅放行 `APPROVED` 用例；`PASS/FAIL` 必填真实可读 `evidence_paths`（自动算 `sha12`）；`FAIL` 必绑 `linked_issue_key` 或 `auto_file_issue=true` |
| `dao-code verify` | 跑编译/单测/静态门禁并输出带 `sha256` JSON 报告 | 任一命令失败或 `--out` 产物缺失即非 0 退出；报告路径可直接作 `evidence_paths` |
| `dao-code serve` | 桌面端 Web UI 人工审阅用例与查看通过率 | 与 CLI 共享 `dc_call()` 校验逻辑 |
| `ctest`/`vitest`/`flutter test` | 高频开发期代码级单测 | 经 `dao-code verify` 汇总，不逐条手抄进 `dao-code tc` |

```bash
dao-code tc -h && dao-code verify -h   # 查全量子动作、必填字段与示例
```

## 做到什么算好

- 本分期回归轮次内 100% 用例为 `APPROVED` 状态、100% `PASS/FAIL` 带有真实存在且已算 `sha12` 的实证文件、100% `FAIL` 已绑定真实 `dao-code tracker` 问题单号。
- CLI 与本地 HTTP 壳均走同一套 C11 `dc_call()` 引擎，校验行为 100% 等价且跨平台零外部运行时依赖。

## 为什么成立

把「先评审再执行」「实证文件存在性 + SHA-256 校验」与「FAIL 必须同锁挂问题单」做成单一 C11 引擎硬校验，比任何口头提醒都更能防止回归测试凑数走过场。

## 什么现象说明它可能错了

- 把纯函数级底层单元测试逐条手抄进 `dao-code tc` 导致维护负担过重：底层单测归 CI / `dao-code verify` 自动化跑，`dao-code tc` 聚焦需求/契约/真机端到端分期验收用例。

## 来源与继承

- 挂在 `shu-code-tc-tracker` 与 `shu-code-cli-multidevice-qa` 之下（v3 补齐 CLI 与多端真机验收术卡到器层的正式挂接，避免选卡时器层被跳过）。
- v2 全面对齐已投产的统一 C11 器层应用 `dao-code`（`yong/code-flow/qi/public/dao-code/`），补齐 `tc` / `verify` CLI 子命令、SHA-256 文件实证与 `FAIL` 自动挂单联动。
- v4（DAO-145）补齐 `tc create` 6 要素非空 400 门禁、`test_kind` 5 枚举与 `req_id`、以及 `tc.list`/`tc.run_*` 纯整数 `test_kind_summary` 统计摘要。
