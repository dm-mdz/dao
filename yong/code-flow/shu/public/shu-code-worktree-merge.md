---
id: shu-code-worktree-merge
layer: 术
title: 按车次共享工作区(5/7)、单共享开发支5步双关与单写队列及内网RC锁术
parent: [fa-code-wbs-concurrency]
uses: [qi-code-build-gates, fa-code-design-review, fa-code-batch-train]
use_when: 多岗位并行改同一仓、按车次与小修合入常绿 trunk、抢占暂存、改大文件或遇底座缺口时
not_when: 只读调研或单人纯文档草稿
problem_types: ["按单无限新开worktree滚出僵尸目录", "本地trunk滞后origin致旧包回滚或平行分支互盖真机", "抢占返修提交wip:被commit-msg钩子拒收", "单文件超栈红线或硬劈碎文件", "误改个人IDE配置进提交", "遇libdm缺口私改或死卡", "研发直接误推main主干"]
preconditions:
  - 仓库使用 Git 并支持 git worktree 按模块目录物理隔离
  - 仓库已配置静态门禁（如 build.py check / fe:typecheck / fe:lint）
  - 已明确受控底座目录（如 public/core/libdm/）的审批上报口子
lifecycle: 在用
version: 17
derived_from: 挂 fa-code-wbs-concurrency；v10–v17（DAO-122–148 车次区5/7与三档版本1:1）
---
# shu-code-worktree-merge 按车次共享工作区（5/7）、单共享开发支 5 步双关与底座术

## 原则

1. **1 项目 1 共享支 + 按车次共享区（节拍 `5/7`，废按人区）+ 5 步双关 + 命名 `stash`**：
   - **1 项目 1 共享支；1 车次 1 共享区（`5/7`）**：禁多开长期集成分支，禁按人/单/返修/SHA 增殖 worktree（废按人公式，不硬死 `<=5`）；**`--max-worktrees`=`1+车次(3/5)+1 wt-qc`=`5/7`**（`wt-qc` 就地 `git fetch && git checkout --detach <sha>`）。
   - **共享编译、短命 ref 直合与强清**：同车白名单在共享区共享编译（按白名单 `git add <path> && git commit` 防 `.git/index.lock`），用短命 ref/detached HEAD 满单支，**0 车内微支**；无依赖车次并行直合 `origin/<integration_branch>`（`proj/<项目名>`/`trunk`/`dev/<分支>`）后 `git worktree remove --force && git worktree prune`（兼容 submodule）或复用槽，清登记仓外 `build/`（`[GATE1_WORKTREE_QUOTA]`/`[GATE4_WORKTREE_CLEANUP_INCOMPLETE]`，`qi-code-build-gates`）。`feat/t<N>-<单号>` 继车次体量，仅独立 `fix/<单号>` 准 `scale=small`（`fa-code-batch-train`）。
   - **5 步双关与快照交接（未全过禁合 `<integration_branch>`）**：设 `B=<integration_branch>`（`proj/<项目名>`/小修 `trunk`），获 `dev_branch_ci_push` 守 **5 步**（做法一）：① 拉 `origin/$B`（非 `main`）进区 → ② 编过禁提前合干 → ③ 拉最新、L1 绿提 `<commit_sha>`，过 `dao-code verify --require-ancestor origin/$B` 导快照即领下一车厢；
   - **Step 4–5 双关与推前重验**：④ QC 核 `merge-base --is-ancestor origin/$B <commit_sha>` PASS 且 QA 审 `git diff origin/$B...<commit_sha>` PASS（仅 `commit_sha` 免逐文件 SHA；流通态包落仓外免撞 `remove --force`）→ ⑤ 快进推 `<commit_sha>:$B`；落后 `stash→switch→rebase origin/$B`，**推前重验推 `HEAD:$B`**并复原（未批仅本地 commit）。
   - **命名 `stash`（禁裸 `wip:`）**：返修撞新车收 `≤ 5–10m` 原子步用 **`git stash push -u -m "wip/<branch>/<task>"`**，禁 `.githooks/commit-msg` 拦的 `wip:` 或 `--no-verify`；修净 `stash pop`。
   - **单写合流队列（Merge Queue = 1）与两级重验**：同 `proj/<项目名>` 车次串行合：① 一级（0 重叠/0 冲突/0 共享头或配置）：rebase+编+L1+`dao-code verify --require-ancestor origin/proj/<项目名>` 推（满 3/5 车 `S5b`）；② 二级（重叠/冲突/共享头/协议/配置）：**推前补定向 QC L2b+QA 审**。
   - **两类小修与 `main` 红线**：① `trunk` 小修锚 `origin/trunk` 合 `trunk`；② 项目小修锚 `origin/proj/<项目名>` 合 `proj/<项目名>`（禁直合 `trunk`）；③ 车次边界可 `git merge origin/trunk` 单向吸小修（禁反推半成品）；④ 救 `trunk` P0 跨支用临时区、同支 `stash`；⑤ 三档 1:1（`shi-code-team-release`）：`proj/*` 内测非 `rc`，`trunk` 打 `vX.Y.Z-rc.N`，`main` 仅老板封版过 `dao oss-check` 合入升源码打 `vX.Y.Z`（禁 `proj/*`/`trunk` 擅升直推）。
2. **共用头文件先串行**：两车厢碰同公共头或共享 Schema 必以 `upstream_id` 串行。
3. **分栈行数/内聚红线 + 禁寄养硬劈**：5 档见 `qi-code-build-gates`；近线先清死码或按域拆，高内聚单域凭 `arch_line_whitelist.json` 放行总行（留函数/嵌套/复杂度/零泄漏红线），存量只降不涨，禁寄养或硬劈 `xxx-ops`/`xxx-part2`（`dao-code floor-guard` Cat 7）。
4. **受控底座禁私改（§1.6.4）**：`public/core/libdm/` 禁私改与业务私写 OS 轮子；确需改走「报 `DM-GAP-*` → 批 → 同步上游底座仓」。
5. **个人配置零入仓**：提交前核 `git status` / `git diff --cached`，禁 `.vscode/settings.json`、日志或产物入仓。
6. **分支封存与 Hook（`fa-code-branch-issue-merge`）**：废老支打只读 `git tag`；测试期一题一单；Commit 带 `<type>(<scope>): [<PROJ>-<NUM>] <简明描述>`+表头，由 `.githooks/{pre-commit,commit-msg,pre-push}` 硬拦。`pre-commit`/`pre-push` 动态读 `TRACKER_HUB_URL`（环境→`git config dao.trackerHubUrl`→`dao vars`，禁猜旧端口）并预检；`pre-push` 排除 DAO 账本号（`S/R/T/G/B/D/J12xx-*`）与技术号，协同写 `task#<N>`/`BFT-<N>`，不弱化未建单与推 `main`/公网拦截。

## 执行清单

1. 核 `.githooks/{commit-msg,pre-push}`（`core.hooksPath .githooks`），1 项目 1 共享支、1 车次 1 共享区（`5/7`=1+3/5+1 `wt-qc`，禁按人/单/返修/SHA），`fetch origin $B` 切 `feat/t<N>-*`/`fix/*`，互斥白名单共享编译、按白名单 `git add/commit` 防 `index.lock`
2. 动大文件核 `qi-code-build-gates` 5 档红线与棘轮（禁寄养/硬劈，过 `floor-guard` Cat 7）
3. 底座缺口按 §1.6.4 报 `DM-GAP-*` 获批同步上游；提交前核 `git status`/`git diff --stat` 零 IDE 配置
4. 跑门禁与 L1，按 `[PROJ-NUM]`+表头提 `<commit_sha>`，过 `dao-code verify` 导快照切下一车厢（返修命名 `stash`，禁裸 `wip:`）
5. QC（`merge-base origin/$B <commit_sha>`）+ QA 过双关按 Step 5 合推 `$B`；合后 `remove --force && prune` 清登记仓外缓存；内网 RC 守 4 锁；`main`/公网须老板批

## AI 做不到的

批改底座 `public/core/libdm/`、推 `main`/公网、删共享支或放宽红线，须用户批准。

## 做法

### 一、按车次共享工作区（5/7）、防旧包门禁与 5 步双关命令

```bash
# 0. 废老支打 tag 并启 .githooks（trunk 兼容旧 <dev-branch>）
git tag -a archive/<old_branch>-<YYYYMMDD> <old_branch> -m "seal before rewrite"
git config core.hooksPath .githooks

# 1. Step1 设 B=proj/<项目名>（小修设 B=trunk），建车次 worktree 登记仓外缓存 realpath 至 $(git rev-parse --absolute-git-dir)/dao_tmp_build_dir
B="proj/<项目名>"
git fetch origin "$B" && git switch -C feat/t01-<issue_id> "origin/$B"

# 2. Step2 编过（禁提前合干），检净区与行数（qi-code-build-gates）
git status -s && git diff --name-only

# 3. Step3 合最新提交 <commit_sha>，导快照后即领下一车厢
git fetch origin "$B" && git merge --no-edit "origin/$B"
dao-code verify --cwd . --require-ancestor "origin/$B" --max-worktrees <5|7> \
  --out <snapshot_artifact> --report-out <snapshot_dir>/verify.json
git switch -C feat/t01-<next_id> "origin/$B"

# 4. Step4（S5a 双关）：QC 核祖先，QA 审 diff ...<commit_sha>（免逐文件 sha256）
git fetch origin "$B" && git merge-base --is-ancestor "origin/$B" <commit_sha>
git diff "origin/$B...<commit_sha>"

# 5. Step5 双关过 FF 直推；落后则单写队列 rebase，任一步非 0 立刻中止（禁 push/删区）
set -euo pipefail
git fetch origin "$B"
if git merge-base --is-ancestor "origin/$B" <commit_sha>; then
  git push origin "<commit_sha>:$B"
  git fetch origin "$B"
else
  # 推前重验（顺序执行；二级重叠/冲突/触共享头或配置先补定向 QC L2b+QA 审）
  git stash push -u -m "wip/feat-t01-<next_id>/<task>"
  git switch feat/t01-<prev_id>
  git rebase "origin/$B"
  <build_and_l1_cmd>
  dao-code verify --cwd . --require-ancestor "origin/$B" --max-worktrees <5|7>
  git push origin "HEAD:$B"
  git fetch origin "$B"
  git switch feat/t01-<next_id>
  git stash pop
fi
REPO_P="$(cd "$(git rev-parse --git-common-dir)/.." && pwd -P)"
WT_P="$(cd ../<repo>_wt_train_<N> && pwd -P)"
EXP_P="$(cat "$(git -C "$WT_P" rev-parse --absolute-git-dir)/dao_tmp_build_dir" 2>/dev/null || true)"
git worktree remove --force "$WT_P"
git worktree prune
# 合后仅删建区登记仓外缓存（严在主仓/区外且精确匹配 EXP_P）
if [ -n "${TMP_BUILD_DIR:-}" ] && [ -n "$EXP_P" ] && [ -d "$TMP_BUILD_DIR" ]; then
  CUR_P="$(cd "$TMP_BUILD_DIR" && pwd -P)"
  case "$CUR_P" in ""|"/"|"$REPO_P"|"$REPO_P"/*|"$WT_P"|"$WT_P"/*) echo "[skip] in-repo" >&2 ;;
    "$EXP_P") rm -rf -- "$CUR_P" ;; *) echo "[skip] mismatch" >&2 ;; esac
fi
```

### 二、底座目录（`public/core/libdm/`）缺口处置

| 情形 | 正确动作 | 禁止动作 |
| --- | --- | --- |
| 既有 DM 公开头可实现 | 调公开 API，0 改 `libdm` | 复制相似码到 `src/` |
| 缺跨平台能力（如 `DM-GAP-211-01`） | 报缺口（现象/签名/影响）按 §1.6.4 等批 | 业务层私写 `#ifdef _WIN32` 或私改 `libdm/` |
| 获批改底座 | 过 DM 18 项门禁+`DM_MEM_DEBUG`+审计，同步上游仓与 `VENDOR.txt` | 只改副本致分叉 |

### 三、内网临时 RC 4 重机械锁与三层指纹增量打包

1. **内网临时 RC 4 重机械锁**（替代跨机大包 `scp`，目标机 `git fetch` 原地原生编译）：
   - **锁 1（推删双检全私有 URL，fail-closed）**：`git push` 及 `git push --delete` 前必跑 **`git remote get-url --push --all <remote>`**（禁仅查 fetch URL），逐行核推送 URL 全属 RFC1918（`192.168.*`/`10.*`/`172.16–31.*`）、`localhost` 或私有包内网主机；空输出、公网域（`github.com`/`gitlab.com`/`gitee.com`/`bitbucket.org` 等）、未知主机或混用一律拒。
   - **锁 2（Refspec 白/黑名单）**：推删仅限 **`refs/heads/rc/<train>-<slug>`** 或 **`refs/heads/feat/<issue>-rc<N>`**（**禁 `temp/*`**）；`main`/`master`/`trunk`/`proj/*`/`release/*`、`refs/tags/*` 与公网远端永久禁走本通道。
   - **锁 3（推前卫生）**：过编译+L1 冒烟+0 凭据扫描+`.githooks/commit-msg`（**禁 `--no-verify`**），仅作原地验收、**不代 S5a/S5b 或直合干**。
   - **锁 4（单活跃+收口必删）**：每趟列车内网 `<= 1` 条活跃 RC 支；收口复跑锁 1 `--push --all` 后必 `git push <internal_remote> --delete refs/heads/<rc_branch>`。
2. **三层指纹增量打包（`Core / Desktop-UI / Mobile`）**：按 `git diff --name-only <prev_rc>..HEAD` 仅重打变更层并复用未变层已验产物；**触公共头、协议/RPC、构建脚本、版本号或底座依赖强制自动回退全量重编**。
3. **正例**：核 `git remote get-url --push --all internal` 仅含 `192.168.x.x` 推 `refs/heads/feat/proj-102-rc2` 原地编，改前端复用 Core 指纹，收口删远端支。**反例（禁）**：仅查 fetch URL 漏公网 `pushurl`、推 `temp/*` 或改公头跳全量重编。

## 做到什么算好

- 5/7 定额 0 覆盖/0 `prunable`/0 回滚/0 `wip:` 拒收；0 超行/Cat 7/`.vscode`；底座 `100%` 同步 `VENDOR.txt`；RC 0 漏锁。

## 为什么成立

1 项目 1 支+按车次区（5/7）+`origin/<integration_branch>` 5 步双关单写队列+命名 `stash`+RC 4 锁，兼顾吞吐与纯洁。

## 什么现象说明它可能错了

- 跨文件寄养或硬劈 `xxx-ops`/`xxx-part2`：触发 `floor-guard` Cat 7，清死码/按域拆或走 `arch_line_whitelist.json`（留函数红线）。
- 僵尸 worktree、旧包回滚、平行支互盖真机或裸 `wip:` 拒收：立 `git worktree prune`、改命名 `stash` 并过 `dao-code verify --require-ancestor --max-worktrees`。

## 来源与继承

- 挂 `fa-code-wbs-concurrency`，协同 `fa-code-design-review`/`batch-train`/`branch-issue-merge`/`qi-code-build-gates`（v8–16，DAO-105–144）。
