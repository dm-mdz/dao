---
id: shu-code-worktree-merge
layer: 术
title: 固定工作区定额复用、常绿 trunk 5 步双关合入、安全点命名 stash 与底座上报术
parent: [fa-code-wbs-concurrency]
uses: [qi-code-build-gates, fa-code-design-review, fa-code-batch-train]
use_when: 多岗位/多子体并行修改同一仓库、按逻辑批/物理批合入常绿 trunk、抢占暂存、向大型核心文件加功能，或发现底座目录需改动时
not_when: 只读代码调研或单人纯文档草稿编辑
problem_types: ["按单无限新开worktree滚出僵尸目录", "本地trunk滞后origin致旧包回滚或平行分支互盖真机", "抢占返修提交wip:被commit-msg钩子拒收", "单文件超栈红线或硬劈碎文件", "误改个人IDE配置进提交", "遇libdm缺口私改或死卡", "研发直接误推main主干"]
preconditions:
  - 仓库使用 Git 并支持 git worktree 按模块目录物理隔离
  - 仓库已配置静态门禁（如 build.py check / fe:typecheck / fe:lint）
  - 已明确受控底座目录（如 public/core/libdm/）的审批上报口子
lifecycle: 在用
version: 10
derived_from: 重挂至 fa-code-wbs-concurrency；v9（DAO-119）补逻辑批/物理批切片继承批次体量禁降档指针；v10（DAO-122）增内网临时 RC 4 重机械锁与三层指纹增量打包
---
# shu-code-worktree-merge 固定工作区定额、常绿 trunk 5 步双关与底座上报术

## 原则

1. **固定工作区定额（G-2）+ 常绿 `trunk` 5 步双关不可变快照接力 + 命名 `stash`**：
   - **固定定额公式（G-2）**：1 人固定复用 **1 个命名工作区**，总非裸工作区上限 **`--max-worktrees K = N_resident + 1 + E_ephemeral`**（其中 `E_ephemeral ≤ 2`，`+1` 为主仓干净基线，禁按单无限新开）；原地 `git fetch origin trunk`（兼容旧 `<dev-branch>` 别名）并切逻辑批 `feat/b<N>-<单号>`、条件物理批 `batch/b<N>-<主题>` 或极小单修 `fix/<单号>`（逻辑批 `feat/b<N>-*` 与物理批切片继承所属批次体量禁降档，仅真独立 `fix/<单号>` 准用 `scale=small`，正本见 `fa-code-batch-train`）；弹性临时槽退役即 `git worktree remove && git worktree prune`（单人单支免额外 worktree）。
   - **5 步双关与快照交接即释放（`S5a` 测+审未全过严禁合 `trunk`）**：获项目一次性授权 `dev_branch_ci_push` 严守 **5 步**（命令见做法一）：① 开干前拉最新 `origin/trunk`（非 `main`）进固定工作区 → ② 工作区内开发编过，**严禁提前合 `trunk`** → ③ 二次拉最新解冲突、编过+L1 绿，提交 `<commit_sha>` 过 `dao-code verify` 导出 `build/` 外**不可变快照清单**（`<commit_sha>` + 产物 `sha256` + 回执）交测后，**立刻原地切下一独立切片（禁坐等测审）**；
   - **Step 4–5 双关与合推**：④ **双关缺一不可**——独立 QC 不碰开发 `HEAD`/可变 `build/`，跑只读实时 `git merge-base --is-ancestor origin/trunk <commit_sha>` + 验 `sha256` PASS，且独立 QA（首选常驻 QA Clean）审 `git diff origin/trunk...<commit_sha>` PASS → ⑤ 双关全过后真快进直推 `<commit_sha>:trunk`，否则 `stash→switch→rebase` 重验编译/L1 + `require-ancestor` 后推再恢复新棒（未授权仅本地 commit）。
   - **安全点命名 `stash`（严禁裸 `wip:` 提交）**：老批打回返修撞上已接新切片时，收完当前 `≤ 5–10m` 原子步用单槽命名 **`git stash push -u -m "wip/<branch>/<task>"`** 暂存，严禁被 `.githooks/commit-msg` 拦截的 `wip:` 本地提交或 `--no-verify`；修净老批后 `stash pop` 清槽。
   - **防旧包祖先门禁与 `main` 红线**：未切支跑 `dao-code verify --cwd . --require-ancestor origin/trunk --max-worktrees <K>`，非 0 物理拒包拒装；禁平行未合分支互盖共享真机，跨机联调两端同含最新 `origin/trunk` 祖先。**`main` 与开源远端 100% 维持发版列车 `release/vX.Y.Z` 全量 `S5b` L3 + 发版前整机终审 + `dao oss-check` + 逐次用户明批推送**，研发永久禁直推。
2. **共用头文件先串行**：两切片碰同公共头文件或共享 Schema 必以 `upstream_id` 串行，不硬撞。
3. **分栈行数/内聚红线指针 + 禁寄养硬劈**：5 档软告警与硬红线数值唯一正本见 `qi-code-build-gates`；改近红线文件先清死码或按域拆，高内聚单域凭 `arch_line_whitelist.json` 放行总行（永不豁免单函数/嵌套/复杂度/零泄漏），存量守棘轮只降不涨，禁跨文件寄养或硬劈 `xxx-ops`/`xxx-part2` 碎块（`dao-code floor-guard` Cat 7 硬拦）。
4. **受控底座禁私改、留正门（§1.6.4）**：`public/core/libdm/` 禁私改也禁业务层私写 OS 轮子绕路；确需改动走「报缺口 `DM-GAP-*` → 审批 → 同步上游底座仓」。
5. **个人配置零入仓**：提交前核 `git status` / `git diff --cached`，禁 `.vscode/settings.json`、临时日志或构建产物入仓。
6. **分支封存与 Commit 硬门禁（`fa-code-branch-issue-merge`）**：废老支大换代先打只读 `git tag`；测试期停总需求单切一题一单；Commit 必带 `<type>(<scope>): [<PROJ>-<NUM>] <简明描述>` + 结构化表头，由 `.githooks/{commit-msg,pre-push}` 硬拦。

## 执行清单

1. 核 `.githooks/{commit-msg,pre-push}`（`core.hooksPath .githooks`），在定额 `K = N_resident + 1 + E_ephemeral(≤2)` 内 `fetch origin trunk` 切 `feat/b<N>-*`/`batch/b<N>-*`/`fix/*`，目录零重叠
2. 动大文件核 `qi-code-build-gates` 5 档红线与棘轮（禁寄养/硬劈，过 `floor-guard` Cat 7）
3. 底座缺口按 §1.6.4 报 `DM-GAP-*` 获批后同步上游；提交前核 `git status` / `git diff --stat` 零 IDE 配置
4. 跑本栈门禁与 L1，按 `[PROJ-NUM]`+表头提交 `<commit_sha>`，过 `dao-code verify` 导不可变快照即切下一切片（返修用命名 `stash`，禁裸 `wip:`）
5. 独立 QC（实时 `merge-base <commit_sha>`+`sha256`）+ QA 双关全过后按 Step 5 合推 `origin/trunk`；仅清弹性槽、留常驻；跨机原地编译守做法三内网 RC 4 锁与三层指纹增量

## AI 做不到的

批改底座 `public/core/libdm/`、推 `main`/公网、删共享分支或放宽门禁红线，须用户批准。

## 做法

### 一、固定工作区复用、防旧包门禁与 5 步双关命令

```bash
# 0. 废老支打 tag 并启 .githooks（trunk 兼容旧 <dev-branch>）
git tag -a archive/<old_branch>-<YYYYMMDD> <old_branch> -m "seal before rewrite"
git config core.hooksPath .githooks

# 1. Step1 拉最新 origin/trunk 进固定工作区（禁 fetch trunk:trunk 防 exit 128）
git fetch origin trunk && git switch -C feat/b01-<issue_id> origin/trunk

# 2. Step2 编过（禁提前合 trunk），检净区与行数（正本 qi-code-build-gates）
git status -s && git diff --name-only

# 3. Step3 合最新提交 <commit_sha>，导不可变快照后即切下一切片
git fetch origin trunk && git merge --no-edit origin/trunk
dao-code verify --cwd . --require-ancestor origin/trunk --max-worktrees <K> \
  --out <snapshot_artifact> --report-out <snapshot_dir>/verify.json
git switch -C feat/b01-<next_id> origin/trunk

# 4. Step4（S5a 双关）：QC 实时核祖先+sha256，QA 审 diff ...<commit_sha>
git fetch origin trunk && git merge-base --is-ancestor origin/trunk <commit_sha>
git diff origin/trunk...<commit_sha>

# 5. Step5 双关全过后 FF 直推，否则命名 stash→switch→rebase 重验后推再恢复
git fetch origin trunk
if git merge-base --is-ancestor origin/trunk <commit_sha>; then
  git push origin <commit_sha>:trunk && git fetch origin trunk
else
  git stash push -u -m "wip/feat-b01-<next_id>/<task>"
  git switch feat/b01-<prev_id> && git rebase origin/trunk
  git push origin HEAD:trunk && git fetch origin trunk && git switch feat/b01-<next_id> && git stash pop
fi
git worktree remove ../<repo>_wt_ephemeral_<id> && git worktree prune
```

### 二、底座目录（`public/core/libdm/`）缺口处置

| 情形 | 正确动作 | 禁止动作 |
| --- | --- | --- |
| 既有 DM 公开头可实现 | 调公开 API，0 改 `libdm` | 复制相似码到 `src/` |
| 缺跨平台能力（如 `DM-GAP-211-01`） | 报缺口（现象/签名/影响）按 §1.6.4 等批 | 业务层私写 `#ifdef _WIN32` 或私改 `libdm/` |
| 获批改底座 | 过 DM 18 项门禁+`DM_MEM_DEBUG`+审计，同步上游仓与 `VENDOR.txt` | 只改副本致分叉 |

### 三、内网临时 RC 4 重机械锁与三层指纹增量打包

1. **内网临时 RC 4 重机械锁**（替代跨机大包 `scp`，目标机 `git fetch` 原地原生编译）：
   - **锁 1（推删双检全私有 URL，fail-closed）**：每次 `git push` **及** `git push --delete` 前必跑 **`git remote get-url --push --all <remote>`**（禁仅查 fetch URL），逐行核全部生效推送 URL 均属 RFC1918（`192.168.*`/`10.*`/`172.16–31.*`）、`localhost` 或私有包明示内网主机；空输出、任一公网域（`github.com`/`gitlab.com`/`gitee.com`/`bitbucket.org` 等）、未知主机或公私混合一律熔断拒绝。
   - **锁 2（Refspec 白/黑名单）**：推删目标仅限 **`refs/heads/rc/<train>-<slug>`** 或 **`refs/heads/feat/<issue>-rc<N>`**（**禁 `temp/*`**）；`main`/`master`/`trunk`/`release/*`、`refs/tags/*` 与公网远端永久禁止经本通道推删。
   - **锁 3（推前卫生）**：过本机编译+L1 冒烟+0 凭据扫描+`.githooks/commit-msg`（**禁 `--no-verify`**），仅作原地验收、**不替代 S5a/S5b 或直合主干**。
   - **锁 4（单活跃+收口必删）**：每趟列车内网 `<= 1` 条活跃 RC 支；收口复跑锁 1 `--push --all` 后必 `git push <internal_remote> --delete refs/heads/<rc_branch>`。
2. **三层指纹增量打包（`Core / Desktop-UI / Mobile`）**：按 `git diff --name-only <prev_rc>..HEAD` 仅重打变更层并复用未变层已验产物；**触公共头、协议/RPC、构建脚本、版本号或底座依赖强制自动回退全量重编**。
3. **正例**：核 `git remote get-url --push --all internal` 仅含 `192.168.x.x` 后推 `refs/heads/feat/proj-102-rc2` 原地编，仅改前端复用 Core 指纹，收口复检后删远端支。**反例（禁）**：仅查 fetch URL 忽略公网 `pushurl`、推 `temp/*`，或改公头跳过全量重编。

## 做到什么算好

- 定额内 0 覆盖/0 僵尸 `prunable` worktree/0 旧包回滚/0 `wip:` 拒收；0 超行/Cat 7/`.vscode` 杂物；底座 100% 审批同步 `VENDOR.txt`；内网 RC 0 漏锁。

## 为什么成立

固定定额 + `origin/trunk` 5 步双关 + 命名 `stash` + 内网 RC 4 锁与三层指纹增量，兼顾多端并行吞吐、主干纯洁与零外泄。

## 什么现象说明它可能错了

- 跨文件寄养或硬劈 `xxx-ops`/`xxx-part2`：触发 `floor-guard` Cat 7，应清死码/按域拆或走 `arch_line_whitelist.json`（留函数红线）。
- 滚僵尸 worktree、旧包回滚、平行支互盖真机或裸 `wip:` 拒收：立跑 `git worktree prune`、改命名 `stash` 并过 `dao-code verify --require-ancestor --max-worktrees`。

## 来源与继承

- 重挂至 `fa-code-wbs-concurrency`，协同 `fa-code-design-review`、`fa-code-batch-train`、`fa-code-branch-issue-merge`、`qi-code-build-gates`；v8–v10（DAO-105–122）。
