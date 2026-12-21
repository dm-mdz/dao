---
id: fa-code-branch-issue-merge
layer: 法
mode: 固定
title: 权威提单、分支演进与 Commit/合入硬门禁法
parent: [dao-code-lifecycle]
uses: [shu-code-worktree-merge, shu-code-tc-tracker]
use_when: 立项拉支、项目升级换代、进入测试期登记/流转问题单、提交 Commit 或向私有 Git 远端主干合入前
not_when: 不进入团队仓库的一次性个人临时验证脚本
problem_types: ["本地md替代权威问题单", "feature与bug混用或一单多题", "开发自测关单", "合入缺5项资料或无Docs-Map", "大换代覆写老分支", "提交缺单号表头", "升级修Bug发版前漏扫运行日志"]
preconditions:
  - 已在 TRACKER_HUB_URL（dao vars 读取）或 dao-code tracker 建项目与分期
  - 仓库用 Git / 私有 Git 远端并已装 .githooks/{commit-msg,pre-push}
  - 各岗用专属角色账号建单流转
lifecycle: 在用
version: 7
derived_from: 统一提单与 Git 分支合入规范；v2–v6（DAO-061/067/100）定分支隔离、日志轻扫、两分支分层与 5 步双关；v7（DAO-101）升级固定工作区不可变快照清单交接即释放与 Step 5 真快进判定
---
# fa-code-branch-issue-merge 权威提单、分支演进与 Commit/合入硬门禁法

## 原则

1. **权威服务唯一入口**：需求与问题单全录 `TRACKER_HUB_URL`（`dao vars`）或 `dao-code tracker`，**严禁本地 Markdown、表格或聊天替代**。
2. **二分单据、前缀/分支隔离与一题一单**：仅分 `feature`/`bug`，按体系前缀（如 `PROJ-`/`DAO-`/`DM-`）禁混提治理或底座；单号全局递增 `<PROJ>-<NUM>`（禁分支名入前缀），以 `branch` 与 `parent_issue_key` 隔离主线/分支单（老单默认 `legacy`）；测试期停总需求单，切 `bug` 单一题一单。
3. **专属账号与责任人必填**：各岗用专属账号调接口，自动记 `reporter_id` 与 `audit_log[].actor_id`，必填 `assignee_id`、`qa_assignee_id`。
4. **四步闭环 + 提单人复测 + QA 过筛**：守 **`NEW → IN_DEV → REPORTER_VERIFY → READY_TO_COMMIT → COMMITTED`**，提单人复测放行（禁开发自关），验收前独立 QA 全量过筛。
5. **两分支分层、5 步双关不可变快照接力与 Hook 硬拦**：大换代废老支先打只读 `git tag`；多研发私有仓采用**两分支分层**——经项目/分期一次性授权开启 `dev_branch_ci_push` 后，`<dev-branch>` 保持随时可编与功能独立，单功能点严守 **5 步双关+快照接力**（① 开干前拉最新 `origin/<dev-branch>` 非 `main` 进固定工作区 → ② 工作区内开发编过、严禁提前合 `<dev-branch>` → ③ 二次拉最新解冲突编过，提交 `<commit_sha>` 过 `dao-code verify` 导出 `build/` 外不可变快照清单（`<commit_sha>` + 产物 `sha256` + 回执）后**立刻原地切下一独立模块** → ④ **独立 QC（只读实时 `merge-base --is-ancestor origin/<dev-branch> <commit_sha>` + 验 `sha256`）PASS + 独立 QA（审 `diff ...<commit_sha>`）PASS** 双关缺一不可 → ⑤ 双关全过后真快进直推 `<commit_sha>:<dev-branch>`，否则 `stash→switch→rebase` 重验推；未授权仅本地 commit）；**`main` 与公网开源 100% 维持全量 L2b/L3 回归 + 独立 QA 终审 `PASS` + 逐次用户明批推送，研发永久禁直推**。Commit 带单号与结构化表头由 `.githooks/{commit-msg,pre-push}` 硬拦。
6. **升级/修 Bug/发版前轻扫维护日志（反一刀切边界）**：升级、修 Bug 或发版前先轻扫**目标模块近期运行日志与总账异常**（ERROR 频次、高频 WARN、丢包/欠载/饿死/Flush 失败等暗病），有暗病先亮出处理或建单；**仅扫改动/发版涉及模块真实日志，严禁塞入全机无关第三方日志，严禁以翻日志替代真实功能/单测；纯文档、无运行态静态工具或首次冷启无历史日志跳过并明标**。

## 执行清单

1. 开总 `feature` 单（填 `branch`）拉支，装 `.githooks/{commit-msg,pre-push}`，明确两分支策略与是否获项目一次性授权开启 `dev_branch_ci_push`
2. 升级/修 Bug/发版前按原则 6 轻扫涉及模块运行日志与总账（豁免项明标）
3. 合入前补齐 5 项资料（PRD/SOW/HLD/LLD/TC）与 `Docs-Map` 映射
4. 测试期一题一单建 `bug` 单（分支内测填 `branch` 与 `parent_issue_key`，复发补四要素）
5. 交测/合入前第二次拉最新 `origin/<dev-branch>` 过 `dao-code verify --require-ancestor origin/<dev-branch> --max-worktrees <K>`，按模板提交，`submit_dev` 回填 `root_cause`/`commit_sha`/`dev_evidence` 推 `REPORTER_VERIFY`，**须独立 QC 复测通过 + 独立 QA 审核通过双关全过**才推 `READY_TO_COMMIT`（获授权才可合推 `<dev-branch>`），合 `main` 后推 `COMMITTED`
6. 验收前独立 QA 全量过筛

## AI 做不到的

拍板大换代废老支、批资料裁剪范围及未关闭单带病延期发版，须用户确认。

## 做法

### 一、权威提单差异表（`feature` vs `bug`）

| 维度 | 需求开发单（`feature`） | 测试问题单（`bug`） |
| --- | --- | --- |
| **必填项** | 起步一句话拉支；**合入前齐 5 项资料（PRD/SOW/HLD/LLD/TC）+ `Docs-Map`** | **现象、复现步、一手证据**（图/日志/退出码）；**复发补四要素**；`submit_dev` 填 `root_cause`/`commit_sha`/`dev_evidence` |
| **粒度/分支** | 按总需求/子特性拆；子单填 `branch` 与 `parent_issue_key` | **一题一单**；主线单 `branch` 填 `main`/发布 tag（无父单），分支内测单填分支名与主 `feature` 父单 |
| **关口** | 四步闭环 + 提单人复测（禁开发自关） | 同左 + 验收前独立 QA 全量过筛 |

- **`Docs-Map`**：5 项资料未独立成 5 文件时，在需求单与合入 Commit 的 `Docs-Map:` 逐项标「独立/合并路径/分散/裁剪理由」，30 秒可定位。

### 二、Git 分支演进、Commit 模板与硬门禁

1. **两分支演进与真机隔离**：新项目建支绑总 `feature`；常规升级从主干拉新支；大换代废老支先打 `git tag -a archive/<branch>-<YYYYMMDD> -m "seal before rewrite"` 再另起干净支；测试期切绑 `bug` 单。多研发并行时在固定工作区定额内一律锚定 `origin/<dev-branch>` 切支/合推（详 `shu-code-worktree-merge`），严禁平行未合入散分支交替覆盖共享实体真机，跨机多端联调须先核两端 HEAD 同含最新 `origin/<dev-branch>` 祖先；合 `main` 与正式发版仍走全量回归、独立 QA 终审与逐次授权推送。
2. **强制 Commit 模板**（`Issue`/`Summary`/`Verify` 硬必填，`Branch` 建议必填）：

```text
<type>(<scope>): [<PROJ>-<NUM>] <简明描述>

Issue: <PROJ>-<NUM>
Branch: <main | 发布tag | 开发分支名>
Parent-Issue: <分支子单/内测bug填主feature单号，主线单可省>
Stage: <分期/阶段，如 P3 / S4>
Kind: <feature | bug>
Summary: <改动核心摘要>
Root-Cause: <bug 必填；feature 填 N/A>
Solution: <关键实现与修改要点>
Docs-Map: <feature 合入必填：PRD/SOW/HLD/LLD/TC 路径或裁剪映射>
Verify: <自测命令、退出码与关键证据>
Reporter-Verify: <提单人复测结论与证据，或待复测>
```

3. **Git Hook 硬门禁**（模板见 `yong/code-flow/qi/public/githooks/`）：
   - `commit-msg`：放行 `Merge `/`Revert `；硬检 `[PROJ-NUM]` 及非空 `Issue:`/`Summary:`/`Verify:`（缺项非 0 拒）；缺 `Branch:` 告警放行。
   - `pre-push`：验非 Merge/Revert 带 `[PROJ-NUM]`，`TRACKER_HUB_URL` 可达时验单号存在（不可达告警，`DAO_STRICT_PUSH=1` 强拦）。
   - 安装：`bash <DAO_ROOT>/yong/code-flow/qi/public/githooks/install-hooks.sh <target_repo>`（设 `core.hooksPath .githooks`）。

## 做到什么算好

- 100% 启用 Hook，0 野生清单/混提/开发自关；升级/修 Bug/发版前已按原则 6 轻扫日志，合入齐 5 项资料与 `Docs-Map`，验收前 QA 全量过筛。

## 为什么成立

口头规范必然退化；将提单闭环与模板下沉为 Git Hook，并在升级/发版关口前置消费运行日志暗病，成本最低且防带病上线。

## 什么现象说明它可能错了

- 30 分钟止血热修被 5 项文档卡住：先建单走 `shi-code-hotfix`，事后同单补资料与 `Docs-Map`。
- `pre-push` 离线阻断备份：默认告警放行，仅 CI/严控开 `DAO_STRICT_PUSH=1`。
- 纯文档改单被逼交日志或塞全机无关第三方日志：违原则 6 边界，豁免项应明标跳过。

## 来源与继承

- 挂 `dao-code-lifecycle`，联动 `shu-code-worktree-merge`、`shu-code-tc-tracker` 与 `yong/code-flow/qi/public/githooks/`；v4–v6（`DAO-061`/`DAO-067`/`DAO-100`）补 `branch`/`parent_issue_key`、维护日志轻扫、两分支分层与防旧包祖先门禁。
