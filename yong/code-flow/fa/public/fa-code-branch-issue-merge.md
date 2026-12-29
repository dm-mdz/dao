---
id: fa-code-branch-issue-merge
layer: 法
mode: 固定
title: 权威提单、分支演进与 Commit/合入硬门禁法
parent: [dao-code-lifecycle]
uses: [shu-code-worktree-merge, shu-code-tc-tracker, fa-code-batch-train]
use_when: 立项拉支、项目升级换代、进入测试期登记/流转问题单、提交 Commit 或向私有 Git 远端主干合入前
not_when: 不进入团队仓库的一次性个人临时验证脚本
problem_types: ["本地md替代权威问题单", "feature与bug混用或一单多题", "开发自测关单", "合入缺5项资料或无Docs-Map", "大换代覆写老分支", "提交缺单号表头", "升级修Bug发版前漏扫运行日志"]
preconditions:
  - 已在 TRACKER_HUB_URL（dao vars 读取）或 dao-code tracker 建项目与分期
  - 仓库用 Git / 私有 Git 远端并已装 .githooks/{commit-msg,pre-push}
  - 各岗用专属角色账号建单流转
lifecycle: 在用
version: 11
derived_from: 统一提单与 Git 分支合入规范；v10（DAO-129）三层分支与锁 2；v11（DAO-142）补引擎 4 项机械硬拦与 commit-msg 左移查单正本
---
# fa-code-branch-issue-merge 权威提单、分支演进与 Commit/合入硬门禁法

## 原则

1. **权威服务唯一入口**：需求与问题单全录 `TRACKER_HUB_URL`（`dao vars`）或 `dao-code tracker`，**严禁本地 Markdown、表格或聊天替代**。
2. **二分单据、前缀/分支隔离与一题一单**：仅分 `feature`/`bug`，按体系前缀（如 `PROJ-`/`DAO-`/`DM-`）禁混提治理或底座；单号全局递增 `<PROJ>-<NUM>`（禁分支名入前缀），以 `branch` 与 `parent_issue_key` 隔离主线/分支单（老单默认 `legacy`）；测试期停总需求单，切 `bug` 单一题一单。
3. **专属账号与责任人必填**：各岗用专属账号调接口，自动记 `reporter_id` 与 `audit_log[].actor_id`，必填 `assignee_id`、`qa_assignee_id`。
4. **四步闭环 + 提单人复测 + QA 过筛**：守 **`NEW → IN_DEV → REPORTER_VERIFY → READY_TO_COMMIT → COMMITTED`**，提单人复测放行（禁开发自关），验收前独立 QA 全量过筛。
5. **三层分支演进与 Hook 硬拦（5 步双关指针）**：
   - 大换代废老支先打只读 `git tag`；严格遵循 `fa-code-batch-train` 三层正式分支（`main` ← `trunk` ← `proj/<name>`，兼容旧 `<dev-branch>` 别名）与 `shu-code-worktree-merge` 固定工作区 5 步双关及单写合流队列：中大型项目内全部第 X 车次、A/B/C 车厢与项目内小修经 `S5a` 双关合回 `proj/<name>`（禁半成品直合 `trunk`，可主动 `git merge origin/trunk` 单向前同步），满 3/5 车次过 `S5b` 后按三档客观门禁反合 `trunk`；`trunk` 日常小修验通直合 `trunk`；`main` 由老板拍板封版 `trunk` 后合并并直接从 `main` 打 `vX.Y.Z` Tag。
   - **内网临时 RC 通道与受保护主干/公网物理切割**：跨机原地编译仅限内网临时 RC 分支 **`refs/heads/rc/*`** 或 **`refs/heads/feat/*-rc*`**（**禁 `temp/*`**），推与删远端前必过 **`git remote get-url --push --all <remote>`** 全量私有校验与 4 重机械锁（单活跃、收口校验后必删、绝不替代 S5a/S5b，正本见 `shu-code-worktree-merge`）；受保护主干 `main`/`trunk`/`proj/*`/`release/*`、`refs/tags/*` 及公网远端永久禁止经本通道推删。
   - 所有 Commit 必带单号与结构化表头，由 `.githooks/{commit-msg,pre-push}` 硬拦（明禁裸 `wip:` 提交与 `--no-verify`）。
6. **升级/修 Bug/发版前轻扫维护日志（反一刀切边界）**：升级、修 Bug 或发版前先轻扫**目标模块近期运行日志与总账异常**（ERROR 频次、高频 WARN、丢包/欠载/饿死/Flush 失败等暗病），有暗病先亮出处理或建单；**仅扫改动/发版涉及模块真实日志，严禁塞入全机无关第三方日志，严禁以翻日志替代真实功能/单测；纯文档、无运行态静态工具或首次冷启无历史日志跳过并明标**。

## 执行清单

1. 开总 `feature` 单（填 `branch`）拉支，装 `.githooks/{commit-msg,pre-push}`，明确三层分支策略与是否获项目一次性授权开启 `dev_branch_ci_push`
2. 升级/修 Bug/发版前按原则 6 轻扫涉及模块运行日志与总账（豁免项明标）
3. 合入前补齐 5 项资料（PRD/SOW/HLD/LLD/TC）与 `Docs-Map` 映射
4. 测试期一题一单建 `bug` 单（分支内测填 `branch` 与 `parent_issue_key`，复发补四要素）
5. 交测/合入前二次拉最新目标主干 `origin/<integration_branch>`（项目 `proj/<name>`、日常小修 `trunk`）过 `dao-code verify --require-ancestor origin/<integration_branch> --max-worktrees <5|7>`，按模板提交，`submit_dev` 回填 `root_cause`/`commit_sha`/`dev_evidence` 推 `REPORTER_VERIFY`，**须独立 QC 复测通过 + 独立 QA 审核通过双关全过**才推 `READY_TO_COMMIT`（获授权才可按单写合流队列合推 `<integration_branch>`），封版合 `main` 后推 `COMMITTED`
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

1. **三层分支演进、两类小修与内网临时 RC**：中大型项目基于 `trunk` 拉独立 `proj/<name>` 绑总 `feature`（项目内全部车次、车厢与小修统一锚定 `origin/proj/<name>`，满 3/5 车次过 `S5b` 按三档门禁反合 `trunk`）；`trunk` 日常小修锚定 `origin/trunk` 验通直合；大换代废老支先打 `git tag -a archive/<branch>-<YYYYMMDD> -m "seal before rewrite"` 再另起干净支；跨机原地编译走受 4 重锁保护的内网临时 RC（推删前均验 `git remote get-url --push --all` 全私有，限 `refs/heads/rc/*|feat/*-rc*`，严禁触 `main`/`trunk`/`proj/*`/`release/*`）；跨机联调核两端含最新目标主干祖先；对外发版由老板拍板封版 `trunk` 合并进 `main` 并直接从 `main` 打 `vX.Y.Z` Tag。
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
   - `commit-msg`：放行 `Merge `/`Revert `；硬检 `[PROJ-NUM]` 及非空 `Issue:`/`Summary:`/`Verify:`（缺项非 0 拒）；缺 `Branch:` 告警放行；格式通过后动态发现 `TRACKER_HUB_URL`（`env` → `git config dao.trackerHubUrl` → `dao vars`，纯本机/`DAO_HOOK_INTERNAL=1`/`DAO_SKIP_TRACKER_COMMIT=1` 跳过），对真实单号发 `1.5s` 超时 `GET /api/issues/<KEY>`，`404`/`ok:false` 首条提交即拒（不可达告警放行，`DAO_STRICT_COMMIT=1` 硬拒）。
   - `pre-push`：验非 Merge/Revert 带 `[PROJ-NUM]`，`TRACKER_HUB_URL` 可达时验单号存在（不可达告警，`DAO_STRICT_PUSH=1` 强拦）。
   - 安装：`bash <DAO_ROOT>/yong/code-flow/qi/public/githooks/install-hooks.sh <target_repo>`（设 `core.hooksPath .githooks`）。

### 三、引擎 4 项机械硬拦截摘要（`DAO-142`，完整配置与 7 类阴阳豁免正本见 `qi-code-build-gates` 做法·五）

- **配置归属**：仅在 `yong/code-flow/config.toml` `[gate]` 启用（`ti` 与非研发流默认全关 `0/false`）。
- **Gate 1–2（按车次共享区 `5/7`/单共享支/车厢/水位）**：施工车厢 `<=5`（Boss `S-*` 升 `9`）`[GATE1_ACTIVE_CARRIAGE_CAP]`、1 车次 1 共享 worktree 上限 `1+3/5+1=5/7`（禁按人/单/返修/SHA，不硬死 `<=5`）且 `prunable==0` `[GATE1_WORKTREE_QUOTA]`、1 项目 1 共享支（未合 `proj/*`/`*-int` `<=1`）`[GATE1_INTEGRATION_BRANCH_CAP]`（第 2 条 P0 `[GATE_P0_WIP_EXCEEDED]`）；外部过 S5a 未出包满 `3`（明批 `5`）拦开新车 `[GATE2_RC_CUT_WATERGATE]`。
- **Gate 3–4（左移查单/积压/清理）**：`start-task`（`1500ms`）+ `commit-msg`（`1.5s`）左移查 Tracker，拒假单 `[GATE3_TRACKER_ISSUE_NOT_FOUND]` 及 S5a 返修无单/滞留 `NEW`（`[GATE3_REWORK_MISSING_TRACKER_KEY]`/`[GATE3_TRACKER_STATUS_STILL_NEW]`，离线告警、`DAO_STRICT_TRACKER=1` 报 `[GATE3_TRACKER_UNREACHABLE]`）；同 `episode` S5a 未合积压 `>=2` 拦开新支 `[GATE4_S5A_MERGE_BACKLOG]`，合流/发版/清理 `finish` 硬验清理 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`。
- **防误杀底线与正反例**：只读/设计/QA/QC、非 Git、合流消债（`S5b`/`S6`/`S7`/`U5`）、`rework_of` 与首条 P0（`WIP<=1`）按 `qi-code-build-gates` 7 类阴阳豁免表放行，不卡死离线或只读任务。**正** = 满 3 车触 `[GATE2_RC_CUT_WATERGATE]` 先开 `S5b` 出包并 `worktree remove && prune` 过 Gate 4b 再开第 4 车；**反** = 本地堆 6 条未合 `*-int` 与僵尸 worktree 或用未建单的假号写码提交。

## 做到什么算好

- 100% 启用 Hook，0 野生清单/混提/开发自关；升级/修 Bug/发版前已按原则 6 轻扫日志，合入齐 5 项资料与 `Docs-Map`，验收前 QA 全量过筛。

## 为什么成立

口头规范必然退化；将提单闭环与模板下沉为 Git Hook，并在升级/发版关口前置消费运行日志暗病，成本最低且防带病上线。

## 什么现象说明它可能错了

- 30 分钟止血热修被 5 项文档卡住：先建单走 `shi-code-hotfix`，事后同单补资料与 `Docs-Map`。
- `pre-push` 离线阻断备份：默认告警放行，仅 CI/严控开 `DAO_STRICT_PUSH=1`。
- 纯文档改单被逼交日志或塞全机无关第三方日志：违原则 6 边界，豁免项应明标跳过。

## 来源与继承

- 挂 `dao-code-lifecycle`，联动 `fa-code-batch-train`、`shu-code-worktree-merge`、`shu-code-tc-tracker` 与 `yong/code-flow/qi/public/githooks/`；v8–v11（DAO-105–142）对齐三层分支与引擎 4 项机械硬拦。
