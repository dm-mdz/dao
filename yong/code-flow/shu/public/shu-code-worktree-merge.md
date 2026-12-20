---
id: shu-code-worktree-merge
layer: 术
title: 独立 Worktree 并行开发、分技术栈行数红线与底座缺口上报术
parent: [fa-code-design-review]
uses: [qi-code-build-gates]
use_when: 多岗位/多子体并行修改同一仓库、向大型 C11/TS 核心文件加功能、或发现底座目录需改动时
not_when: 只读代码调研或单人纯文档草稿编辑
problem_types: ["多岗位改同一分支互相覆盖", "单文件或单函数超技术栈红线或为凑行数硬劈碎文件", "误改个人IDE配置进提交", "遇libdm缺口要么私改要么死卡不动", "研发直接误推main主干"]
preconditions:
  - 仓库使用 Git 并支持 git worktree 按模块目录物理隔离
  - 仓库已配置静态门禁（如 build.py check / fe:typecheck / fe:lint）
  - 已明确受控底座目录（如 public/core/libdm/）的审批上报口子
lifecycle: 在用
version: 4
derived_from: 提炼自跨端并行开发实战与编码规范（T-RULE-01）；v2 对齐 fa-code-branch-issue-merge 建支/老分支打tag/Commit必带单号与 .githooks 硬拦截；v3 升级为按技术栈分档单文件/单函数红线（详 qi-code-build-gates）+ 存量棘轮只降不涨 + 禁硬劈碎文件；v4（DAO-092）对齐双轴文件规模与内聚耦合门禁（arch_line_whitelist.json 审计白名单、禁跨文件寄养与 floor-guard Cat 7）
---
# shu-code-worktree-merge 独立 Worktree 并行开发、分技术栈行数红线与底座缺口上报术

## 原则

1. **按无冲突目录切片，独立 Worktree + `fix/*` 并行**：多岗并行开发必须各占独立 `git worktree` 与本地 `fix/<模块>-<单号>` 分支（如 C11 Core、Electron Shell、Svelte UI、Flutter Mobile 物理隔离），研发岗仅本地 commit 留证，严禁直推主开发分支或 `main`，统一由发布/合入岗按波次核验合入。
2. **遇共用头文件先串行，绝不硬撞**：若两个任务必须改同一公共头文件或共享 Schema，必须在任务单里以 `upstream_id` 显式串行，不强行并行制造大面积合并冲突。
3. **按技术栈双轴守行数/内聚红线 + 审计白名单 + 禁寄养与硬劈碎文件**：严守 `qi-code-build-gates` 5 档软告警（~85%）与硬红线（C/C++ ≤ 2200、Web/Electron ≤ 800、Flutter/SwiftUI ≤ 1000、原生桌面壳 ≤ 2000、高级语言后端 ≤ 1000；及对应单函数与 ≤ 4 层嵌套红线）；向接近红线的大文件新增逻辑前先收敛死码或按业务域拆清，高内聚单域确需超项目收紧上限须走审计白名单 `arch_line_whitelist.json`（永不豁免单函数/嵌套/复杂度/零泄漏门禁），存量超标老文件走棘轮门禁「只降不涨」，严禁为躲行数硬帽把无关辅助函数跨文件寄养到邻居文件或硬劈成 `xxx-ops` / `xxx-part2` 碎块（由 `dao-code floor-guard` Cat 7 拦截）。
4. **受控底座禁私改、留正门（对齐 §1.6.4）**：`public/core/libdm/` 等跨仓公共底座严禁未经审批私改，也严禁遇缺口就在业务层私写 OS 轮子绕路；确需改动时走 **「上报底座缺口（`DM-GAP-*`）→ 负责人审批 → 改完同步回上游独立底座仓库」** 正规口子，绝不死板卡死也不偷改破坏一致性。
5. **个人配置零入仓**：提交前必查 `git status` 与 `git diff --cached`，严禁把 `.vscode/settings.json`、个人临时调试日志、构建产物目录塞进 commit。
6. **分支演进封存与 Commit 硬门禁（对齐 `fa-code-branch-issue-merge`）**：新项目建开发分支绑定本期总需求单，常规升级从原主干拉新分支，**废弃老分支大换代必先对老分支打只读 `git tag` 封存再另起干净分支**；进入测试期停用总需求单、强制切为「一题一单」测试问题单；**所有 Commit 必按 `<type>(<scope>): [<PROJ>-<NUM>] <简明描述>` + 结构化正文表头提交**，并由仓库 `.githooks/{commit-msg,pre-push}` 硬拦截。

## 执行清单

1. 确认目标仓库已启用 `.githooks/{commit-msg,pre-push}`（`git config core.hooksPath .githooks`），并按新项目/常规升级/废弃先打只读 `git tag` 策略创建独立 Worktree 与分支，确认目录边界无重叠
2. 改动涉及大文件前，对照 `qi-code-build-gates` 检查本技术栈软告警与单文件/单函数红线，先清死码或按业务域拆分（高内聚单域走审计白名单 `arch_line_whitelist.json` 且保留函数红线；存量超标守棘轮只降不涨，禁跨文件寄养或硬劈碎文件，过 `floor-guard` Cat 7）
3. 发现跨仓底座缺口时，按 §1.6.4 提报 `DM-GAP-*` 缺口与草案等审批，获批改动后排期同步上游
4. 提交前执行 `git status` 与 `git diff --stat`，确认零个人 IDE 配置、零未批受控目录改动
5. 按变更端跑齐对应静态门禁与模块单测（`build.py check` / `fe:typecheck` / `fe:lint` / `fe:test` / `dart analyze`），以带 `[PROJ-NUM]` 与结构化表头的标准 Commit 格式本地提交（过 `.githooks/commit-msg` 硬检）
6. 交由独立验收岗复核通过后，再由发布岗按波次统一合入主干并清理废弃 Worktree

## AI 做不到的

批准修改跨仓公共底座（`public/core/libdm/`）、批准推送 `main` 主分支、删除远端共享分支、以及放宽单文件行数或静态门禁红线，必须由用户/项目负责人明确批准。

## 做法

### 一、Worktree 创建、提交与波次清理命令模板

```bash
# 0. 大换代废弃老分支前先打只读归档 tag 封存，并确认仓库已装 .githooks
git tag -a archive/<old_branch>-<YYYYMMDD> <old_branch> -m "seal before rewrite"
git config core.hooksPath .githooks

# 1. 为并行模块创建独立 Worktree（统一放主仓同级目录，便于外置盘管理）
git worktree add ../<repo>_wt_<module> -b fix/<module>-<issue_id> <base_branch>

# 2. 提交前必检工作区洁净与受控路径（零 IDE 配置、零未批 libdm 改动）
git status -s
git diff --name-only

# 3. 检查受改文件行数（对照 qi-code-build-gates 分技术栈红线，如 C/C++ <= 2200、Web <= 800）
wc -l src/<module>/*.c

# 4. 按 fa-code-branch-issue-merge 标准格式提交（标题含 [PROJ-NUM] + 正文含 Issue/Summary/Verify 等表头）
# 5. 波次合入完成并验证后，回收已合入 Worktree
git worktree remove ../<repo>_wt_<module>
```

### 二、底座目录（`public/core/libdm/`）遇到缺口的标准处置路径

| 情形 | 正确动作 | 禁止动作 |
| --- | --- | --- |
| 业务层能用既有 DM 公开头实现 | 直接调 DM 公开 API，0 改 `libdm` | 复制粘一段相似代码到 `src/` |
| DM 公开头确实缺少某跨平台能力（如 `DM-GAP-211-01` 无黑窗标志） | 停下写清缺口报告（现象、目标头文件签名、影响面）按 §1.6.4 上报审批 | 既不准在业务层写 `#ifdef _WIN32` 偷绕，也不准未经审批直接改 `public/core/libdm/` |
| 获负责人批准在底座新增/修复能力 | 过 DM 18 项门禁 + `DM_MEM_DEBUG` + 独立审计后合入，并同步上游独立底座仓库与下游 `VENDOR.txt` | 只改下游副本不同步上游导致两份分叉 |

## 做到什么算好

- 多端 3–4 个 Worktree 并行开发零互相覆盖、零跨目录越界改动。
- 每次提交均一次性过本栈静态门禁（0 触发分技术栈超行红线、存量棘轮反弹或 `floor-guard` Cat 7 跨文件寄养/机械切片拦截）且工作区零 `.vscode` 等杂物。
- 所有底座改动 100% 有审批记录与上游同步单，下游 `VENDOR.txt` 与上游版本一致。

## 为什么成立

跨端并行实战中，C 核心文件常因仅多加几行突破 `T-RULE-01` 红线而卡死门禁，但若把 2200 行一刀切套用到 Web/Dart 等高层语言又会让前端文件严重膨胀；同时早期死板写「绝对禁改 `libdm`」却没留正规审批上报口子，反而逼出业务层私写绕路轮子。升级为「Worktree 隔离 + 分技术栈行数红线/存量棘轮/禁硬劈 + 审批回流口子」后，并行效率、模块内聚与底座纯洁度兼得。

## 什么现象说明它可能错了

- 为把超标几行的文件压进红线，把无关辅助函数跨文件寄养到邻居文件，或硬把高内聚模块/内部 `static` 函数劈成 `xxx-ops` / `xxx-part2` 碎文件并暴露全局符号：违双轴内聚治理且触发 `dao-code floor-guard` Cat 7，应按清晰业务域拆分、优先清理死码，高内聚单域走审计白名单 `arch_line_whitelist.json`（不豁免函数红线），存量老文件交棘轮只降不涨。
- 长期积累十几个废弃 Worktree 不清理占用外置盘空间：每次波次合入验收完成后应立即 `git worktree remove`。

## 来源与继承

- 挂在 `fa-code-design-review` 之下，协同 `fa-code-branch-issue-merge`，引用 `qi-code-build-gates`。
- v2：对齐 `fa-code-branch-issue-merge`，补齐老分支废弃前打只读 tag、测试期切一题一单及 Commit 必带单号与 `.githooks` 硬拦截。
- v3：按技术栈分档单文件/单函数红线对齐 `qi-code-build-gates` 唯一正本，补齐存量棘轮只降不涨与禁硬劈碎文件纪律。
- v4（`DAO-092`）：对齐双轴文件规模与内聚耦合治理，补 `arch_line_whitelist.json` 审计白名单、禁跨文件寄养无关辅助函数及 `floor-guard` Cat 7 拦截口径。
