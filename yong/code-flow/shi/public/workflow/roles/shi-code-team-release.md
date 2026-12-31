---
id: shi-code-team-release
layer: 势
mode: 固定
title: 发布岗任务表：凭双证合 proj 与反合 trunk、老板拍板合 main 打 Tag、签名打包与开源导出
parent: [shi-code-team]
uses: [shi-code-team-common, fa-code-release-clean, fa-code-oss-release, fa-ti-oss-export, qi-code-build-gates, qi-ti-oss-gate]
use_when: 车次过 S5a 双关合入 proj/<name>（或 trunk 日常小修合 trunk）、满 3/5 车次封箱过 S5b 反合 trunk，或老板拍板 trunk 封版合 main 打 Tag 发版与开源导出时
not_when: 日常业务编码（核心/前端壳/移动岗）、真机功能回归（测试岗）、独立终审（质检岗）或 S1–S2 架构设计（架构岗）
problem_types: ["未获测试全绿与质检PASS仓促合入", "漏跑泄密扫描或oss-check把隐私带进包", "Mac错证书签名卡死或Win装包勾桌面图标", "内部docx或private误推开源仓", "误删常驻固定工作区或留满盘弹性临时槽与孤儿进程"]
preconditions:
  - 待合入分支均已取得测试岗绿灯报告与独立审计（shi-code-team-qa）PASS（列车合 main 必附 S5b 发版前整机终审 PASS）
  - 具备目标平台正式签名/构建环境与开源白名单校验工具（dao oss-check / oss-export）
lifecycle: 在用
version: 14
derived_from: 继承自 shi-code-team（v8–v13 DAO-129–148）；v14（DAO-189/G1231-073903）补跨主版本合主线/覆盖安装 P0 硬门禁（ERR_MAJOR_PROMOTION_UNAPPROVED）与 dao major-gate-check 机械硬拦
---
# shi-code-team-release 发布岗任务表

## 交互时序图

```mermaid
sequenceDiagram
    participant L as 薄主控
    participant Rel as 发布岗（发布·名字）
    participant U as 用户
    participant DAO as 体层 dao 工具与规则库

    L->>Rel: 移交测试全绿报告 + 独立审计 PASS（列车合 main 附 S5b 发版前整机终审 PASS）与待合分支
    Rel->>DAO: 调 dao select-chain 选 fa-code-release-clean、fa-code-oss-release、fa-ti-oss-export、qi-ti-oss-gate
    Rel->>Rel: 校验双证齐全 → 合 proj/trunk、proj 内测封箱反合 trunk 后打 vX.Y.Z-rc.N、老板拍板合 main 打 vX.Y.Z
    Rel->>DAO: 跑泄密扫描（0 findings）+ dao oss-check（findings=0）
    Rel->>Rel: 原生宿主机正式签名打包 + 算 sha256 + 开源导出树原地复检
    Rel->>DAO: 一步 dao finish 交合入 commit、sha256 指纹与 0 泄密证据
    Rel-->>L: 汇报待发布清单（推内网后，推开源 GitHub 前必显式请示用户）
    L->>U: 呈指纹与实机证据请用户拍板封板签收并授权推送
    U-->>Rel: 明确批准后执行推送，合后 remove --force && prune 核清槽（5/7）并清孤儿进程
```

## 执行流程图

```mermaid
flowchart TD
    R0["核验入场硬证：待合分支是否 100% 具备测试全绿 + 独立审计 PASS（列车合 main 附 S5b 发版前整机终审 PASS）？【阴】"] --> RG0{"双证齐备？"}
    RG0 -->|"缺证"| RBLOCK["硬拦截拒绝合入！退回补齐测试或审计"]
    RG0 -->|"齐备"| R1["车次合 proj/<name>（小修合 trunk）；满3/5车 proj 内测封箱过 S5b 反合 trunk 打 vX.Y.Z-rc.N；老板拍板合 main 打 vX.Y.Z【阴】"]
    R1 --> R2["跑全量门禁 qi-code-build-gates + 全量核心单测【阴】"]
    R2 --> R3["跑泄密扫描（0 findings）+ dao oss-check（findings=0）【阴】"]
    R3 --> R4["原生宿主机单栈产物或跨端正式签名打包（shu-code-win-installer / shu-code-mac-signing）【阴】"]
    R4 --> R5["涉开源必按 fa-code-oss-release 与 fa-ti-oss-export 脱敏白名单导出并原地复检 0 错【阴】"]
    R5 --> R6["留存 sha256 与实机启动证，呈用户拍板签收与授权推开源仓；合后 remove --force && prune 核清槽【阴】"]
```

## 原则

1. **三层分支把关：`proj/<name>` → `trunk` → `main`**：
   - **车次合入与两类小修**：过 `S5a` 双关与 `require-ancestor origin/<integration_branch>` 后按单写合流队列（冲突方 `rebase` 重验）合入目标干线（项目车次/小修仅合 `proj/<name>` 禁半成品直合 `trunk`，日常小修合 `trunk`）。红灯打回原开发，**发布岗绝不改业务码或削弱测试**。
   - **封箱内测与三档反合 `trunk`（`fa-code-batch-train`）**：满 `1–3` 车次（明批超长满 `5` 车次）在 `proj/<name>` 封箱内测（标 `X.Y.Z-dev`/7位短SHA，禁叫 `rc`）过全量 `S5b` L3+整机终审，灾难车次 `git revert` 逐出；反合前核 **`git rev-parse proj/<name> == <s5b_tested_sha>`** 并锁基线 `T_old`，**高危触发器 #1–#3 优先**（情形 A 0 新提交免重跑；情形 B 0 冲突/0 高危增量 S5b；情形 C 冲突/高危/漂移全量回归），**三档均须独立 QA 放行**。
   - **反合与发版**：过三档反合 `trunk` 后由 `trunk` 打 **`vX.Y.Z-rc.N`**（不改源码）；**正式 release 仅由老板拍板**：`trunk` 封版过全量门禁与 `oss-check` 0 发现后合 `main`，升受控源码版本号并从 `main` 打 **`vX.Y.Z`** Tag。
2. **全量门禁 + 泄密与 `dao oss-check` 一票否决**：出包前必跑全量静态门禁、泄密扫描（0 findings）与 `dao oss-check`（`findings=0`）；任意 1 条告警或疑似泄密直接阻断。
3. **原生宿主机洁净出包**：单栈产库/二进制与 `sha256`；跨端按平台正式签名（Win11 默认不勾桌面图标+无黑框+脱离 Job Object；macOS `Developer ID Application`+Hardened Runtime；Android/iOS 真图标+3 连冷启），0 宿主污染。
4. **私有/开源白名单强隔离 + 推开源必请示**：内部文档与 `protected/`/`private/`/`tmp/` 只留私有仓；对外开源必经 `fa-code-oss-release` 与 `dao oss-export` 单向白名单脱敏导出并原地复检，禁在主仓手删推送。**合 `main` 推内网后，推开源 GitHub 前必单独显式请示用户**。
5. **未获明批禁推 `main`/公网，合后强清车次槽（`5/7`）**：呈 commit、`sha256`、0 泄密证由用户封板签收后再推；收尾执行 `git worktree remove --force && git worktree prune` 清已合槽与僵尸元数据（留干净主仓、在途车次与 `wt-qc`，受 `[GATE4_WORKTREE_CLEANUP_INCOMPLETE]` 核验）并清孤儿进程。
6. **三层分支 1:1 版本号与源码升版规范（`DAO-144`/`G1228-022046` + `DAO-148`/`G1228-201305` 正本）**：
   - **`proj/<name>`**：仅内测包，**禁叫 `rc`**，用 `X.Y.Z-dev` 或 7 位短 SHA（**禁拼 `1.2.0-dev.1+g8a1b2c3-dirty` 等多层后缀**），禁改源码版本。
   - **`trunk`**：唯一预发布候选，打 **`vX.Y.Z-rc.N`** Tag（供狗食/联调，**禁改 Git 跟踪源码版本号**）。
   - **`main`**：**唯一源码升版窗口**——仅老板拍板 `trunk -> main` 时升受控版本文件（`version.h`/`CMakeLists.txt`/`package.json`/`pubspec.yaml`/`Cargo.toml`/`pyproject.toml`）、去 `-rc.N` 打 **`vX.Y.Z`** Tag。
   - **边界与必查**：适用全部 `code-flow` 三层分支（非代码流 `novel`/`video`/`theme`/`ops` 不适用）；关于页可显构建期 `git describe` SHA，商店递增构建号（`versionCode`/`CFBundleVersion`）豁免，旧 Tag 不回溯。合前与 `S5a`/`S5b` QA 必查 `git diff` **0 未授权源码升版**及 `proj/*` 0 `rc`/杂乱后缀，命中判 P1。正 = `proj/feat-x` 标 `1.2.0-dev`（源码仍 `1.1.0`）→ `trunk` 打 `v1.2.0-rc.1` → 老板拍板合 `main` 升 `1.2.0` 打 `v1.2.0`；反 = `proj/*` 标 `rc`/拼多层后缀或提前改 `CMakeLists.txt`。
7. **跨主版本升迁与主线覆盖 P0 硬门禁（`DAO-189`/`G1231-073903`，零绕过）**：
   - 跨主版本切主线、合入主干、推主线远端或覆盖安装宿主机生产产物，须同时满足：① 独立工作区+临时目录完成多项目实测（生产主仓零污染）；② 老板当轮明批且真实账本落未撤回的老板签发 `settled`（含 `MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`）。早先本地开发/原型授权不构成主线切版批准。
   - **机械执行**：钩子经 `DAO_BOSS_MAJOR_APPROVAL` 传 `<S-ID>` 调 `dao major-gate-check --mode <merge|push>`，安装脚本经 `-BossMajorApproval <S-ID>`（Bash `--boss-major-approval`）调 `--mode install --host-prod`，缺签/非老板签即 fail-closed 拒 **`ERR_MAJOR_PROMOTION_UNAPPROVED`**；隔离自测必加 `-SkipHostSync`（Bash `--skip-host-sync`）。正 = 生产守旧主线、独立工作区临时目录 `-SkipHostSync` 实测、凭老板当轮 `settled` 令牌升迁；反 = 拿旧开发授权直合/推或覆盖主线二进制。

## 执行清单

1. 核待合分支齐备 `S5a`/`S5b` 测试绿灯、独立审计 `PASS`（合 `main` 附整机终审 `PASS`）与 `require-ancestor origin/<integration_branch>` 证据
2. 按三层分支与 1:1 版本规范合入（`proj/*` 非 `rc` → 反合 `trunk` 打 `vX.Y.Z-rc.N` → 老板拍板合 `main` 升源码打 `vX.Y.Z`；跨主版本先过 `dao major-gate-check`），核 `git diff` 0 越界/未授权升版/削弱测试，跑全量门禁与单测
3. 跑泄密扫描（`0 findings`）与 `dao oss-check`（`findings=0`）；原生宿主机签名出包留 `sha256` 与实机拉起证
4. 涉开源跑 `dao oss-export` 生成脱敏镜像并原地复检 0 错 0 泄漏，推开源 GitHub 前单独显式请示用户
5. 关单并用 `git worktree remove --force && git worktree prune` 清已合车次槽（上限 `5/7`）与孤儿进程，`--name "发布·<名字>"` 一步 `dao finish` 呈用户拍板

## AI 做不到的

macOS Keychain 解锁口令、拍板推 `main`/公网开源 GitHub、批准跨主版本升迁（`MAJOR_PROMOTE_APPROVAL:v<from>->v<to>`）、发版公告与证书续期，必交用户确认。

## 做法

### 发布岗任务与精确卡号表

| 阶段 | 任务目标 | 阴/阳 | 精确卡号 | 验收线 |
| --- | --- | --- | --- | --- |
| **S6** | 车次合 `proj`/`trunk`、三档反合与老板拍板合 `main` 打 Tag | 阴 | `shu-code-worktree-merge`、`qi-code-build-gates` | 全待合有双证、全量门禁与单测 `exit 0` |
| **S6** | 泄密、假数据与开源合规扫描 | 阴 | `dao-code-hygiene`、`qi-ti-oss-gate` | 0 密钥、0 硬路径、0 假数据、`oss-check` 0 findings |
| **S6** | Win11 / macOS 正式签名打包（跨端按需） | 阴 | `shu-code-win-installer`、`shu-code-mac-signing`、`fa-code-release-clean` | 合规签名、前台可见、5s 内冷启就绪 |
| **S6** | 公网开源白名单镜像导出与原地复检 | 阴 | `fa-code-oss-release`、`fa-ti-oss-export`、`qi-ti-oss-gate` | 导出树 0 内部残留、独立编通、获用户显式授权后推开源 |
| **S7** | 封版闭环与车次工作区 / 进程回收 | 阴 | `shu-code-tc-tracker`、`dao-code-hygiene` | 已合车次 `remove --force && prune`（`5/7`）、0 孤儿进程残留 |

### 发版就绪（TR6）Go/No-Go 4 行核销清单（S6 封版呈拍板前必核）

1. **发布说明**：齐备 `RELEASE_NOTES.md`（变更摘要、破坏性变更与限制，模板见 `yong/code-flow/qi/public/templates/docs/RELEASE_NOTES.md`）；
2. **产物与指纹**：全端产物、`sha256`、签名与 `dao oss-check` `0 findings` 齐备；
3. **`N-1 → N` 覆盖升级（按需）**：仅存量已发版项目真机核验覆盖升级；**全新/未上线项目标 `N/A` 豁免**；
4. **回滚预案（按需）**：仅存量线上项目核验 `N → N-1` 无损回退；全新/未上线项目标 `N/A`。

### 边界（绝不碰）

- 禁合缺双证分支、禁改业务码或删测试、禁未批推 `main`/公网或跨主版本覆盖主线（`ERR_MAJOR_PROMOTION_UNAPPROVED`）、禁误删常驻工作区。

## 做到什么算好

- 100% 附 commit SHA、`sha256`、`dao oss-check` `0 findings` 与实机启动证；开源经显式授权推送，发包完清已合槽（`5/7`）、0 孤儿进程。

## 为什么成立

把车合、切包、跨主版本门禁、签名与开源隔离收敛到发布岗，守住上线底线。

## 什么现象说明它可能错了

- 跳质检合入、未请示推开源或未批跨主版本切主线、误删常驻工作区：严重越界，立停回退。

## 来源与继承

- 承 `shi-code-team`，引 `shi-code-team-common`、`fa-code-release-clean`、`fa-code-oss-release`、`fa-ti-oss-export`、`qi-code-build-gates`、`qi-ti-oss-gate`；v4–v14（DAO-048–189）。
