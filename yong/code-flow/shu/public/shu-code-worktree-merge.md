---
id: shu-code-worktree-merge
layer: 术
title: 固定工作区定额复用、绿开发分支持续合入、分技术栈行数红线与底座缺口上报术
parent: [fa-code-design-review]
uses: [qi-code-build-gates]
use_when: 多岗位/多子体并行修改同一仓库、向大型 C11/TS 核心文件加功能、或发现底座目录需改动时
not_when: 只读代码调研或单人纯文档草稿编辑
problem_types: ["按单无限新开worktree滚出僵尸目录", "本地开发分支滞后origin致旧包回滚或平行分支互盖真机", "单文件或单函数超技术栈红线或为凑行数硬劈碎文件", "误改个人IDE配置进提交", "遇libdm缺口要么私改要么死卡不动", "研发直接误推main主干"]
preconditions:
  - 仓库使用 Git 并支持 git worktree 按模块目录物理隔离
  - 仓库已配置静态门禁（如 build.py check / fe:typecheck / fe:lint）
  - 已明确受控底座目录（如 public/core/libdm/）的审批上报口子
lifecycle: 在用
version: 7
derived_from: 跨端并行规范（T-RULE-01）；v2–v6（DAO-092/098/099/100）定分栈行数、棘轮、白名单、固定工作区定额与绿<dev-branch>5步双关；v7（DAO-101）补固定工作区不可变快照清单交接即释放协议与 Step 5 真快进判定
---
# shu-code-worktree-merge 固定工作区定额复用、绿开发分支持续合入、分技术栈行数红线与底座缺口上报术

## 原则

1. **固定工作区定额 + 两分支 5 步双关不可变快照接力 + 防旧包门禁**：
   - **固定定额（动态 `≤ N`）**：1 人固定复用 **1 个命名工作区**（`活跃开发工作区 ≤ N`，留干净主仓总非裸 `≤ N + 1`，禁硬编码、禁按单无限新开），原地 `git fetch origin <dev-branch>` 并基于 `origin/<dev-branch>` 切 `fix/*`；弹性分身占 1 临时槽退役即 `git worktree remove`（单人单支免额外 worktree）。
   - **两分支 5 步双关与快照交接即释放（测+审未全过严禁合 `<dev-branch>`）**：获项目一次性授权 `dev_branch_ci_push` 严守 **5 步**（命令见做法一）：**①** 开干前拉最新 `origin/<dev-branch>`（非 `main`）进固定工作区 → **②** 工作区内开发编过，**严禁提前合 `<dev-branch>`** → **③** 二次拉最新解冲突、编过+L1 绿，提交 `<commit_sha>` 并过 `dao-code verify` 导出 `build/` 外**不可变快照清单**（`<commit_sha>` + 产物 `sha256` + 回执）交测后，**A 立刻原地 `git switch -C fix/<next_id> origin/<dev-branch>` 切下一独立模块（禁坐等测审）** → **④ 双关缺一不可**：(a) 独立 QC 不碰开发 `HEAD`/可变 `build/`，跑只读实时 `git merge-base --is-ancestor origin/<dev-branch> <commit_sha>` + 验 `sha256` PASS + (b) 独立 QA（首选常驻 QA Clean）审 `git diff origin/<dev-branch>...<commit_sha>` PASS（打回 `git stash push -u` 切回原分支原会话返修） → **⑤** 双关全过后真快进（`origin/<dev-branch>` 仍为 `<commit_sha>` 祖先）直推 `<commit_sha>:<dev-branch>`，否则 `stash→switch→rebase` 重验编译/L1+`require-ancestor` 后推再恢复新棒；**未授权仅本地 commit**。**`main`/公网 100% 维持全量 L2b/L3 + 独立 QA 终审 `PASS` + `dao oss-check` + 逐次用户明批推送**，研发永久禁直推。大活小修在定额/临时槽走绿基线先绿先合。
   - **防旧包祖先门禁**：未切支跑 `dao-code verify --cwd . --require-ancestor origin/<dev-branch> [--max-worktrees <K>]`，快照交接由 QC 跑只读实时 `merge-base <commit_sha>`，非 0 物理拒包拒装；禁平行未合分支互盖共享真机，跨机联调两端同含最新祖先。
2. **共用头文件先串行**：两任务碰同公共头文件或共享 Schema 必以 `upstream_id` 串行，不硬撞。
3. **分栈双轴行数/内聚红线 + 白名单 + 禁寄养硬劈**：守 `qi-code-build-gates` 5 档软告警（~85%）与硬红线（C/C++ ≤ 2200、Web/Electron ≤ 800、Flutter/SwiftUI ≤ 1000、原生桌面壳 ≤ 2000、高级后端 ≤ 1000；及单函数与 ≤ 4 层嵌套）；改近红线文件先清死码或按域拆，高内聚单域凭审计白名单 `arch_line_whitelist.json` 放行总行（永不豁免单函数/嵌套/复杂度/零泄漏），存量超标守棘轮只降不涨，禁跨文件寄养或硬劈 `xxx-ops` / `xxx-part2` 碎块（`dao-code floor-guard` Cat 7 硬拦）。
4. **受控底座禁私改、留正门（§1.6.4）**：`public/core/libdm/` 禁私改也禁业务层私写 OS 轮子绕路；确需改动走「报缺口 `DM-GAP-*` → 审批 → 同步上游底座仓」。
5. **个人配置零入仓**：提交前核 `git status` / `git diff --cached`，禁 `.vscode/settings.json`、临时日志或构建产物入仓。
6. **分支封存与 Commit 硬门禁（`fa-code-branch-issue-merge`）**：废老支大换代先打只读 `git tag`；测试期停总需求单切一题一单；Commit 必带 `<type>(<scope>): [<PROJ>-<NUM>] <简明描述>` + 结构化表头，由 `.githooks/{commit-msg,pre-push}` 硬拦。

## 执行清单

1. 核仓库已装 `.githooks/{commit-msg,pre-push}`（`git config core.hooksPath .githooks`），在固定工作区定额内（`≤ 活跃研发数 N`，大换代废老支先打只读 `git tag`）跑 `git fetch origin <dev-branch>` 并基于 `origin/<dev-branch>` 切 `fix/*`，确认目录零重叠
2. 动大文件前核 `qi-code-build-gates` 软告警与红线（清死码/按域拆；高内聚走 `arch_line_whitelist.json` 留函数红线；存量守棘轮，禁寄养/硬劈，过 `floor-guard` Cat 7）
3. 遇底座缺口按 §1.6.4 报 `DM-GAP-*` 等批，获批后同步上游
4. 提交前查 `git status` / `git diff --stat`，确认零 IDE 配置与未批底座改动
5. 跑齐本栈门禁与 L1 单测（`build.py check` / `fe:typecheck` / `fe:lint` / `fe:test` / `dart analyze`），合最新 `origin/<dev-branch>` 按 `[PROJ-NUM]`+表头提交 `<commit_sha>`（过 `.githooks/commit-msg`），按做法一 Step 3 跑 `dao-code verify` 导出 `build/` 外不可变快照清单，立刻切下一独立模块
6. 获授权时须待独立 QC（只读实时 `merge-base <commit_sha>` + 验 `sha256`）+ 独立 QA（审 `diff ...<commit_sha>`）双关全过，按 Step 5 真快进直推或 `stash→switch→rebase` 重验推 `origin/<dev-branch>`；合 `main` 由发布岗合入，仅清弹性槽、保留常驻工作区

## AI 做不到的

批准修改跨仓公共底座（`public/core/libdm/`）、批准推送 `main` 主分支、删除远端共享分支、以及放宽单文件行数或静态门禁红线，必须由用户/项目负责人明确批准。

## 做法

### 一、固定工作区原地复用、防旧包门禁与 5 步双关合入命令模板

```bash
# 0. 大换代废老支先打只读 tag，并启用 .githooks
git tag -a archive/<old_branch>-<YYYYMMDD> <old_branch> -m "seal before rewrite"
git config core.hooksPath .githooks

# 1. Step1 拉最新 <dev-branch>（非 main）进固定工作区（禁 fetch <dev>:<dev> 防 exit 128）
git fetch origin <dev-branch> && git switch -C fix/<issue_id> origin/<dev-branch>

# 2. Step2 开发编过（禁提前合 <dev-branch>）；检净区与行数（C/C++ <= 2200、Web <= 800）
git status -s && git diff --name-only && wc -l src/<module>/*.c

# 3. Step3 二次拉最新解冲突、提交 <commit_sha>、导出 build/ 外不可变快照清单后立刻切下一独立模块
git fetch origin <dev-branch> && git merge --no-edit origin/<dev-branch>
dao-code verify --cwd . --require-ancestor origin/<dev-branch> --max-worktrees <K> \
  --out <snapshot_artifact> --report-out <snapshot_dir>/verify.json
git switch -C fix/<next_id> origin/<dev-branch>   # 交接即释放，不坐等测审

# 4. Step4（双关缺一不可）：QC 只读实时核祖先+验 sha256，QA 审 diff ...<commit_sha>
git fetch origin <dev-branch> && git merge-base --is-ancestor origin/<dev-branch> <commit_sha>
git diff origin/<dev-branch>...<commit_sha>

# 5. Step5 双关全过后真 FF 直推 <commit_sha>，否则 stash→switch→rebase 重验后推再恢复新棒
git fetch origin <dev-branch>
if git merge-base --is-ancestor origin/<dev-branch> <commit_sha>; then
  git push origin <commit_sha>:<dev-branch> && git fetch origin <dev-branch>
else
  git stash push -u && git switch fix/<prev_id> && git rebase origin/<dev-branch>
  # 重验编译/L1 + dao-code verify --require-ancestor origin/<dev-branch> 后推送再恢复
  git push origin HEAD:<dev-branch> && git fetch origin <dev-branch> && git switch fix/<next_id> && git stash pop
fi
git worktree remove ../<repo>_wt_ephemeral_<id> && git worktree prune   # 仅清弹性槽，保留常驻
```

### 二、底座目录（`public/core/libdm/`）遇到缺口的标准处置路径

| 情形 | 正确动作 | 禁止动作 |
| --- | --- | --- |
| 业务层能用既有 DM 公开头实现 | 直接调 DM 公开 API，0 改 `libdm` | 复制粘一段相似代码到 `src/` |
| DM 公开头确实缺少某跨平台能力（如 `DM-GAP-211-01` 无黑窗标志） | 停下写清缺口报告（现象、目标头文件签名、影响面）按 §1.6.4 上报审批 | 既不准在业务层写 `#ifdef _WIN32` 偷绕，也不准未经审批直接改 `public/core/libdm/` |
| 获负责人批准在底座新增/修复能力 | 过 DM 18 项门禁 + `DM_MEM_DEBUG` + 独立审计后合入，并同步上游独立底座仓库与下游 `VENDOR.txt` | 只改下游副本不同步上游导致两份分叉 |

## 做到什么算好

- 固定工作区定额（`≤ N`）内零互相覆盖、零僵尸 `prunable` worktree、零老基线旧包回滚或平行分支互盖真机。
- 每次提交一次过本栈门禁（0 超行红线/棘轮反弹/`floor-guard` Cat 7）且零 `.vscode` 杂物；底座改动 100% 有审批与上游同步，下游 `VENDOR.txt` 与上游一致。

## 为什么成立

按单无限建 worktree 叠加本地开发分支滞后，极易滚出僵尸目录与旧包回滚；固定定额 + 锚定 `origin/<dev-branch>` 5 步测审双关合推 + 祖先门禁，配合分栈行数红线（`T-RULE-01`）/棘轮与 `libdm` 正规回流口子，并行效率、主干质量与底座纯洁度兼得。

## 什么现象说明它可能错了

- 为压行数把无关函数跨文件寄养或硬劈 `xxx-ops` / `xxx-part2`：触发 `dao-code floor-guard` Cat 7，应清死码/按域拆，高内聚走 `arch_line_whitelist.json`（保留函数红线），存量交棘轮。
- 滚出超额按单 Worktree、本地 `<dev-branch>` 滞后致旧包回滚或平行分支互盖真机：立跑 `git worktree prune` 收敛至 `≤ N`，锚定 `origin/<dev-branch>` 并过 `dao-code verify --require-ancestor --max-worktrees`。

## 来源与继承

- 挂 `fa-code-design-review`，协同 `fa-code-branch-issue-merge`、`qi-code-build-gates`；v2–v6（`DAO-092`/`098`/`099`/`100`）定分栈行数、白名单、Cat 7、固定工作区定额与 5 步双关；v7（`DAO-101`）补不可变快照清单交接即释放协议与 Step 5 真快进判定。
