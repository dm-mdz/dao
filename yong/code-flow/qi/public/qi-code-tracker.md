---
id: qi-code-tracker
layer: 器
title: 项目分期问题单流转与双机同步工具（dao-code tracker / sync）
parent: [shu-code-tc-tracker]
uses: [qi-ti-dao-engine]
use_when: 通过 dao-code tracker CLI、本地 HTTP 壳或双机 mTLS sync 按分期查重、建单、流转四态状态机与登记复发单时
not_when: 撰写长期架构设计文档（用 qi-code-doc-review）或管理回归测试用例（用 qi-code-testcases）
problem_types: ["提单前未按分期全量查重", "复发单被错误合并吞单", "修复后未调用transition滞留OPEN", "跨分期stage_id错配污染封版池", "多机各自建野生台账不同步"]
preconditions:
  - 本机已安装统一 C11 单二进制 dao-code，并已配置 --data-dir（或环境变量 DAO_CODE_DATA_DIR）
  - 已明确目标项目代号（project_code）与目标分期（stage_id，状态 ACTIVE）
  - 多机协作时已按本机配置备妥 mTLS 证书（--cert / --key / --ca）用于 dao-code sync
lifecycle: 在用
version: 5
derived_from: 统一 C11 器层应用 dao-code（tracker/sync/http）；v3（DAO-061）；v4（DAO-105）/v6（DAO-191）齐口车次术语；v5（DAO-145）补齐 Bug 7 要素、kind=cr 必填门禁与 injected_stage/pce_summary
---
# qi-code-tracker 项目分期问题单流转与双机同步工具（dao-code tracker / sync）

## 原则

1. **按 `project_code` + `stage_id` 物理分片与双机 mTLS 同步**：台账物理隔离在 `projects/<project_code>/stages/<stage_id>/tracker.jsonl`，跨机协作一律经 `dao-code sync-serve` / `dao-code sync` 双向 mTLS 增量对账合并，严禁多机各自维护互不同步的野生文本清单。
2. **同轮查重、历史复发四要素与 `kind=cr` / Bug 7 要素结构化门禁**：同分期未关闭重复单默认返回冲突（`dedupe=true` 复用）；`kind` 支持 `bug|cr|feature|task`（默认 `bug`），支持 Bug 7 要素（`version_ref`/`repro_freq`/`env`/`actual`/`expected`，传 `strict_bug_fields=true` 强检全非空）；跨仓公共能力需求 `kind=cr` 无条件必填 `capability_scope` 与 `compat_impact`（缺项或 `patch` 清空均 HTTP `400` 拦回；绿地/未上线项目 `compat_impact="N/A"` 合法豁免）；已关（`CLOSED`）历史问题复发须以 `is_recurrence=true` 新开单并过四要素 409 强检（`origin_issue_key` 已 `CLOSED`、`why_recurred` 与 `root_cause_fix` 各 `≥ 8` 字、`regression_tc_key` 当期存在）。
3. **四态状态机禁跳级、逃逸阶段与 PCE 汇总**：禁止手改 JSONL；所有推进一律走 `dao-code tracker transition`（`OPEN → IN_REVIEW_QA → VERIFIED → CLOSED`，`reject` 退 `OPEN`），流转与关单支持确定性枚举 `injected_stage`（`S1|S2|S4|S5a|ENV`，非法返 400），`tracker list` 自动输出已关 P0/P1 Bug 纯整数 `pce_summary`。

## 执行清单

1. 核对目标 `project_code` 与 `stage_id` 存在且为 `ACTIVE`（多机协作前先跑一次 `dao-code sync` 拉平账本）
2. 建单前调用 `dao-code tracker list`（支持 `branch=<分支>`、`parent_issue_key=<父单号>` 过滤）按分期全量查重，明确区分「同轮未关重提」与「历史已关复发」
3. 属新缺陷、公共能力 CR 或历史复发时调用 `dao-code tracker create` 建单（`key=value` 语法，带 `kind=bug|cr|feature|task`、`branch`、可选 `parent_issue_key`、`severity`、`area`、`linked_tc_key`/`linked_doc_id`；严格缺陷补齐 7 要素传 `strict_bug_fields=true`；公共 `kind=cr` 必填 `capability_scope` 与 `compat_impact`（绿地可填 `N/A`）；复发单填满四要素）
4. 修复提交推仓后立即调用 `dao-code tracker transition action=submit_dev`（必填 `commit` 与 `note`）推进至 `IN_REVIEW_QA`
5. 独立 QA 复测通过后调用 `reporter_pass` 推进至 `VERIFIED`，发布/合入后调用 `mark_committed`（可选附 `injected_stage=S1|S2|S4|S5a|ENV`）关闭至 `CLOSED`（不通过用 `reject` + 必填 `note` 退回 `OPEN`）
6. 若属二次复发，同步向 `dao` 卡库登记问题记录（引 `issue_key` 与 `commit`）

## AI 做不到的

决定问题单是否允许带病延期到下一分期发版、强行豁免未闭 P1 单、以及跨分期归属争议的最终拍板，必须由用户决定。

## 做法

全量子动作、必填字段与 HTTP 路径一律以 `dao-code tracker -h` / `dao-code sync -h` 为唯一真相源（不在此抄写 `--help` 与长 JSON 样板）。本卡只保留入口路由与核心状态机门禁：

| 入口 | 适用场景 | 核心门禁与暗坑 |
| --- | --- | --- |
| `dao-code tracker`（默认 CLI） | 查重、建新单/CR/复发单、改元数据、推四态状态机 | `create`/`patch`/`list` 走 `key=value` 语法，支持 `kind`（`bug|cr|feature|task`）、Bug 7 要素（`strict_bug_fields=true` 强检）、`kind=cr` 必填 `capability_scope`+`compat_impact`（`N/A` 按需豁免、`patch` 禁清空）、`branch`/`parent_issue_key`、关单可选 `injected_stage`（`S1|S2|S4|S5a|ENV`）与 `list` 纯整数 `pce_summary`；四态禁跳级；`CLOSED` 禁 `patch`；复发单硬检四要素 409 拦回 |
| `dao-code sync` / `sync-serve` | 多机双向 mTLS 增量对账同步全部三账本 | 每车次开工前与合入前先同步；证书与密钥存仓外绝不入 Git |
| `dao-code serve` | 桌面端 Web UI 看板筛选与 HTTP `/api/issues` 流转 | 与 CLI 共用 `dc_call()` 校验逻辑；HTTP `/api/issues` 同样支持 `branch`（老单默认 `legacy`）和 `parent_issue_key` 的建单、修改与 query 过滤（`?branch=...&parent_issue_key=...`） |

```bash
dao-code tracker -h && dao-code sync -h   # 查全量子动作、必填字段与示例
```

## 做到什么算好

- 当期 `stage_id` 查询结果中 0 条滞留 `OPEN` 未指派单、0 条未过 `reporter_pass` 的未闭 P0/P1 单。
- 全部历史复发缺陷均独立成单并通过引擎四要素强检，且与 `dao` 问题记录对应。
- 多机经 `dao-code sync` 同步后两端台账零分叉、零丢事件。

## 为什么成立

多机多岗并行期间，若问题单散在聊天记录或本地文本里，很快就会漏修、滞留或跨期混杂。用带四态状态机、分期物理隔离、复发四要素硬检与双向 mTLS 同步的 `dao-code` 统一管起来，人机都能秒级对账。

## 什么现象说明它可能错了

- 不同机器各自读写本地台账却长期不跑 `dao-code sync` 导致视角割裂：应在每车次开工前与合入前纳入固定同步步骤。
- 开发者只把修复结果发在聊天里而不调用 `tracker transition action=submit_dev`：总控与 QA 合入前以 `dao-code tracker list` 状态为准，未走流转不予接收。

## 来源与继承

- 挂在 `shu-code-tc-tracker` 之下，引用 `qi-ti-dao-engine`。
- v2 全面对齐已投产的统一 C11 器层应用 `dao-code`（`yong/code-flow/qi/public/dao-code/`），统一四态状态机、复发四要素硬检与双机 mTLS 同步用法。
- v3（DAO-061）同步补齐 `dao-code tracker create/patch/list`（`key=value`）与 HTTP `/api/issues` 对 `branch`（老单默认 `legacy`）和 `parent_issue_key` 的建单、修改与按分支/父单过滤用法。
- v5（DAO-145）补齐 Bug 7 要素（含 `strict_bug_fields=true`）、`kind=cr` 必填 `capability_scope`+`compat_impact`（`N/A` 按需豁免）、关单可选 `injected_stage` 5 枚举与 `pce_summary` 纯整数汇总。
